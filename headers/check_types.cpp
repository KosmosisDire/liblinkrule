#include "headers/check_types.hpp"

#include <clang/Sema/Sema.h>

namespace linkrule {

namespace {

// As Clang spells them in C++.
const char* spelling(TypeKind kind) {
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
    case TypeKind::NullPtr: return "std::nullptr_t";
    default: return nullptr;
    }
}

const char* name_of(CallConv c) {
    switch (c) {
    case CallConv::Cdecl: return "cdecl";
    case CallConv::Stdcall: return "stdcall";
    case CallConv::Fastcall: return "fastcall";
    case CallConv::Thiscall: return "thiscall";
    case CallConv::Vectorcall: return "vectorcall";
    case CallConv::SysV64: return "sysv_abi";
    case CallConv::Win64: return "ms_abi";
    case CallConv::Default: break;
    }
    return "the usual one";
}

unsigned quals_of(clang::Qualifiers q) {
    unsigned all = q.hasConst() ? QualConst : 0;
    if (q.hasVolatile()) all |= QualVolatile;
    if (q.hasRestrict()) all |= QualRestrict;
    return all;
}

// `noexcept` in the type of a function: __declspec(nothrow) is not in it.
bool says_noexcept(clang::ExceptionSpecificationType spec) {
    return spec == clang::EST_BasicNoexcept || spec == clang::EST_NoexceptTrue || spec == clang::EST_DynamicNone;
}

std::string at(const char* where, const std::string& wrong) { return wrong.empty() ? wrong : where + (": " + wrong); }

} // namespace

bool has_no_name_for_gcc(const clang::TagDecl& d, const Target& target) {
    return target.compiler == Compiler::Gcc && !d.getIdentifier() && clang::isa_and_nonnull<clang::TypeAliasDecl>(d.getTypedefNameForAnonDecl());
}

Types::Types(const Parsed& parsed) : ast_(parsed.sema.Context), target_(parsed.target) {
    for (size_t i = 0; i < parsed.declarations.size(); ++i) {
        const Declaration& d = parsed.declarations[i];
        if (!d.model || (d.kind != Declaration::Class && d.kind != Declaration::Enumeration)) continue;
        const void* const ours = d.kind == Declaration::Class ? static_cast<const void*>(d.model->record) : d.model->enumeration;
        theirs_[ours] = parsed.from[i]->getCanonicalDecl();
        ours_[parsed.from[i]->getCanonicalDecl()] = ours;
    }
}

std::string Types::same_declaration(const void* ours, const std::string& name, const clang::TagDecl& d) {
    const clang::Decl* const canonical = d.getCanonicalDecl();
    const clang::Decl* const is = theirs_.emplace(ours, canonical).first->second;
    const void* const back = ours_.emplace(canonical, ours).first->second;
    const std::string clangs = has_no_name_for_gcc(d, target_) ? "" : d.getTypedefNameForAnonDecl() ? d.getTypedefNameForAnonDecl()->getNameAsString() : d.getNameAsString();
    return is == canonical && back == ours && name == clangs ? "" : "'" + name + "' instead of '" + ast_.getTypeDeclType(&d).getAsString() + "'";
}

