// Internal: the headers module between its two halves, parse.cpp (Clang is started) and reader.cpp (its declarations become ours).
#pragma once
#include <functional>
#include <string>
#include <vector>

#include <clang/Basic/SourceLocation.h>

#include "linkrule/headers.hpp"

namespace clang {
class Decl;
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
// In front of the name of an attribute of GCC that Clang does not know and that changes what is in a class: parse.cpp puts an annotation in
// its place.
const char* const kSkipped = "linkrule: Clang skips ";

struct Parsed {
    clang::Sema& sema;
    Target target;
    Pragmas pragmas;
    std::vector<Declaration> declarations;
    std::vector<const clang::Decl*> from; // for each of them what Clang has
};

// Turns everything that was parsed into declarations. `said` is what Clang says, and grows if working something out for us fails.
void read_declarations(Context& context, const std::vector<Message>& said, Parsed& parsed);

// read_headers(), and `look` sees Clang's side before it is gone. For the check.
Result<Headers> read_headers(Context& context, const HeaderRequest& request, const std::function<void(const Parsed&)>& look);

} // namespace linkrule
