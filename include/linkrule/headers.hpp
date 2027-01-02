// C and C++ headers in, the declarations of model.hpp out. Optional: it needs Clang's libraries (CMake: LINKRULE_HEADERS), and nothing
// in the core knows of it. It only says what is declared, in the structs of declarations.hpp, whose save_model() writes it to be opened
// without Clang. Sizes, places and names are questions for abi.hpp.
#pragma once
#include <string>
#include <vector>

#include "linkrule/declarations.hpp"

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
