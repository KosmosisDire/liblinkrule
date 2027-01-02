// Internal: the check of the headers module between its parts. check_clang.cpp compares what was read with Clang, check_compilers.cpp writes
// questions for the real compilers, check_saved.cpp saves and loads it, check.cpp has the command line and the mistakes made on purpose.
#pragma once
#include <map>
#include <string>
#include <vector>

#include <clang/AST/DeclCXX.h>
#include <llvm/Support/JSON.h>

#include "headers/reader.hpp"
#include "linkrule/abi.hpp"

namespace linkrule {

template <class T> llvm::json::Object by_name(const std::map<std::string, T>& values) {
    llvm::json::Object all;
    for (const auto& v : values) all[v.first] = v.second;
    return all;
}

// Without what is only true of this one: names between quotes.
std::string general(const std::string& reason);

// Everything that was read against Clang, for `abi`: how many of each kind are there, equal, declined and why.
llvm::json::Object compare_with_clang(const Abi& abi, const Parsed& parsed);
// Questions for the compiler that the headers were read for, and the core's answers. `ours`: a few lines of ours, whose functions with a body can
// be asked for, too; those of a library are too many, and not all of them compile.
llvm::json::Object ask_the_compiler(const Abi& abi, const Parsed& parsed, bool ours);

// check_saved.cpp: what is wrong with a model that was saved and loaded, and with when a saved one is taken. `folder` is for its files,
// `reader` what reader_hash.cmake says about the sources now.
std::vector<std::string> through_a_file(const Abi& abi, const Headers& headers, const std::string& mistake = "");
std::vector<std::string> when_files_change(const std::string& folder, const std::string& reader, const std::string& mistake);

} // namespace linkrule
