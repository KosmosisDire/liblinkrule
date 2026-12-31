// Inside the library: how C++ source spells types, scopes, template arguments and the names of functions. For the generated
// wrappers, and for the programs of verify/, which add declarations and definitions.
#pragma once
#include <string>
#include <vector>

#include "linkrule/abi.hpp"

namespace linkrule {

// What the text around a spelled name has.
struct SpellingPlace {
    // In front of the alias templates that the text has to define: Id<T> is T, Vec<T, N> a vector of N elements, and
    // MemberPtr<T, C> is T C::*.
    std::string aliases;
    // In front of the macros for calling conventions, which it has to define as well: CDECL, STDCALL...
    std::string macros;
    // The names it uses are declared in the same file, and local ones in the same function. Only there can a name in an unnamed
    // namespace be said, by leaving the namespace out, and a local one, by its name alone.
    bool beside_declarations;
};

// The first thing that has no spelling wins, as in NameWriter; the text is then of no use. Every type can have a name straight
// after it, because wrapped types go through Id: Id<int(char)>* is a pointer to a function. Aliases are transparent.
class Speller {
public:
    // `pattern_of`: the function whose Function::pattern is spelled, or null. Only there do T0, T1..., packs and `auto` mean
    // something: the text declares them.
    explicit Speller(const SpellingPlace& place, const Function* pattern_of = nullptr) : place_(place), pattern_of_(pattern_of) {}

    std::string type(QualType type);
    std::string record(const Record& record);
    std::string scope(const Scope* scope); // with :: at the end
    std::string args(const std::vector<TemplateArg>& args); // between the < and the >
    std::string with_args(const std::string& name, const std::vector<TemplateArg>& args);
    // The last part of the name, without template arguments. A conversion is named after its result, as it is spelled here.
    std::string function_name(const Function& function, QualType result);
    std::string convention(CallConv conv);
    // What stands in front of a function's name; behind it come the parameters and the qualifiers.
    std::string result_and_convention(const FunctionType& function);
    // In parentheses. Those that `named` picks are called p0, p1... by their place.
    std::string params(const FunctionType& function, bool (*named)(QualType) = nullptr);
    static std::string qualifiers(const FunctionType& function);

    // The text, unless something in it had no spelling.
    Result<std::string> finish(const std::string& text) const { return ok_ ? Result<std::string>(text) : Result<std::string>(error_); }

private:
    std::string unqualified(const Type& type);
    std::string named(const std::string& name, const char* what);
    std::string address_of(const TemplateArg& arg);
    std::string fail(const Error& error); // nothing
    bool in_pattern(uint64_t index);

    const SpellingPlace place_;
    const Function* const pattern_of_;
    bool ok_ = true;
    Error error_ = Error();
};

} // namespace linkrule
