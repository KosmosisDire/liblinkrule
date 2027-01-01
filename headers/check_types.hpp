// Internal: whether a type of the model is a type of Clang's, looked at level by level. For the check; shares nothing with the reader.
#pragma once
#include <map>
#include <string>

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>

#include "headers/reader.hpp"

namespace linkrule {

// `using X = struct {...};`: for GCC the class has no name then, which Clang does not show.
bool has_no_name_for_gcc(const clang::TagDecl& d, const Target& target);

class Types {
public:
    explicit Types(const Parsed& parsed);

    // What is not the same, with the way to it; empty if they are one type, written the same way.
    std::string differs(QualType ours, clang::QualType theirs);
    std::string function(const FunctionType& ours, const clang::FunctionProtoType& theirs, bool member);

private:
    const clang::ASTContext& ast_;
    const Target target_;
    // Which class or enumeration of Clang's one of ours is, and back: the first meeting decides if the list does not have it.
    std::map<const void*, const clang::Decl*> theirs_;
    std::map<const clang::Decl*, const void*> ours_;

    std::string same_declaration(const void* ours, const std::string& name, const clang::TagDecl& theirs);
};

} // namespace linkrule
