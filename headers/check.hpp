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

// Two mistakes of the core that real headers showed. Until they are repaired such classes are counted as known to be wrong, and the
// compiler has to disagree about each.

// Whether something inside of a class has a deleted copy that is not written `const X&`: Microsoft's std::pair has
// `operator=(const volatile pair&) = delete`, and a template that assigns. Record can only say Deleted, and the core takes the class
// around it for trivially copyable. Clang says no to all of them.
bool odd_copy_inside(const clang::CXXRecordDecl& c);
// cl says no only to a class that is assigned by calling that template, not where assigning is deleted. GCC says yes to all.
bool odd_copy_for_cl(clang::Sema& sema, clang::CXXRecordDecl& c);
// For Clang alone, what is in an anonymous union counts as if it were in the class itself: with a member that has a move constructor of
// its own, neither is trivially copyable. With a named union the class is, for its assignments and constructors are deleted.
bool copied_like_its_anonymous_union(const clang::CXXRecordDecl& c);

// Everything that was read against Clang, for `abi`: how many of each kind are there, equal, declined and why.
llvm::json::Object compare_with_clang(const Abi& abi, const Parsed& parsed);
// Questions for the compiler that the headers were read for, and the core's answers.
llvm::json::Object ask_the_compiler(const Abi& abi, const Parsed& parsed);

} // namespace linkrule
