#include "verify/check.hpp"

using namespace linkrule;

namespace verify {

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

const char* conv_text(CallConv conv) {
    switch (conv) {
    case CallConv::Default: return "";
    case CallConv::Cdecl: return "LR_CDECL ";
    case CallConv::Stdcall: return "LR_STDCALL ";
    case CallConv::Fastcall: return "LR_FASTCALL ";
    case CallConv::Thiscall: return "LR_THISCALL ";
    case CallConv::Vectorcall: return "LR_VECTORCALL ";
    case CallConv::SysV64: return "LR_SYSV64 ";
    case CallConv::Win64: return "LR_WIN64 ";
    }
    return "";
}

std::string scope_text(const Scope* scope);

std::string args_text(const std::vector<TemplateArg>& args) {
    std::string s;
    for (const TemplateArg& a : args) {
        if (!s.empty() && !(a.kind == TemplateArg::Pack && a.pack.empty())) s += ", ";
        switch (a.kind) {
        case TemplateArg::TypeArg: s += spell(a.type); break;
        case TemplateArg::Integral: s += "(" + spell(a.type) + ")" + std::to_string(a.value) + "LL"; break;
        case TemplateArg::FunctionAddress: s += "&" + scope_text(a.function->scope) + a.function->name; break;
        case TemplateArg::VariableAddress: s += "&" + scope_text(a.variable->scope) + a.variable->name; break;
        case TemplateArg::NullPointer: s += "nullptr"; break;
        case TemplateArg::Template: s += scope_text(a.scope) + a.name; break;
        case TemplateArg::Pack: s += args_text(a.pack); break;
        }
    }
    return s;
}

std::string record_text(const Record& r) {
    std::string s = scope_text(r.scope) + r.name;
    if (r.is_template) s += "<" + args_text(r.template_args) + ">";
    return s;
}

std::string scope_text(const Scope* scope) {
    if (!scope) return "::";
    std::string s = scope_text(scope->parent);
    switch (scope->kind) {
    case ScopeKind::Namespace:
    case ScopeKind::InlineNamespace: return scope->name.empty() ? s : s + scope->name + "::";
    case ScopeKind::Record: return record_text(*scope->record) + "::";
    case ScopeKind::Enum: return s + scope->enumeration->name + "::";
    case ScopeKind::Function: return ""; // a local name is only spelled inside its function
    }
    return s;
}

std::string function_text(const FunctionType& f) {
    std::string s = spell(f.result) + " " + conv_text(f.conv) + "(";
    for (size_t i = 0; i < f.params.size(); ++i) s += (i ? ", " : "") + spell(f.params[i]);
    if (f.variadic) s += f.params.empty() ? "..." : ", ...";
    s += ")";
    if (f.this_quals & QualConst) s += " const";
    if (f.this_quals & QualVolatile) s += " volatile";
    if (f.ref_qual == RefQual::LValue) s += " &";
    if (f.ref_qual == RefQual::RValue) s += " &&";
    if (f.is_noexcept) s += " noexcept";
    return s;
}

std::string unqualified(const Type& t) {
    if (const char* text = scalar_text(t.kind)) return text;
    switch (t.kind) {
    case TypeKind::Pointer: return spell(t.element) + "*";
    case TypeKind::LValueRef: return spell(t.element) + "&";
    case TypeKind::RValueRef: return spell(t.element) + "&&";
    case TypeKind::MemberPointer: return spell(t.element) + " " + record_text(*t.member_of) + "::*";
    case TypeKind::Array: return "Id<" + spell(t.element) + "[" + (t.unsized ? "" : std::to_string(t.count)) + "]>";
    case TypeKind::FunctionProto: return "Id<" + function_text(*t.function) + ">";
    case TypeKind::Complex: return "_Complex " + spell(t.element);
    case TypeKind::Vector: return "Vec<" + spell(t.element) + ", " + std::to_string(t.count) + ">";
    case TypeKind::Record: return record_text(*t.record);
    case TypeKind::Enum: return scope_text(t.enumeration->scope) + t.enumeration->name;
    case TypeKind::TemplateParam: return "T" + std::to_string(t.count);
    default: return "/* unknown type */";
    }
}
} // namespace

std::string spell(QualType type) {
    std::string s = unqualified(*type.type);
    // After the type, so that it applies to a pointer itself and not to what it points to.
    if (type.quals & QualConst) s += " const";
    if (type.quals & QualVolatile) s += " volatile";
    if (type.quals & QualRestrict) s += " __restrict";
    return s;
}

std::string prelude() {
    return R"(// Generated by linkrule-gen. Do not edit.
#include <stddef.h>
#include <stdio.h>
#ifdef _MSC_VER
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
template <class T> using Id = T;
template <class T> struct Member { char before; T value; };
template <class T> struct Show; // an incomplete type: naming Show<X> in an error prints X

static int lr_failures = 0;
static void lr_equal(const char* what, unsigned long long library, unsigned long long compiler) {
    if (library == compiler) return;
    ++lr_failures;
    printf("MISMATCH %s: the library says %llu, the compiler says %llu\n", what, library, compiler);
}
)";
}

} // namespace verify
