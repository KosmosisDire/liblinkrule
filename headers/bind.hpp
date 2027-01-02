// Internal: the parts of linkrule-bind. bind_compiler.cpp knows command lines and what compilers and linkers print, bind_objects.cpp what is in
// object files and libraries, bind.cpp the steps from headers to wrappers that link.
#pragma once
#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "linkrule/headers.hpp"

namespace linkrule {
namespace bind {

struct Said {
    int code;
    std::string text; // stdout and stderr
};
Said run(const std::vector<std::string>& words, unsigned seconds);

// Whom a failing compiler blames. A wrapper can be refused only for what is about the code: a complaint at a place there, whatever words it quotes, or an
// error of the compiler's own ("internal compiler error"), if it comes again. All else says nothing of a wrapper: the driver, a compiler that was ended, memory, a disk, no message.
enum class Fault { Nobody, Code, Compiler, Elsewhere };
struct Blame {
    Fault fault = Fault::Nobody;
    std::string line; // the first that says so
};
Blame blame_in(const Said& said);

// Whether the file is in the folder or below it, however the two are written: with / or \, . and .., a / at the end, by a link, or in other case where that is the same.
bool is_within(const std::string& file, const std::string& folder);
// Removes these, so that nothing of an earlier run stands beside what is new. The reason if one stays; what is not there is no error.
Result<bool> take_away(const std::vector<std::string>& files);

// What the words behind the compiler say to the reader: folders, defines, files in front. `other`: the rest, which only the compiler itself can say the meaning of.
// What nobody here knows is an error: it could change what the headers mean.
Result<bool> read_words(const std::vector<std::string>& words, bool like_cl, const std::vector<std::string>& harmless, HeaderRequest& request, std::vector<std::string>& other);

// What a compiler or linker refuses.
struct Refusal {
    std::string error;       // its first line, from "error" on
    bool in_source = false;  // the error stands in the source file itself, not in the headers
    unsigned line = 0;       // of the source file that it is about, or 0: nobody says
};

// Where a compiler says for which use of a template an error is: behind it (cl, Clang) or in front of it (GCC).
enum class Style { NotesBehind, NotesInFront };
std::vector<Refusal> refusals_of(Style style, const std::string& text, const std::string& source);
std::vector<std::string> missing_in(const std::string& text); // the symbols that a linker, whichever it is, did not find

// Whether a library has or needs names of C++, as GCC and Clang write them, and whether they are those of LLVM's C++ library.
enum class Cxx { None, Some, Llvms };

// The compiler of the library with the words that its user gives it, as they were given. One of two command lines: cl's, which clang-cl has too, or GCC's.
class Compiler {
public:
    // Asks it who it is. `folder`: where to put small files. `harmless`: flags that are
    // not known here, and of which the user says that they change nothing in the interface.
    static Result<std::unique_ptr<Compiler>> ask(const std::vector<std::string>& words, const std::string& folder, bool c, const std::vector<std::string>& harmless);
    virtual ~Compiler() {}

    // Target, standard, folders and defines. Headers and code are the caller's.
    const HeaderRequest& request() const { return request_; }
    const std::string& identity() const { return identity_; } // changes with the words and with the compiler itself

    // `first`: a header that is read once for all files of its folder. first_objects(): what this makes for the linker.
    virtual Said precompile(const std::string& first) = 0;
    virtual std::vector<std::string> first_objects(const std::string& first) const = 0;
    // `first` may be empty.
    virtual Said compile(const std::string& source, const std::string& object, const std::string& first) = 0;
    virtual std::vector<Refusal> refusals(const std::string& text, const std::string& source) const = 0;
    // A library to load, which gives out `symbols`. `libraries` are searched for what is missing, `more` are words for the linker.
    // `cxx`: what the libraries are written in, which the linker of a C compiler does not know.
    virtual Said link(const std::vector<std::string>& objects, const std::vector<std::string>& libraries, const std::vector<std::string>& more, const std::string& out,
                      const std::vector<std::string>& symbols, Cxx cxx) = 0;
    virtual std::vector<std::string> run_time() const { return {}; }            // C++'s own library, where a DLL has it inside and has to give it out like the library
    virtual std::string loadable(const std::string& name) const = 0;             // the files' names
    virtual std::string archive(const std::string& name) const = 0;

protected:
    std::vector<std::string> words_; // the compiler, and all behind it
    // Whether its user gave a flag that begins so. Who says nothing of optimization gets small wrappers.
    bool has_word(std::initializer_list<const char*> begins) const {
        return std::any_of(words_.begin() + 1, words_.end(), [&](const std::string& w) {
            return w.size() > 1 && (w[0] == '-' || w[0] == '/') && std::any_of(begins.begin(), begins.end(), [&](const char* b) { return w.compare(1, std::strlen(b), b) == 0; });
        });
    }
    HeaderRequest request_;
    std::string identity_;
    bool c_ = false;
};

// What the linker can get from libraries.
struct Symbols {
    std::set<std::string> in_static, in_shared; // in a static library; given out by a shared one, or by its import library
    Cxx cxx = Cxx::None; // of the static ones
    bool has(const std::string& symbol) const { return in_static.count(symbol) || in_shared.count(symbol); }
};
// The reason if it cannot be read.
Result<bool> add_symbols(const std::string& file, Symbols& to);

// Who uses which symbol, in object files and, if they are asked for, in static libraries.
class Uses {
public:
    Result<bool> add(const std::string& file); // again for a file that has changed
    // All functions that lead to this symbol, through any number of others. `direct`: only those that name it themselves.
    std::set<std::string> leading_to(const std::string& symbol, bool direct = false) const;
    std::set<std::string> lacking() const; // what these files need and none of them has

private:
    struct Part { // a function, or data
        std::vector<std::string> names;
        std::set<std::string> uses;
    };
    std::map<std::string, std::vector<Part>> files_;
    friend struct PartReader;
};

Result<bool> write_archive(const std::string& file, const std::vector<std::string>& objects);

} // namespace bind
} // namespace linkrule
