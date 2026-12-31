#include "src/spelling.hpp"

namespace linkrule {

namespace {
const char* scalar_text(TypeKind kind) {
    switch (kind) {
    case TypeKind::Void: return "void";
    case TypeKind::Bool: return "bool";
    case TypeKind::Char: return "char";
    case TypeKind::SChar: return "signed char";
    case TypeKind::UChar: return "unsigned char";
    case TypeKind::WChar: return "wchar_t";
    case TypeKind::Char8: return "char8_t";
    case TypeKind::Char16: return "char16_t";
    case TypeKind::Char32: return "char32_t";
    case TypeKind::Short: return "short";
    case TypeKind::UShort: return "unsigned short";
    case TypeKind::Int: return "int";
    case TypeKind::UInt: return "unsigned int";
    case TypeKind::Long: return "long";
    case TypeKind::ULong: return "unsigned long";
    case TypeKind::LongLong: return "long long";
    case TypeKind::ULongLong: return "unsigned long long";
    case TypeKind::Int128: return "__int128";
    case TypeKind::UInt128: return "unsigned __int128";
    case TypeKind::Float16: return "_Float16";
    case TypeKind::Float: return "float";
    case TypeKind::Double: return "double";
    case TypeKind::LongDouble: return "long double";
    case TypeKind::Float128: return "__float128";
    case TypeKind::NullPtr: return "decltype(nullptr)";
    default: return nullptr;
    }
}
const char* operator_text(Operator op) {
    static const char* const kText[] = {
        "", " new", " new[]", " delete", " delete[]", "+", "-", "*", "/", "%", "^", "&", "|", "~", "!", "=", "<", ">",
        "+=", "-=", "*=", "/=", "%=", "^=", "&=", "|=", "<<", ">>", "<<=", ">>=", "==", "!=", "<=", ">=", "<=>", "&&",
        "||", "++", "--", ",", "->*", "->", "()", "[]", " co_await"};
    return kText[static_cast<int>(op)];
}
// The lowest number has no literal of its own.
std::string number_text(int64_t n) { return n == INT64_MIN ? "(-9223372036854775807LL - 1)" : std::to_string(n) + "LL"; }
} // namespace

std::string Speller::fail(const Error& error) {
    if (ok_) error_ = error;
    ok_ = false;
    return "";
}

std::string Speller::named(const std::string& name, const char* what) {
    return name.empty() ? fail(unsupported(std::string("C++ has no spelling for ") + what + " without a name")) : name;
}

bool Speller::in_pattern(uint64_t index) {
    if (pattern_of_ && index < pattern_of_->template_args.size()) return true;
    fail(invalid("a template parameter outside of a template's signature"));
    return false;
}

std::string Speller::convention(CallConv conv) {
    switch (conv) {
    case CallConv::Default: return "";
    case CallConv::Cdecl: return place_.macros + "CDECL ";
    case CallConv::Stdcall: return place_.macros + "STDCALL ";
    case CallConv::Fastcall: return place_.macros + "FASTCALL ";
    case CallConv::Thiscall: return place_.macros + "THISCALL ";
    case CallConv::Vectorcall: return place_.macros + "VECTORCALL ";
    case CallConv::SysV64: return place_.macros + "SYSV64 ";
    case CallConv::Win64: return place_.macros + "WIN64 ";
    }
    return fail(invalid("a calling convention that does not exist"));
}

// An argument for a reference is the thing itself, and an array becomes a pointer to its first element.
std::string Speller::address_of(const TemplateArg& a) {
    if (a.kind == TemplateArg::FunctionAddress ? !a.function || !a.function->type : !a.variable || !a.variable->type.type)
        return fail(invalid("a template argument is the address of nothing"));
    const Type* const to = a.type.type;
    const bool decays = to && a.variable && a.variable->type.type->kind == TypeKind::Array &&
                        same_type(QualType(to->element.type), QualType(a.variable->type.type->element.type));
    const std::string sign = decays || (to && to->kind == TypeKind::LValueRef) ? "" : "&";
    if (a.kind == TemplateArg::VariableAddress) return sign + scope(a.variable->scope) + named(a.variable->name, "a variable");
    const Function& f = *a.function;
    const std::string name = sign + scope(f.scope) + function_name(f, f.type->result);
    return f.is_template ? with_args(name, f.template_args) : name;
}

std::string Speller::args(const std::vector<TemplateArg>& args) {
    std::string s;
    for (const TemplateArg& a : args) {
        if (!s.empty() && !(a.kind == TemplateArg::Pack && a.pack.empty())) s += ", ";
        switch (a.kind) {
        case TemplateArg::TypeArg: s += type(a.type); break;
        case TemplateArg::Integral: s += "(" + type(a.type) + ")" + number_text(a.value); break;
        case TemplateArg::FunctionAddress:
        case TemplateArg::VariableAddress: s += address_of(a); break;
        case TemplateArg::NullPointer: s += "nullptr"; break;
        case TemplateArg::Template: s += scope(a.scope) + named(a.name, "a template"); break;
        case TemplateArg::Pack: s += this->args(a.pack); break;
        case TemplateArg::ParamValue:
            if (in_pattern(static_cast<uint64_t>(a.value))) s += "T" + std::to_string(a.value);
            break;
        }
    }
    return s;
}

// A space where < or > would become one word with the end of an operator's name: operator<, operator>.
std::string Speller::with_args(const std::string& name, const std::vector<TemplateArg>& args) {
    const std::string inside = this->args(args);
    const auto ends = [](const std::string& s, const std::string& with) {
        return s.size() >= with.size() && s.compare(s.size() - with.size(), with.size(), with) == 0;
    };
    return name + (ends(name, "operator<") ? " <" : "<") + inside + (ends(inside, "operator>") ? " >" : ">");
}

std::string Speller::record(const Record& r) {
    const std::string s = scope(r.scope) + named(r.name, "a class");
    return r.is_template ? with_args(s, r.template_args) : s;
}

std::string Speller::scope(const Scope* scope) {
    if (!scope) return "::";
    const std::string s = this->scope(scope->parent);
    switch (scope->kind) {
    case ScopeKind::Namespace:
    case ScopeKind::InlineNamespace:
        if (scope->name.empty())
            return place_.beside_declarations ? s : fail(unsupported("no other file can name what is in an unnamed namespace"));
        return s + scope->name + "::";
    case ScopeKind::Record: return scope->record ? record(*scope->record) + "::" : fail(invalid("the scope of a class has no class"));
    case ScopeKind::Enum:
        if (!scope->enumeration) return fail(invalid("the scope of an enumeration has no enumeration"));
        return s + named(scope->enumeration->name, "an enumeration") + "::";
    case ScopeKind::Function:
        return place_.beside_declarations ? "" : fail(unsupported("what is declared in a function has no name outside"));
    }
    return fail(invalid("a scope that does not exist"));
}

std::string Speller::qualifiers(const FunctionType& f) {
    std::string s;
    if (f.this_quals & QualConst) s += " const";
    if (f.this_quals & QualVolatile) s += " volatile";
    if (f.ref_qual == RefQual::LValue) s += " &";
    if (f.ref_qual == RefQual::RValue) s += " &&";
    if (f.is_noexcept) s += " noexcept";
    return s;
}

// Id keeps the convention from applying to a function type inside the result.
std::string Speller::result_and_convention(const FunctionType& f) {
    return f.conv == CallConv::Default ? type(f.result) + " " : place_.aliases + "Id<" + type(f.result) + "> " + convention(f.conv);
}

std::string Speller::params(const FunctionType& f, bool (*named)(QualType)) {
    std::string s = "(";
    for (size_t i = 0; i < f.params.size(); ++i)
        s += (i ? ", " : "") + type(f.params[i]) + (named && named(f.params[i]) ? " p" + std::to_string(i) : "");
    return s + (f.variadic ? f.params.empty() ? "...)" : ", ...)" : ")");
}

std::string Speller::function_name(const Function& f, QualType result) {
    switch (f.kind) {
    case FunctionKind::Constructor:
    case FunctionKind::Destructor:
        if (!f.scope || !f.scope->record) return fail(invalid("a constructor or destructor outside of a class"));
        return (f.kind == FunctionKind::Destructor ? "~" : "") + named(f.scope->record->name, "a class");
    case FunctionKind::Conversion: return "operator " + type(result);
    case FunctionKind::Literal: return "operator\"\"" + named(f.name, "a literal operator");
    default: return f.op != Operator::None ? std::string("operator") + operator_text(f.op) : named(f.name, "a function");
    }
}

std::string Speller::unqualified(const Type& t) {
    if (const char* text = scalar_text(t.kind)) return text;
    switch (t.kind) {
    case TypeKind::Pointer: return type(t.element) + "*";
    case TypeKind::LValueRef: return type(t.element) + "&";
    case TypeKind::RValueRef: return type(t.element) + "&&";
    case TypeKind::MemberPointer:
        if (!t.member_of) break;
        return place_.aliases + "MemberPtr<" + type(t.element) + ", " + record(*t.member_of) + ">";
    case TypeKind::Array: return place_.aliases + "Id<" + type(t.element) + "[" + (t.unsized ? "" : std::to_string(t.count)) + "]>";
    case TypeKind::FunctionProto:
        if (!t.function) break;
        return place_.aliases + "Id<" + result_and_convention(*t.function) + params(*t.function) + qualifiers(*t.function) + ">";
    case TypeKind::Complex: return "_Complex " + type(t.element);
    case TypeKind::Vector: return place_.aliases + "Vec<" + type(t.element) + ", " + std::to_string(t.count) + ">";
    case TypeKind::Record:
        if (!t.record) break;
        return record(*t.record);
    case TypeKind::Enum:
        if (!t.enumeration) break;
        return scope(t.enumeration->scope) + named(t.enumeration->name, "an enumeration");
    case TypeKind::TemplateParam: return in_pattern(t.count) ? "T" + std::to_string(t.count) : "";
    case TypeKind::PackExpansion:
        if (pattern_of_) return type(t.element) + "...";
        return fail(invalid("a pack expansion outside of a template's signature"));
    case TypeKind::Auto:
    case TypeKind::DecltypeAuto:
        if (pattern_of_) return t.kind == TypeKind::Auto ? "auto" : "decltype(auto)";
        return fail(invalid("a deduced type outside of a function's pattern"));
    default: break;
    }
    return fail(invalid("a type that says nothing"));
}

std::string Speller::type(QualType type) {
    if (!type.type) return fail(invalid("a type is missing"));
    std::string s = unqualified(*type.type);
    // After the type, so that it applies to a pointer itself and not to what it points to.
    if (type.quals & QualConst) s += " const";
    if (type.quals & QualVolatile) s += " volatile";
    if (type.quals & QualRestrict) s += " __restrict";
    return s;
}

} // namespace linkrule
