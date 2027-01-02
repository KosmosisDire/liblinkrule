// Inside the library: how C++ source spells types, scopes, template arguments and the names of functions. For the generated
// wrappers, and for the programs of verify/, which add declarations and definitions.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "linkrule/abi.hpp"

namespace linkrule {

// What the text around a spelled name has.
struct SpellingPlace {
    // In front of what spelling_helpers() and vector_helpers() define. The alias templates: Id<T> is T, Vec<T, N> a vector of N elements, and
    // MemberPtr<T, C> is T C::*. Nothing, or a namespace with :: behind it.
    std::string aliases;
    // The macros for calling conventions: CDECL, STDCALL...
    std::string macros;
    // The names it uses are declared in the same file, and local ones in the same function. Only there can a name in an unnamed
    // namespace be said, by leaving the namespace out, and a local one, by its name alone.
    bool beside_declarations;
    bool noexcept_in_types; // from C++17 on it is part of a type; before, an alias for a type cannot have it
    // Private and protected types: nothing (they are named like all others, as by who may use them), or refused, or by an alias
    // that the text has to introduce, which takes C++14: see Speller::hidden().
    enum Hidden { Named, Refused, ByAlias } hidden;
};

// The first thing that has no spelling wins, as in NameWriter; the text is then of no use. Every type can have a name straight
// after it, because wrapped types go through Id: Id<int(char)>* is a pointer to a function. Aliases are transparent.
class Speller {
public:
    // `pattern_of`: the function whose Function::pattern is spelled, or null. Only there do T0, T1..., packs and `auto` mean
    // something: the text declares them.
    explicit Speller(const SpellingPlace& place, const Function* pattern_of = nullptr) : place_(place), pattern_of_(pattern_of) {}
    // For type_name(): without aliases and macros, as people write it. Then a name cannot always stand behind a type.
    Speller();

    std::string type(QualType type);
    std::string record(const Record& record);
    std::string enumeration(const Enum& enumeration);
    std::string scope(const Scope* scope); // with :: at the end
    // The same for what a function or variable itself is in, in a file that includes its header: an unnamed namespace there is left out. Not for
    // that of a type: who calls a wrapper has the type from another file, where it is another one.
    std::string scope_beside(const Scope* scope);
    std::string args(const std::vector<TemplateArg>& args); // between the < and the >
    std::string with_args(const std::string& name, const std::vector<TemplateArg>& args);
    // The last part of the name, without template arguments. A conversion is named after its result, as it is spelled here.
    std::string function_name(const Function& function, QualType result);
    std::string convention(CallConv conv);
    // What stands in front of a function's name; behind it come the parameters and the qualifiers.
    std::string result_and_convention(const FunctionType& function);
    // In parentheses. Those that `named` picks are called p0, p1... by their place.
    std::string params(const FunctionType& function, bool (*named)(QualType) = nullptr);
    static std::string qualifiers(const FunctionType& function, bool with_noexcept = true);

    // The private and protected types that were spelled as Hidden<number>: number and type. The text has to have introduce() for each
    // in front of it.
    const std::map<std::string, std::string>& hidden() const { return hidden_; }

    // The text, unless something in it had no spelling.
    Result<std::string> finish(const std::string& text) const { return ok_ ? Result<std::string>(text) : Result<std::string>(error_); }

private:
    std::string unqualified(const Type& type);
    std::string declared(QualType type, std::string inner); // `inner`: what stands where a declaration has the name
    std::string number(const TemplateArg& arg);
    std::string named(const std::string& name, const char* what);
    std::string address_of(const TemplateArg& arg);
    std::string fail(const Error& error); // nothing
    bool in_pattern(uint64_t index);
    bool is_hidden(Access access);
    bool has_hidden_address(const std::vector<TemplateArg>& args);
    std::string alias(const std::string& plain);
    template <class Written> std::string introduced(const Written& written);

    const SpellingPlace place_;
    const Function* const pattern_of_;
    const bool plain_ = false;
    bool ok_ = true;
    Error error_ = Error();
    std::map<std::string, std::string> hidden_;
    bool introducing_ = false; // inside of what stands behind an alias, where everything can be named
};

// The aliases and macros that spelled names use, and Vec, which needs <immintrin.h> with cl.
std::string spelling_helpers(const SpellingPlace& place);
std::string vector_helpers(const SpellingPlace& place);
// What Hidden<number> needs, and the line that says which type it is. Who may name a type is not asked in an explicit instantiation
// [temp.spec], and a friend with a deduced result carries it out of there.
std::string hidden_helpers(const SpellingPlace& place);
std::string introduce(const SpellingPlace& place, const std::string& number, const std::string& type);

// FNV-1a as 16 digits: the same everywhere, unlike std::hash.
std::string hash_of(const std::string& text);

} // namespace linkrule
