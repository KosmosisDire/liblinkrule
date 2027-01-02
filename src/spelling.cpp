#include "spelling.hpp"

namespace linkrule {

namespace {
const char* scalar_text(TypeKind kind) {
    static const char* const kCodes[] = { // in the order of TypeKind
        "void", "bool", "char", "signed char", "unsigned char", "wchar_t", "char8_t", "char16_t", "char32_t", "short",
        "unsigned short", "int", "unsigned int", "long", "unsigned long", "long long", "unsigned long long", "__int128",
        "unsigned __int128", "_Float16", "float", "double", "long double", "__float128", "decltype(nullptr)"};
    static_assert(sizeof kCodes / sizeof *kCodes == static_cast<size_t>(TypeKind::LastScalar) + 1, "one for each");
    return kind <= TypeKind::LastScalar ? kCodes[static_cast<int>(kind)] : nullptr;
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

SpellingPlace for_people() {
    SpellingPlace place = SpellingPlace();
    place.beside_declarations = place.noexcept_in_types = true;
    return place;
}
std::string qualifiers_of(unsigned quals) {
    return std::string(quals & QualConst ? " const" : "") + (quals & QualVolatile ? " volatile" : "") + (quals & QualRestrict ? " __restrict" : "") +
           (quals & QualUnaligned ? " __unaligned" : "");
}
} // namespace

Speller::Speller() : place_(for_people()), pattern_of_(nullptr), plain_(true) {}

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

bool Speller::is_hidden(Access access) {
    if (access == Access::Public || place_.hidden == SpellingPlace::Named || introducing_) return false;
    if (place_.hidden == SpellingPlace::Refused) fail(unsupported("a private or protected type, which C++ can only name from C++14 on, and Clang from version 8 (Apple's from 11) on"));
    return true;
}

// `&Outer::f` as a template argument, where f is private: then the class with this argument is what gets the alias.
bool Speller::has_hidden_address(const std::vector<TemplateArg>& args) {
    for (const TemplateArg& a : args)
        if ((a.kind == TemplateArg::FunctionAddress && a.function && is_hidden(a.function->access)) ||
            (a.kind == TemplateArg::VariableAddress && a.variable && is_hidden(a.variable->access)) || (a.kind == TemplateArg::Pack && has_hidden_address(a.pack)))
            return true;
    return false;
}

std::string Speller::alias(const std::string& plain) {
    const std::string number = "0x" + hash_of(plain) + "ull";
    hidden_[number] = plain;
    return place_.aliases + "Hidden<" + number + ">";
}

std::string Speller::convention(CallConv conv) {
    if (plain_) {
        static const char* const kText[] = {"", "__cdecl ", "__stdcall ", "__fastcall ", "__thiscall ", "__vectorcall ", "__attribute__((sysv_abi)) ", "__attribute__((ms_abi)) "};
        return kText[static_cast<int>(conv)];
    }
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

// An argument for a reference is the thing itself, and an array becomes a pointer to its first element. In parentheses it is a
// reference for decltype(auto), too.
std::string Speller::address_of(const TemplateArg& a) {
    if (a.kind == TemplateArg::FunctionAddress ? !a.function || !a.function->type : !a.variable || !a.variable->type.type)
        return fail(invalid("a template argument is the address of nothing"));
    const Type* const to = a.type.type;
    const bool decays = to && a.variable && a.variable->type.type->kind == TypeKind::Array &&
                        same_type(QualType(to->element.type), QualType(a.variable->type.type->element.type));
    const std::string sign = decays || (to && to->kind == TypeKind::LValueRef) ? "" : "&";
    if (a.kind == TemplateArg::VariableAddress && a.deduced_type && to && to->kind == TypeKind::LValueRef)
        return "(" + scope(a.variable->scope) + named(a.variable->name, "a variable") + ")";
    if (a.kind == TemplateArg::VariableAddress) return sign + scope(a.variable->scope) + named(a.variable->name, "a variable");
    const Function& f = *a.function;
    if (f.friend_of) return fail(unsupported("the address of a friend that only its class declares"));
    const std::string name = sign + scope(f.scope) + function_name(f, f.type->result);
    return f.is_template ? with_args(name, f.template_args) : name;
}

std::string Speller::args(const std::vector<TemplateArg>& args) {
    std::string s;
    for (const TemplateArg& a : args) {
        if (!s.empty() && !(a.kind == TemplateArg::Pack && a.pack.empty())) s += ", ";
        switch (a.kind) {
        case TemplateArg::TypeArg: s += type(a.type); break;
        case TemplateArg::Integral: s += plain_ ? number(a) : "static_cast<" + type(a.type) + ">(" + number_text(a.value) + ")"; break;
        case TemplateArg::FunctionAddress:
        case TemplateArg::VariableAddress: s += address_of(a); break;
        case TemplateArg::NullPointer: s += a.deduced_type ? "(" + type(a.type) + ")nullptr" : "nullptr"; break;
        case TemplateArg::Template: s += scope(a.scope) + named(a.name, "a template"); break;
        case TemplateArg::Pack: s += this->args(a.pack); break;
        case TemplateArg::ParamValue:
            if (in_pattern(static_cast<uint64_t>(a.value))) s += "T" + std::to_string(a.value);
            break;
        }
    }
    return s;
}

// With its type only where the parameter does not say it.
std::string Speller::number(const TemplateArg& a) {
    if (!a.type.type) return fail(invalid("a template argument has no type"));
    const TypeKind kind = a.type.type->kind;
    if (kind == TypeKind::Bool) return a.value ? "true" : "false";
    const bool is_unsigned = kind == TypeKind::ULong || kind == TypeKind::ULongLong;
    const std::string digits = is_unsigned ? std::to_string(static_cast<uint64_t>(a.value)) : a.value == INT64_MIN ? number_text(a.value) : std::to_string(a.value);
    return kind == TypeKind::Enum || (a.deduced_type && kind != TypeKind::Int) ? "(" + type(a.type) + ")" + digits : digits;
}

// A space where < or > would become one word with the end of an operator's name: operator<, operator>.
std::string Speller::with_args(const std::string& name, const std::vector<TemplateArg>& args) {
    const std::string inside = this->args(args);
    const auto ends = [](const std::string& s, const std::string& with) {
        return s.size() >= with.size() && s.compare(s.size() - with.size(), with.size(), with) == 0;
    };
    return name + (ends(name, "operator<") ? " <" : "<") + inside + (ends(inside, "operator>") ? " >" : ">");
}

// An alias for what `written` writes when nothing is hidden.
template <class Written> std::string Speller::introduced(const Written& written) {
    introducing_ = true;
    const std::string plain = written();
    introducing_ = false;
    return alias(plain);
}

std::string Speller::record(const Record& r) {
    if (is_hidden(r.access) || has_hidden_address(r.template_args)) return introduced([&] { return record(r); });
    const std::string s = scope(r.scope) + named(r.name, "a class");
    return r.is_template ? with_args(s, r.template_args) : s;
}

std::string Speller::enumeration(const Enum& e) {
    if (is_hidden(e.access)) return introduced([&] { return enumeration(e); });
    return scope(e.scope) + named(e.name, "an enumeration");
}

std::string Speller::scope(const Scope* scope) {
    if (!scope) return plain_ ? "" : "::";
    // A class or an enumeration says itself what is around it: asked here as well, each class in a class would double the work.
    const bool is_namespace = scope->kind == ScopeKind::Namespace || scope->kind == ScopeKind::InlineNamespace;
    const std::string s = is_namespace ? this->scope(scope->parent) : "";
    switch (scope->kind) {
    case ScopeKind::Namespace:
    case ScopeKind::InlineNamespace:
        if (scope->name.empty())
            return place_.beside_declarations ? s : fail(unsupported("no other file can name what is in an unnamed namespace"));
        if (plain_ && scope->kind == ScopeKind::InlineNamespace) return s; // absl::Time, not absl::lts_20250512::Time
        return s + scope->name + "::";
    case ScopeKind::Record: return scope->record ? record(*scope->record) + "::" : fail(invalid("the scope of a class has no class"));
    case ScopeKind::Enum:
        if (!scope->enumeration) return fail(invalid("the scope of an enumeration has no enumeration"));
        return enumeration(*scope->enumeration) + "::";
    case ScopeKind::Function:
        return place_.beside_declarations ? "" : fail(unsupported("what is declared in a function has no name outside"));
    }
    return fail(invalid("a scope that does not exist"));
}

std::string Speller::scope_beside(const Scope* scope) {
    if (!scope || (scope->kind != ScopeKind::Namespace && scope->kind != ScopeKind::InlineNamespace)) return this->scope(scope);
    return scope_beside(scope->parent) + (scope->name.empty() ? "" : scope->name + "::");
}

std::string Speller::qualifiers(const FunctionType& f, bool with_noexcept) {
    std::string s;
    if (f.this_quals & QualConst) s += " const";
    if (f.this_quals & QualVolatile) s += " volatile";
    if (f.this_quals & QualUnaligned) s += " __unaligned";
    if (f.this_quals & QualRestrict) s += " __restrict";
    if (f.ref_qual == RefQual::LValue) s += " &";
    if (f.ref_qual == RefQual::RValue) s += " &&";
    if (f.is_noexcept && with_noexcept) s += " noexcept";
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
        return place_.aliases + "Id<" + result_and_convention(*t.function) + params(*t.function) + qualifiers(*t.function, place_.noexcept_in_types) + ">";
    case TypeKind::Complex: return "_Complex " + type(t.element);
    case TypeKind::Atomic: return "_Atomic(" + type(t.element) + ")";
    case TypeKind::Vector:
        if (plain_) return "__attribute__((vector_size(" + std::to_string(t.count) + " * sizeof(" + type(t.element) + ")))) " + type(t.element);
        return place_.aliases + "Vec<" + type(t.element) + ", " + std::to_string(t.count) + ">";
    case TypeKind::Record:
        if (!t.record) break;
        return record(*t.record);
    case TypeKind::Enum:
        if (!t.enumeration) break;
        return enumeration(*t.enumeration);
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
    if (plain_) return declared(type, "");
    if (!type.type) return fail(invalid("a type is missing"));
    // After the type, so that it applies to a pointer itself and not to what it points to.
    return unqualified(*type.type) + qualifiers_of(type.quals);
}

// From the outside in, as a declaration is written: `int (*)(char)` is a pointer, around it a function, around that its result.
std::string Speller::declared(QualType t, std::string inner) {
    if (!t.type) return fail(invalid("a type is missing"));
    const char* sign = nullptr;
    switch (t.type->kind) {
    case TypeKind::Pointer: sign = "*"; break;
    case TypeKind::LValueRef: sign = "&"; break;
    case TypeKind::RValueRef: sign = "&&"; break;
    case TypeKind::MemberPointer: sign = "::*"; break;
    case TypeKind::Array:
        return declared(QualType(t.type->element.type, t.type->element.quals | t.quals), inner + "[" + (t.type->unsized ? "" : std::to_string(t.type->count)) + "]");
    case TypeKind::FunctionProto: {
        if (!t.type->function) break;
        const FunctionType& f = *t.type->function;
        return declared(f.result, (inner.empty() ? convention(f.conv) : inner) + params(f) + qualifiers(f));
    }
    default: break;
    }
    const std::string quals = qualifiers_of(t.quals);
    const bool apart = !inner.empty() && (!sign || !quals.empty() || inner[0] == '(') && (!quals.empty() || (inner[0] != '*' && inner[0] != '&'));
    const std::string behind = quals + (apart ? " " : "") + inner;
    if (!sign) return unqualified(*t.type) + behind;
    if (t.type->kind == TypeKind::MemberPointer && !t.type->member_of) return fail(invalid("a type that says nothing"));
    inner = (t.type->kind == TypeKind::MemberPointer ? record(*t.type->member_of) : "") + sign + behind;
    const Type* const to = t.type->element.type;
    if (to && to->kind == TypeKind::FunctionProto && to->function) inner = "(" + convention(to->function->conv) + inner + ")";
    if (to && to->kind == TypeKind::Array) inner = "(" + inner + ")";
    return declared(t.type->element, inner);
}

Result<std::string> type_name(QualType type) {
    Speller speller;
    return speller.finish(speller.type(type));
}

namespace {
// With the macros and the namespace of this place.
std::string put(const SpellingPlace& place, std::string macros, std::string aliases) {
    for (std::string* s : {&macros, &aliases})
        for (size_t at = 0; (at = s->find("LR_", at)) != std::string::npos; at += place.macros.size()) s->replace(at, 3, place.macros);
    if (place.aliases.empty()) return macros + aliases;
    return macros + "namespace " + place.aliases.substr(0, place.aliases.size() - 2) + " {\n" + aliases + "}\n"; // without ::
}
} // namespace

std::string spelling_helpers(const SpellingPlace& place) {
    return put(place, R"(#ifdef _MSC_VER
#define LR_CDECL __cdecl
#define LR_STDCALL __stdcall
#define LR_FASTCALL __fastcall
#define LR_THISCALL __thiscall
#define LR_VECTORCALL __vectorcall
#else
#define LR_CDECL __attribute__((cdecl))
#define LR_STDCALL __attribute__((stdcall))
#define LR_FASTCALL __attribute__((fastcall))
#define LR_THISCALL __attribute__((thiscall))
#define LR_VECTORCALL __attribute__((vectorcall))
#endif
#define LR_SYSV64 __attribute__((sysv_abi))
#define LR_WIN64 __attribute__((ms_abi))
)", R"(template <class T> using Id = T;
template <class T, class C> using MemberPtr = T C::*;
)");
}

std::string hidden_helpers(const SpellingPlace& place) {
    return put(place, "", R"(#if defined __GNUC__ && !defined __clang__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-template-friend" // that is what it is
#endif
template <class T> struct Is { typedef T type; };
template <unsigned long long Number> struct Tag { friend auto shown(Tag<Number>); }; // cl wants it to be a template
template <unsigned long long Number, class T> struct Show { friend auto shown(Tag<Number>) { return Is<T>(); } };
template <unsigned long long Number> using Hidden = typename decltype(shown(Tag<Number>()))::type;
#if defined __GNUC__ && !defined __clang__
#pragma GCC diagnostic pop
#endif
)");
}

std::string introduce(const SpellingPlace& place, const std::string& number, const std::string& type) {
    const std::string once = place.macros + "HIDDEN_" + number;
    return "#ifndef " + once + "\n#define " + once + "\ntemplate struct " + place.aliases + "Show<" + number + ", " + type + ">;\n#endif\n";
}

std::string hash_of(const std::string& text) {
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : text) hash = (hash ^ c) * 1099511628211ull;
    std::string digits;
    for (int shift = 60; shift >= 0; shift -= 4) digits += "0123456789abcdef"[hash >> shift & 15];
    return digits;
}

std::string vector_helpers(const SpellingPlace& place) {
    return put(place, "#if defined(_MSC_VER) && !defined(__clang__)\n#include <immintrin.h>\n#endif\n", R"(#if defined(_MSC_VER) && !defined(__clang__) // only the types of the intrinsics exist
template <class T, int Size> struct LrVec { typedef typename LrVec<long long, Size>::type type; };
template <> struct LrVec<long long, 8> { typedef __m64 type; };
template <> struct LrVec<long long, 16> { typedef __m128i type; };
template <> struct LrVec<long long, 32> { typedef __m256i type; };
template <> struct LrVec<long long, 64> { typedef __m512i type; };
template <> struct LrVec<float, 16> { typedef __m128 type; };
template <> struct LrVec<float, 32> { typedef __m256 type; };
template <> struct LrVec<float, 64> { typedef __m512 type; };
template <> struct LrVec<double, 16> { typedef __m128d type; };
template <> struct LrVec<double, 32> { typedef __m256d type; };
template <> struct LrVec<double, 64> { typedef __m512d type; };
template <class T, int N> using Vec = typename LrVec<T, N * sizeof(T)>::type;
#elif defined(_MSC_VER) // like __m128, which has the alignment attribute as well; on arm64 it is never above 16
#ifdef _M_ARM64
#define LR_VEC_ALIGN(size) ((size) > 16 ? 16 : (size))
#else
#define LR_VEC_ALIGN(size) (size)
#endif
template <class T, int N> struct LrVec {
    typedef T type __attribute__((vector_size(N * sizeof(T)), aligned(LR_VEC_ALIGN(N * sizeof(T)))));
};
template <class T, int N> using Vec = typename LrVec<T, N>::type;
#else
template <class T, int N> struct LrVec { typedef T type __attribute__((vector_size(N * sizeof(T)))); };
template <class T, int N> using Vec = typename LrVec<T, N>::type;
#endif
)");
}

} // namespace linkrule
