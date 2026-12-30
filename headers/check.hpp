// Internal: the check of the headers module between its parts. check_clang.cpp compares what was read with Clang, check_compilers.cpp writes
// questions for the real compilers, check.cpp has the command line and the mistakes made on purpose.
#pragma once
#include <map>
#include <string>
#include <vector>

#include <clang/AST/DeclCXX.h>
#include <llvm/Support/JSON.h>

#include "headers/reader.hpp"
#include "linkrule/abi.hpp"

namespace linkrule {

// Without what is only true of this one: names between quotes.
std::string general(const std::string& reason);

// Everything that was read against Clang, for `abi`: how many of each kind are there, equal, declined and why.
llvm::json::Object compare_with_clang(const Abi& abi, const Parsed& parsed);
// Questions for the compiler that the headers were read for, and the core's answers.
llvm::json::Object ask_the_compiler(const Abi& abi, const Parsed& parsed);

} // namespace linkrule
