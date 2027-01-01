// Internal: the headers module between its two halves, parse.cpp (Clang is started) and reader.cpp (its declarations become ours).
#pragma once
#include <functional>
#include <string>
#include <vector>

#include <clang/Basic/SourceLocation.h>

#include "headers/saved.hpp"
#include "linkrule/headers.hpp"

namespace clang {
class ASTContext;
class Decl;
class Expr;
class Sema;
} // namespace clang

namespace linkrule {

// Not a gap: static, or in an anonymous namespace. Each source file that includes the header has its own.
const char* const kNothingToLink = "nothing to link to: only the source file that includes it has it";

// Pragmas that Clang acts on and does not keep, or not all of it. In the order of the source.
struct Pragmas {
    std::vector<clang::SourceLocation> packs; // #pragma pack and the like
    clang::SourceLocation member_pointers;    // the #pragma pointers_to_members that makes them larger than they need to be
};

// On a class that stands for a type which Clang does not have: nothing that mentions it can be said.
const char* const kOnlyGccHasIt = "linkrule: only GCC has this type";

// An attribute that Clang does not know: its tree does not have it. What it stands on is found by the places in the source.
struct Skipped {
    std::string name;
    clang::SourceLocation first, last; // from the last ; { or } in front of it to the next: what is declared there has it
    clang::SourceLocation brace;       // the } right in front of `first`, as in `struct S {...} __attribute__((x));`, where S has it
    bool placed = false;               // whether something was found that has it
};

struct Parsed {
    clang::Sema& sema;
    Target target;
    Pragmas pragmas;
    std::vector<Skipped> skipped; // none if the library was made with Clang, which skipped them as well
    std::vector<Declaration> declarations;
    std::vector<const clang::Decl*> from; // for each of them what Clang has
};

// The functions that read their own name in __PRETTY_FUNCTION__ or the like where the compiler works something out. cl, GCC and Clang each write it in
// their own way, so headers count its characters for each, and with that of another compiler Clang can find mistakes inside. Those are none of the headers.
std::vector<clang::SourceRange> readers_of_their_name(clang::ASTContext& ast);

// Turns everything that was parsed into declarations. `said` is what Clang says, and grows if working something out for us fails.
void read_declarations(Context& context, const std::vector<Message>& said, Parsed& parsed);

// Private or protected in the class that it stands in. A class made from a template has no access of its own for Clang: that is the template's.
bool is_hidden(const clang::Decl& d);

// What an expression comes to, if it is a constant.
Value value_of(const clang::ASTContext& ast, const clang::Expr* e);
// The macros without their values, and the lines that ask Clang for those behind the same headers. read_macros() finds the answers there.
std::vector<Macro> macros_of(clang::Sema& sema, std::string& questions);
void read_macros(clang::Sema& sema, std::vector<Macro>& macros);

// read_headers(), and `look` sees Clang's side before it is gone, for the check. `inputs` gets what was read.
Result<Headers> read_headers(Context& context, const HeaderRequest& request, const std::function<void(const Parsed&)>& look, Inputs* inputs = nullptr);

} // namespace linkrule
