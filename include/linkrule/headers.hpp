// C and C++ headers in, the declarations of model.hpp out. Optional: it needs Clang's libraries (CMake: LINKRULE_HEADERS), and nothing
// in the core knows of it. It only says what is declared. Sizes, places and names are questions for abi.hpp.
#pragma once
#include <string>
#include <vector>

#include "linkrule/model.hpp"
#include "linkrule/result.hpp"
#include "linkrule/target.hpp"

namespace linkrule {

struct HeaderRequest {
    // Who compiled the library. The headers are read as for this system, compiler version and standard. They can ask for the version of the
    // system as well, which Target does not have: it is macOS 12, iOS 15 and Android 24.
    Target target;
    bool c = false; // read them as C
    int c_std = 17; // then instead of Target::cxx_std: 99, 11, 17 or 23, with GNU's extensions. `int f();` takes nothing in 23, and anything before
    // As behind #include: "SDL.h" or "vector" are searched for like <vector>. Included in this order, in one file.
    std::vector<std::string> headers;
    // They can also ask for what the compiler can do. __has_builtin, __has_feature, __clang_major__ and builtins such as
    // __is_trivially_relocatable are answered by the Clang that reads them, not by the version in `target`: where a header takes another way
    // for that, as LLVM's own library does in a few private typedefs, the other way is what is said here, and nothing tells.
    // C or C++ behind the headers. What a template makes is only there if something asks for it:
    // "template class std::vector<int>;" or "typedef std::vector<int> Ints;".
    std::string code;
    // Also fill Headers::macros. The headers are read a second time for their values.
    bool macros = false;

