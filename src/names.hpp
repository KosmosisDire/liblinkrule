// Inside the library: how every symbol is put together, for names.cpp and for whoever needs the name of something that
// is not itself a declaration (vtables, type info, thunks, guard variables).
//
// Such a name is fixed text with encoded declarations and types in between, for example:
//   Itanium    vtable              {"TV", type}                          _ZTV1A
//              thunk               {"Th16_", function}                   _ZTh16_N1A1fEv    ("n16" for -16)
//              type info           {"TI", type}                          _ZTI1A
//   Microsoft  vtable              {"?_7", record_name, "6B@"}           ??_7A@@6B@
//              vtable in a base    {"?_7", record_name, "6B", record_name, "@"}
//              type descriptor     {"?_R0", type_result, "@8"}           ??_R0?AUA@@@8
//              adjustor thunk      {function_name, "W7", function_type}  ?f@A@@W7EAAXXZ
// Substitutions (Itanium) and back-references (Microsoft) run through all the pieces, as the ABIs require.
#pragma once
#include <string>
#include <vector>

#include "linkrule/abi.hpp"

namespace linkrule {

struct NamePiece {
    enum Kind {
        Text,
        Type,
        TypeResult,   // Microsoft: a type as it is written for a function result, with ?A before a class
        RecordName,   // Microsoft: the qualified name alone
        Function,     // the whole encoding: name and signature
        FunctionName, // Microsoft: the qualified name alone
        FunctionType, // Microsoft: what follows the letter for access and virtual
        Variable,
    };
    Kind kind;
    std::string text;
    QualType type;
    const linkrule::Function* function;
    StructorVariant variant;
    const linkrule::Variable* variable;

    NamePiece(const char* t) : NamePiece(Text) { text = t; }
    NamePiece(const std::string& t) : NamePiece(Text) { text = t; }
    NamePiece(Kind k, QualType t) : NamePiece(k) { type = t; }
    NamePiece(Kind k, const linkrule::Function& f, StructorVariant v) : NamePiece(k) {
        function = &f;
        variant = v;
    }
    NamePiece(const linkrule::Variable& v) : NamePiece(Variable) { variable = &v; }

private:
    explicit NamePiece(Kind k) : kind(k), function(nullptr), variant(StructorVariant::Complete), variable(nullptr) {}
};

// The finished symbol: "_Z" or "?" in front, the platform's prefix, and the hashed form of a long Microsoft name.
Result<std::string> symbol_of(const Abi& abi, const std::vector<NamePiece>& pieces);

// What stands behind it, one per ABI, without anything in front.
Result<std::string> itanium_name(const Abi& abi, const std::vector<NamePiece>& pieces);
Result<std::string> microsoft_name(const Abi& abi, const std::vector<NamePiece>& pieces);

// The first error wins; what is written after it does not matter.
class NameWriter {
public:
    Result<std::string> result() const { return ok_ ? Result<std::string>(out_) : Result<std::string>(error_); }

protected:
    std::string out_;
    void fail(const Error& error) {
        if (ok_) error_ = error;
        ok_ = false;
    }
    void absorb(const NameWriter& other) {
        if (!other.ok_) fail(other.error_);
    }

private:
    bool ok_ = true;
    Error error_ = Error();
};

// extern "C", main, and on Windows its relatives: the name in the source is the symbol.
bool has_plain_name(const AbiFacts& facts, const Function& function);

// Why the value of a template argument cannot be one of its type, or false.
Result<bool> check_integral(const Abi& abi, const TemplateArg& arg);

} // namespace linkrule
