// C++ source that makes C++ functions callable for everybody who can call C, with exceptions as results. For what has no symbol of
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

// What to wrap: a function or a variable, whose address the wrapper then returns. A constructor or destructor that nobody wrote is
// a Function, too, with the class as its scope.
struct WrapperItem {
    const Function* function = nullptr;
    const Variable* variable = nullptr;
    const ResultLayout* result = nullptr; // the caller's own, or null for the usual one: state, then value or text and length
    WrapperItem(const Function* f, const ResultLayout* r = nullptr) : function(f), result(r) {}
    WrapperItem(const Variable* v, const ResultLayout* r = nullptr) : variable(v), result(r) {}
};

struct Wrapper {
    // The wrapper itself, an extern "C" function to ask symbol_name() and call_plan() about. It returns nothing and takes
    //   - the address of the memory for the ResultLayout,
    //   - for a member function, constructor or destructor the address of the object: for a constructor that of the memory for it,
    //   - the parameters. Integers up to 64 bits, float, double and pointers are as in C++, an enumeration is its integer, and a
    //     reference is an address. Of everything else it takes the address, too, and moves from there, or copies what cannot be
    //     moved: the caller still ends it.
    const Function* function = nullptr;
    ResultLayout result;
};

struct Wrappers {
    std::string source;
    std::vector<Result<Wrapper>> items; // one for each asked, or why it is not in the source
};

// `includes` are the headers that declare all of it: `<string>`, or `"shop.hpp"` with or without quotes. `unit` begins every symbol, so two
// texts in one program need two units. The source also defines `void <unit>_free(void*)`. LINKRULE_EXPORT stands in front of every
// function; define it when the text goes into a DLL. What the answers point to is made in `context`.
//
// The text does not compile if the library or compiler is another one than was asked about: it takes every function and variable by its
// exact type and compares the sizes of classes. Only a constructor cannot be taken like that. One that needs
// other numbers, enumerations or pointers does not compile, but one that takes what a described class or reference converts to does.
// A specialization of a constructor template is refused.
// The model does not know everything: private classes in a signature, or a friend declared only in its class, do not compile either.
//
// It answers for every target, confirmed or not (evidence.hpp): what it takes for granted is compared by the compiler that gets the text.
// The questions about the wrappers are asked as usual.
//
// A virtual function is called as the object has it, and a virtual destructor ends the whole object. A wrapper never lets an exception
// out. So a thread that is cancelled (pthread_cancel) in one ends the program with glibc. Without exceptions (-fno-exceptions, or cl
// without /EHsc) the state is always value_state.
Result<Wrappers> write_wrappers(const Abi& abi, Context& context, const std::string& unit, const std::vector<std::string>& includes,
                                const std::vector<WrapperItem>& items);

} // namespace linkrule