    // Nothing is taken from the computer this runs on, neither its environment (CPATH, INCLUDE...) nor the current folder: the folders of the
    // C and C++ library have to be named, too. Paths that are not absolute start in the current folder.
    std::vector<std::string> include_paths;        // -I
    std::vector<std::string> cxx_library_paths;    // of the C++ standard library, if it has folders of its own
    // Of the C library and the system, for Microsoft's also its C++ library. For GCC, `g++ -v` lists them: all but its own `include`. GCC 13
    // and an older glibc do not fit together without its `include-fixed`, where GCC keeps repaired copies.
    std::vector<std::string> system_include_paths;
    // "NAME" or "NAME=value". For code that cl built with /Zc:__cplusplus also that, as "__cplusplus=201703L": without the flag it is 199711.
    std::vector<std::string> defines;
    // -D, -U, -I, -include and -W... as for clang++, one word each. Any other is an error: what changes the binary interface is said in
    // `target`, or the core does not know of it, as of -fpack-struct or -fno-rtti.
    std::vector<std::string> flags;
    std::string clang_headers; // the folder with Clang's own `include` (stddef.h...). Empty: where it was when this was built
};

// What a constant in the headers comes to, worked out for the target.
struct Value {
    enum Kind {
        Unknown,  // not a constant, or of a type that is not here: a class, an array, a pointer to something, a number of more than 64 bits
        Integer,  // also bool, characters and enumerators
        Floating, // a long double is rounded to a double
        String,   // "..."
        Address,  // a pointer made from a number: 0 is null
    };
    Kind kind = Unknown;
    uint64_t integer = 0; // Integer, extended by its sign to 64 bits, and Address
    double floating = 0;
    std::string text;       // String: its bytes without the 0 at the end
    unsigned size = 0;      // in bytes, of a String that of one character
    bool is_signed = false; // Integer
};

struct Declaration {
    enum Kind {
        Class, // also struct and union
        Enumeration,
        Typedef,
        Function,
        Variable,
        Template, // itself nothing to link with, so always with a reason. What it was used for follows as declarations of their own
        Other,    // always with a reason
    };
    // What the core understands, for the kind above. The others are null.
    struct Model {
        const linkrule::Record* record = nullptr; // `complete` is false if the headers do not define it
        const linkrule::Enum* enumeration = nullptr;
        const linkrule::Function* function = nullptr;
        const linkrule::Variable* variable = nullptr;
        QualType type; // Typedef: what it stands for. Class and Enumeration: the type itself
    };
    Kind kind;
    std::string name; // as C++ writes it, with everything around it. Only to be read by people
    std::string file;
    unsigned line;
    // Function and Variable: declared dllimport, so it is in a DLL. What there is to link with is a pointer to it, whose symbol is
    // "__imp_" and then the whole symbol: load the address from there. A function also has a stub under the symbol itself, which can be
    // called as if it were the function; a variable has not, and linking with its symbol fails. Also set where `model` is a reason.
    // Libraries often say it only if a define asks for it (Microsoft's: _DLL, as /MD sets it). False for a variable that is in a DLL all
    // the same: the headers were read without that define.
    bool dll_import;
    // Whether code outside can name it: neither it nor a class around it is private or protected. A public function of a private class is not.
    bool is_public;
    // Class: its members are not among the declarations, though it has some. It is made from a template and only there because a function of
    // another class that is only there for a function takes or returns it: in <valarray> of GNU's library that goes on without end. What is
    // in it is in `model` all the same. To have its members, mention it in `code`. There are at most 1000 of these: a function that takes or
    // returns yet another one is declined (Eigen).
    bool members_left_out;
    // Function and Variable: who has the symbol, as far as the headers say. Nobody for the other kinds.
    enum Symbol {
        InLibrary,   // whoever made the library, so link with it: only declared here, instantiated by `extern template`, or dllimport
        InUsers,     // each source file that uses it makes its own, so a library need not have one: an inline function or a template with its
                     // body here, or a constant with its value in the class. To reach it, compile a wrapper
        InEverybody, // every source file that includes the headers has it: defined here and not inline
        InNobody,    // deleted, consteval, pure virtual without a body (the virtual table leads to what overrides it), or a template or inline
                     // function whose body is not here. A library can have instantiated such a template all the same
    };
    Symbol symbol;
    // Enumeration: its enumerators. The bits of the value, as wide as the type below the enumeration and extended by its sign.
    struct Constant {
        std::string name;
        uint64_t value;
    };
    std::vector<Constant> constants;
    // Variable: its value, if it is const and the headers say it. It is there without a symbol as well, as for `static const int N = 1;`.
    Value value;
    // Function: its default arguments, from the first parameter that has one on; `this` does not count. A caller has to pass them itself, a
    // wrapper in C++ can leave them out.
    struct Default {
        unsigned parameter;  // from 0
        std::string written; // as in the source, for people: its names are looked up where it is written. Can be empty
        Value value;
    };
    std::vector<Default> defaults;
    // Not reported: weak and selectany (several or none may have the symbol), visibility("hidden") (a library has it and does not export it).
    // Or why the model cannot say it. Then nothing that needs it by value has an answer, either.
    // InvalidInput: Clang found a mistake in it. Unsupported: everything else.
    Result<Model> model;
};

// #define NAME something: without parameters, as it is at the end of the headers.
struct Macro {
    std::string name;
    std::string file;
    unsigned line = 0;
    std::string written; // what it stands for, other macros in it not replaced
    Value value;         // Unknown as well if it is no expression, like `extern "C"`
};

struct Message {
    bool is_error; // or a warning
    std::string text; // "file:line:column: what Clang says", or that a folder of the request is not there
};

struct Headers {
    // Each once, in the order of the source, but what a template makes behind the template, and at the end the classes that are only there
    // because a function takes or returns them. The classes that functions of those take or return are there, too, but without their members
    // (Declaration::members_left_out).
    std::vector<Declaration> declarations;
    std::vector<Macro> macros; // if HeaderRequest::macros asks for them, in the order of the source
    // With errors the declarations are what Clang understood in spite of them: do not rely on them.
    std::vector<Message> messages;
    bool has_errors() const {
        for (const Message& m : messages)
            if (m.is_error) return true;
        return false;
    }
};

// `context` owns what the declarations point to and has to live as long. An error: nothing could be read at all, as for a target that
// Clang does not know or a flag that is not in the list above.
//
// `saved` names a file that keeps the answer, since reading large headers takes seconds. If it holds the answer to this request, that is
// taken from there and Clang does not run; it is the same answer. If not, the headers are read and the file is written: when it is not
// there or damaged, the request, the current folder, a header or this library is another one, or a header is now in a folder where it is found first. All
// headers are looked at each time to tell. The file can always be deleted, and is good for one request: another one replaces it. Several
// programs may use it at the same time. Headers with errors are not kept, and if it cannot be written Headers::messages has a warning.
Result<Headers> read_headers(Context& context, const HeaderRequest& request, const std::string& saved = std::string());

} // namespace linkrule
