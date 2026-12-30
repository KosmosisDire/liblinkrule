// What real compilers have confirmed. The library answers a question only for compilers that were asked the same kind of
// question by a check (docs/verification.md); for all others it returns Errc::Unverified, unless Target::accept_unverified.
#pragma once
#include <vector>

#include "linkrule/target.hpp"

namespace linkrule {

enum class Question {
    Scalars,       // layout_of() a built-in type or a pointer
    Layout,        // layout_of() any other type, record_layout(), record_traits()
    Calls,         // call_plan()
    Lifetime,      // structor_call(), array_cookie(), allocation(), and call_plan() of a constructor or destructor, with Calls
    LlvmViews,     // llvm_call(), of a plan that is right
    Names,         // symbol_name() of a function or variable
    SpecialNames,  // symbol_name() of a SpecialSymbol
    VirtualTables, // virtual_tables()
    VirtualCalls,  // virtual_call()
    TypeInfo,      // type_info_of()
    MemberPointers,   // member_pointer_layout(), member_pointer_to(), member_pointer_conversion()
    MemberPointerUse, // member_pointer_use(): only a program can show it
};
enum { kQuestions = static_cast<int>(Question::MemberPointerUse) + 1 };
const char* question_name(Question question); // "function calls"

enum class Seen {
    Never,
    // What the compiler wrote was compared: symbols in object files, tables in assembly, sizes and places that its optimizer
    // worked out. A name has nothing more to see. Of virtual tables these are the entries: `sub_vtts`, `vtordisps` and
    // `vptr_offset`, which only a constructor uses, were then seen in programs for other targets alone.
    Compiled,
    Ran, // programs ran as well, and agreed
};

// One row of the table: these versions with these standards, every one of them seen.
struct Confirmed {
    const char* target; // as target_name() writes it
    Compiler compiler;
    int first, last; // major versions; of MSVC 1944 for 19.44, where every minor version counts
    std::vector<int> standards;
    std::vector<Question> ran, compiled;
};
const std::vector<Confirmed>& confirmed();

// Whether, and how, a compiler has confirmed answers of this kind for exactly this target.
Seen how_seen(const Target& target, Question question);

} // namespace linkrule
