// Internal: the headers module between its two halves, parse.cpp (Clang is started) and reader.cpp (its declarations become ours).
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "linkrule/headers.hpp"

namespace clang {
class Decl;
class Sema;
} // namespace clang

namespace linkrule {

struct Parsed {
    clang::Sema& sema;
    std::vector<Declaration> declarations;
    std::vector<const clang::Decl*> from; // for each of them what Clang has
};

// Turns everything that was parsed into declarations. `errors` counts Clang's errors so far: working something out for us can add some.
void read_declarations(Context& context, const Target& target, const std::function<unsigned()>& errors, Parsed& parsed);

// read_headers(), and `look` sees Clang's side before it is gone. For the check.
Result<Headers> read_headers(Context& context, const HeaderRequest& request, const std::function<void(const Parsed&)>& look);

} // namespace linkrule
