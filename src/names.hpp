// Inside the library: how every symbol is put together, for names.cpp and for whoever needs the name of something that
// is not itself a declaration (vtables, type info, thunks, guard variables).
//
// Such a name is fixed text with encoded declarations and types in between (special_names.cpp has them), for example:
//   Itanium    vtable              {"TV", record_name}                   _ZTV1A
//              thunk               {"Th16_", function}                   _ZTh16_N1A1fEv    ("n16" for -16)
//              type info           {"TI", type}                          _ZTI1A
//   Microsoft  vtable              {"?_7", record_name, "6B@"}           ??_7A@@6B@
//              vtable in a base    {"?_7", record_name, "6B", record_name, "@"}
//              type descriptor     {"?_R0", type_result, "@8"}           ??_R0?AUA@@@8
//              adjustor thunk      {function_name, "W7", function_type}  ?f@A@@W7EAAXXZ
// Substitutions (Itanium) and back-references (Microsoft) run through all the pieces, as the ABIs require.
#pragma once
#include <deque>
#include <string>
#include <vector>

#include "linkrule/abi.hpp"

namespace linkrule {

struct NamePiece {
    enum Kind {
        Text,
        Type,
        TypeResult,   // Microsoft: a type as it is written for a function result, with ?A before a class
        RecordName,   // a class; Microsoft: the qualified name alone
        ConstructionBase, // Itanium: the class behind the offset in the name of a construction vtable
        Function,     // the whole encoding: name and signature
        FunctionName, // Microsoft: the qualified name alone
        Convention,   // Microsoft: the letter for the calling convention of a function
        FunctionType, // Microsoft: what follows the letter for access and virtual
        Variable,
        VariableName,  // Itanium: as the names of what belongs to a variable have it
        VariableScope, // Microsoft: what follows the name of the variable and stands before its type
        SourceName,    // Microsoft: `text` as a name of its own, which the compiler made up
    };
    Kind kind;
    std::string text;
    QualType type;
    const linkrule::Function* function;
    StructorVariant variant;
    const linkrule::Variable* variable;
    const Record* record;

    NamePiece(const char* t) : NamePiece(Text) { text = t; }
    NamePiece(const std::string& t) : NamePiece(Text) { text = t; }
    NamePiece(Kind k, QualType t) : NamePiece(k) { type = t; }
    NamePiece(Kind k, const linkrule::Function& f, StructorVariant v) : NamePiece(k) {
        function = &f;
        variant = v;
    }
    NamePiece(Kind k, const Record& r) : NamePiece(k) { record = &r; }
    NamePiece(const linkrule::Variable& v) : NamePiece(Variable) { variable = &v; }
    NamePiece(Kind k, const linkrule::Variable& v) : NamePiece(k) { variable = &v; }
    NamePiece(Kind k, const std::string& t) : NamePiece(k) { text = t; }

private:
    explicit NamePiece(Kind k) : kind(k), function(nullptr), variant(StructorVariant::Complete), variable(nullptr), record(nullptr) {}
};

// The finished symbol: "_Z" or "?" in front, the platform's prefix, and the hashed form of a long Microsoft name.
Result<std::string> symbol_of(Records& all, const std::vector<NamePiece>& pieces);
// What symbol_name() answers, for rules that need the name themselves.
Result<std::string> name_of(Records& all, const Function& function, StructorVariant variant);
Result<std::string> name_of(Records& all, const SpecialSymbol& symbol);
std::string microsoft_hash(const std::string& name); // that form

// What stands behind it, one per ABI, without anything in front.
Result<std::string> itanium_name(Records& all, const std::vector<NamePiece>& pieces);
Result<std::string> microsoft_name(Records& all, const std::vector<NamePiece>& pieces);

// Numbers in names. Itanium: 5.1.10, what stands between S and _, or behind the name of a temporary. Microsoft: 1 to 10 are
// one digit, one less. Others are hexadecimal with the digits A to P, ended by @.
std::string itanium_sequence(size_t index);
std::string microsoft_number(uint64_t magnitude, bool negative);
std::string signed_number(int64_t n); // Microsoft's
Error only_in_its_file(); // why something with Symbol::InEachFile has no name
std::string with_prefix(const Abi& abi, const std::string& symbol); // the target's "_", if it has one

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

    // The function template whose pattern is being written, or null: only there do template parameters mean something.
    const Function* template_ = nullptr;
    // While it lives, `f` is that template.
    class Inside {
    public:
        Inside(NameWriter& writer, const Function* f) : writer_(writer), before_(writer.template_) { writer.template_ = f; }
        ~Inside() { writer_.template_ = before_; }
        Inside(const Inside&) = delete;
        Inside& operator=(const Inside&) = delete;

    private:
        NameWriter& writer_;
        const Function* const before_;
    };
    // Whether the template has a parameter with this index; fails when not. Only what a name is made of is looked at: not the
    // pattern in Microsoft names, not the real parameters of a template in Itanium ones, no signature behind extern "C".
    bool has_param(uint64_t index) {
        if (template_ && index < template_->template_args.size()) return true;
        fail(Error{Errc::InvalidInput, "a template parameter outside of a template's signature"});
        return false;
    }

private:
    bool ok_ = true;
    Error error_ = Error();
};

// Microsoft: the pieces of what a pointer to a virtual member points to (SpecialKind::VirtualCallThunk). Also in the names
// of templates that have one as an argument.
std::vector<NamePiece> virtual_call_thunk(const Abi& abi, const Function& function, int64_t slot);

// extern "C", main, and on Windows its relatives: the name in the source is the symbol.
bool has_plain_name(const AbiFacts& facts, const Function& function);

// Which source files can have the same thing, and so share it. The last one of several counts. Unknown: a template that may be
// explicitly specialized, which the model does not say.
enum class Files { Many, Unknown, One };
Files files_with(const Abi& abi, QualType type);
// Who has the symbol of a constructor or destructor that nobody wrote: for whoever makes one. That a class is dllimport, so that
// its library has them as well, the model does not say; a wrapper reaches them there, too.
Symbol symbol_of_unwritten(const Abi& abi, const Record& record);

// The type that typeid sees; `made` holds the array types that this needs.
QualType typeid_type(const Abi& abi, QualType type, std::deque<Type>& made);

// Nothing wrong, or that the symbol of this variable, or of the guard that is as thread_local as it is, cannot be known.
Result<bool> check_thread_local(const Abi& abi, const Variable& variable);

// Why the value of a template argument cannot be one of its type, or false.
Result<bool> check_integral(Records& all, const TemplateArg& arg);

} // namespace linkrule
