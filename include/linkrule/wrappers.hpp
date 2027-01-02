// C++ source that makes C++ functions callable for everybody who can call C, with exceptions as results, and the other way: C++ functions
// that call one of C, with its errors as exceptions. For what has no symbol of
// its own (templates, inline functions), and for a language that cannot let an exception pass. The user compiles the text with the
// compiler and flags of the C++ library; call_plan(), llvm_call() and symbol_name() then say how to call what is in it.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "linkrule/abi.hpp"

namespace linkrule {

// The memory that the caller gives for the answer of a wrapper. Offsets and sizes are in bytes.
struct ResultLayout {
    uint64_t size = 0;
    uint64_t align = 0;
    uint64_t state_offset = 0;
    unsigned state_size = 4; // 1, 2, 4 or 8
    int64_t value_state = 0;     // it returned
    int64_t exception_state = 1; // it threw a std::exception
    int64_t other_state = 2;     // it threw something else
    // With value_state: the value, made in place, which the caller has to end with its destructor. Of a reference its address.
    // Nothing for void.
    uint64_t value_offset = 0;
    // With the other two: a char* and a size_t. A copy of what(), with a zero behind it, to be freed with <unit>_free. Null and 0
    // if it was no std::exception or there was no memory.
    uint64_t text_offset = 0;
    uint64_t length_offset = 0;
};

// What to wrap: a function or a variable, whose address the wrapper then returns: with Symbol::InEachFile that of the one in the file of the text. A constructor or destructor that nobody wrote is
// a Function, too, with the class as its scope.
struct WrapperItem {
    const Function* function = nullptr;
    const Variable* variable = nullptr;
    const ResultLayout* result = nullptr; // the caller's own, or null for the usual one: state, then value or text and length
    // Defines and DefinesOwn are the other way: the text defines the C++ function, and the language defines the C function, whose errors
    // then are exceptions of C++. Only for that: what cannot fail the language defines itself, as symbol_name() and call_plan() say.
    // - Defines: a function that the headers declare and nobody else defines.
    // - DefinesOwn: one that no header knows, with a name of the text's own. Of `function` only the type counts, whether it is a Method, and
    //   scope and name, to tell it from others. For a callback, or for the slot of a table in the language's own class. A slot whose
    //   thunk would adjust the result needs one with the type of the overridden function: an exception cannot pass such a thunk.
    // CallsForPart: a constructor or destructor of a class that one of the language's own is derived from, also of an abstract class or a protected
    // one. It makes or ends only that part of the object. Behind such a constructor the language stores the pointers to its own tables, which
    // virtual_tables() describes; the text's destructor needs none of them. The inline virtual functions of the class, which no library has to
    // have, get their symbols in this text, for the entries that the language does not override. Not for a class with virtual bases.
    enum Way { Calls, Defines, DefinesOwn, CallsForPart } way = Calls;
    WrapperItem(const Function* f, const ResultLayout* r = nullptr, Way w = Calls) : function(f), result(r), way(w) {}
    WrapperItem(const Variable* v, const ResultLayout* r = nullptr) : variable(v), result(r) {}
};

struct Wrapper {
    // The wrapper itself, an extern "C" function to ask symbol_name() and call_plan() about. It returns nothing and takes
    //   - the address of the memory for the ResultLayout,
    //   - for a member function, constructor or destructor the address of the object: for a constructor that of the memory for it,
    //   - the parameters. Integers up to 64 bits, float, double and pointers are as in C++, an enumeration is its integer, and a
    //     reference is an address. Of everything else it takes the address, too, and moves from there, or copies what cannot be
    //     moved: the caller still ends it.
    //
    // The other way the language defines it, and is called with the same. It makes the value or the text (with <unit>_alloc) in the memory for
    // the ResultLayout, and returns; only then C++ throws, so no exception ever passes a frame of the language. C++ ends the value, frees the
    // text and ends its own arguments.
    const Function* function = nullptr;
    const Function* defined = nullptr; // the other way: the C++ function, to ask symbol_name() about
    ResultLayout result;
};

struct Wrappers {
    std::string source;
    std::vector<Result<Wrapper>> items; // one for each asked, or why it is not in the source
};

// `includes` are the headers that declare all of it: `<string>`, or `"shop.hpp"` with or without quotes. `unit` begins every symbol, so two
// texts in one program need two units, or all but one are compiled with LINKRULE_FREE_ELSEWHERE defined, and nothing is wrapped in two of them: a wrapper has
// the same name in whichever it is. The source also defines `void <unit>_free(void*)`. LINKRULE_EXPORT stands in front of every
// function; define it when the text goes into a DLL. What the answers point to is made in `context`.
//
// The text does not compile if the library or compiler is another one than was asked about: it takes every function and variable by its
// exact type and compares the sizes of classes. Only a constructor, and a friend that only its class declares (Function::friend_of), cannot be taken
// like that: they are called with arguments of exactly these types. One that needs
// other numbers, enumerations or pointers does not compile, but one that takes what a described class or reference converts to does.
// Of a constructor template it is the constructor that C++ picks for arguments of exactly these types: nobody can say which one is meant.
// With items that define C++ functions there is also `char* <unit>_alloc(size_t length)`, for the text of an error: with room for a zero behind
// it, which is there already, or null without memory. What is thrown is `error`, a class that is made from a const char*: the name with
// its scope, declared in `includes`. A state 2 without a text gives one that says so. Refused are noexcept functions and destructors, which
// cannot throw, constructors, templates, and results that can be neither moved nor copied. Such a text does not compile without exceptions.
// A function that is declared with dllimport cannot be implemented: compilers take the definition with a warning, but it is then one of
// this file, and whoever calls that of the DLL does not come here.
//
// A private or protected type in a public signature (Record::access, Enum::access) is named by a detour that needs C++14, and refused before.
// Refused is a friend that only its class declares if it is a template or takes neither the class, nor one derived from it, nor a
// class or enumeration inside it: C++ could find another function.
//
// It answers for every target, confirmed or not (evidence.hpp): what it takes for granted is compared by the compiler that gets the text.
// The questions about the wrappers are asked as usual.
//
// A virtual function is called as the object has it, and a virtual destructor ends the whole object. A wrapper never lets an exception
// out. So a thread that is cancelled (pthread_cancel) in one ends the program with glibc. Without exceptions (-fno-exceptions, or cl
// without /EHsc) the state is always value_state.
Result<Wrappers> write_wrappers(const Session& session, Context& context, const std::string& unit, const std::vector<std::string>& includes,
                                const std::vector<WrapperItem>& items, const std::string& error = "::std::runtime_error");

} // namespace linkrule
