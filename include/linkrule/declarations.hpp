// What the headers of a library declare, and the file that keeps it: a model. Whoever has Clang reads the headers once with read_headers() of
// headers.hpp, writes the model with save_model(), and gives it away with the library and its compiled wrappers. Every other program opens it
// with open_model() and asks all that abi.hpp and wrappers.hpp answer, without Clang, the headers or a C++ compiler. docs/ahead-of-time.md.
#pragma once
#include <string>
#include <vector>

#include "linkrule/model.hpp"
#include "linkrule/result.hpp"
#include "linkrule/target.hpp"

namespace linkrule {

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
    // because a function takes or returns them, or one of the library, outside the folders of the system, names them behind a pointer or a reference. The classes that functions of those take or return are there, too, but without their members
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

// The model as bytes, for the target that the headers were read for. They are the same on every computer, and say nothing of it but the names
// of files in Declaration::file and the like. Target::accept_unverified is not in them: that is for whoever asks to decide.
// Unsupported if types are nested deeper than open_model() takes: names 100, classes in or below each other 200. Real headers have about 50.
// Also if long texts are in it so often that they come to 50 times the bytes. InvalidInput if something is missing, like the type of a field.
Result<std::string> save_model(const Headers& headers, const Target& target);

// Who built the library, to make the Abi for its model. accept_unverified is false.
Result<Target> model_target(const std::string& bytes);

// What save_model() was given, with every answer about it the same; `context` owns it as with read_headers(). Refused, with the reason:
// - Unsupported: another version of the format than this library's, so read the headers again; or nested deeper, or with more repeated text, than save_model() writes it.
// - InvalidInput: a model for another target than `target`; bytes that are cut, damaged or no model at all. Any bytes may be given.
// It is as good as the headers were: nothing tells whether the library has changed since, as it does for the file of read_headers().
Result<Headers> open_model(Context& context, const Target& target, const std::string& bytes);

} // namespace linkrule