std::string Types::differs(QualType ours, clang::QualType theirs) {
    if (!ours.type) return "no type at all instead of '" + theirs.getAsString() + "'";
    const clang::SplitQualType split = theirs.getSplitDesugaredType();
    const clang::Type* const t = split.Ty;
    const unsigned quals = quals_of(split.Quals);
    const auto no = [&](const std::string& what) { return what + " instead of '" + theirs.getAsString() + "'"; };
    // The qualifiers of an array are those of its elements, wherever they are written.
    if (ours.type->kind == TypeKind::Array) {
        const auto* a = clang::dyn_cast<clang::ArrayType>(t);
        if (!a) return no("an array");
        const auto* sized = clang::dyn_cast<clang::ConstantArrayType>(a);
        if (ours.type->unsized == (sized != nullptr) || (sized && sized->getSize() != ours.type->count)) return no("an array of " + std::to_string(ours.type->count));
        const QualType element(ours.type->element.type, ours.type->element.quals | ours.quals);
        return at("element", differs(element, a->getElementType().withFastQualifiers(quals)));
    }
    if (ours.quals != quals) return no("other qualifiers");
    if (const char* const name = spelling(ours.type->kind)) {
        const auto* b = clang::dyn_cast<clang::BuiltinType>(t);
        clang::PrintingPolicy cxx(ast_.getPrintingPolicy());
        cxx.Bool = true;
        cxx.MSWChar = false;
        return b && b->getName(cxx) == name ? "" : no(name);
    }
    switch (ours.type->kind) {
    case TypeKind::Pointer: {
        const auto* p = clang::dyn_cast<clang::PointerType>(t);
        return p ? at("pointer to", differs(ours.type->element, p->getPointeeType())) : no("a pointer");
    }
    case TypeKind::LValueRef: {
        const auto* p = clang::dyn_cast<clang::LValueReferenceType>(t);
        return p ? at("reference to", differs(ours.type->element, p->getPointeeType())) : no("a reference");
    }
    case TypeKind::RValueRef: {
        const auto* p = clang::dyn_cast<clang::RValueReferenceType>(t);
        return p ? at("rvalue reference to", differs(ours.type->element, p->getPointeeType())) : no("an rvalue reference");
    }
    case TypeKind::Complex: {
        const auto* c = clang::dyn_cast<clang::ComplexType>(t);
        return c ? at("complex", differs(ours.type->element, c->getElementType())) : no("a complex number");
    }
    case TypeKind::Atomic: {
        const auto* a = clang::dyn_cast<clang::AtomicType>(t);
        return a ? at("_Atomic", differs(ours.type->element, a->getValueType())) : no("an _Atomic type");
    }
    case TypeKind::Vector: {
        const auto* v = clang::dyn_cast<clang::VectorType>(t);
        return v && v->getNumElements() == ours.type->count ? at("vector of", differs(ours.type->element, v->getElementType())) : no("a vector");
    }
    case TypeKind::FunctionProto: {
        const auto* f = clang::dyn_cast<clang::FunctionProtoType>(t);
        return f ? function(*ours.type->function, *f, false) : no("a function");
    }
    case TypeKind::MemberPointer: {
        const auto* m = clang::dyn_cast<clang::MemberPointerType>(t);
        if (!m) return no("a pointer to a member");
        const std::string of = same_declaration(ours.type->member_of, ours.type->member_of->name, *m->getMostRecentCXXRecordDecl());
        if (!of.empty()) return "member of " + of;
        const auto* f = m->getPointeeType()->getAs<clang::FunctionProtoType>();
        if (!f) return at("member", differs(ours.type->element, m->getPointeeType()));
        return ours.type->element.type->function ? at("member", function(*ours.type->element.type->function, *f, true)) : no("a pointer to a data member");
    }
    case TypeKind::Record: {
        const auto* r = clang::dyn_cast<clang::RecordType>(t);
        return r ? same_declaration(ours.type->record, ours.type->record->name, *r->getDecl()) : no("a class");
    }
    case TypeKind::Enum: {
        const auto* e = clang::dyn_cast<clang::EnumType>(t);
        return e ? same_declaration(ours.type->enumeration, ours.type->enumeration->name, *e->getDecl()) : no("an enumeration");
    }
    default: return no("something that only a template has");
    }
}

std::string Types::function(const FunctionType& ours, const clang::FunctionProtoType& theirs, bool member) {
    const std::string result = differs(ours.result, theirs.getReturnType());
    if (!result.empty()) return "result: " + result;
    if (ours.params.size() != theirs.getNumParams()) return std::to_string(ours.params.size()) + " parameters instead of " + std::to_string(theirs.getNumParams());
    for (unsigned i = 0; i < theirs.getNumParams(); ++i) {
        clang::QualType p = theirs.getParamType(i);
        // One written as an array is a constant pointer in the model.
        const auto* decayed = p->getAs<clang::DecayedType>();
        if (decayed && decayed->getOriginalType()->isArrayType()) p.addConst();
        const std::string wrong = differs(ours.params[i], p);
        if (!wrong.empty()) return "parameter " + std::to_string(i) + ": " + wrong;
    }
    if (ours.variadic != theirs.isVariadic()) return ours.variadic ? "`...` too much" : "without `...`";
    if (ours.is_noexcept != says_noexcept(theirs.getExceptionSpecType())) return ours.is_noexcept ? "`noexcept` too much" : "without `noexcept`";
    const clang::CallingConv usual = ast_.getDefaultCallingConvention(theirs.isVariadic(), member);
    const std::string conv = clang::FunctionType::getNameForCallConv(theirs.getCallConv()).str();
    if (ours.conv == CallConv::Default ? theirs.getCallConv() != usual : conv != name_of(ours.conv))
        return "called as " + std::string(name_of(ours.conv)) + " instead of " + conv;
    if (ours.this_quals != quals_of(theirs.getMethodQuals())) return "other qualifiers behind the parameters";
    const RefQual ref = theirs.getRefQualifier() == clang::RQ_LValue ? RefQual::LValue : theirs.getRefQualifier() == clang::RQ_RValue ? RefQual::RValue : RefQual::None;
    return ours.ref_qual == ref ? "" : "another & behind the parameters";
}

} // namespace linkrule
