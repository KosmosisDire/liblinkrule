#include "linkrule/abi.hpp"

namespace linkrule {

Result<Abi> make_abi(const Target& target) {
    Result<AbiFacts> facts = facts_for(target);
    if (!facts) return facts.error();
    Abi abi;
    abi.target = target;
    abi.facts = *facts;
    return abi;
}

namespace {
// Whether the target's compiler has this type at all: a pointer to a type that does not exist does not exist either.
bool exists(const AbiFacts& f, const Type* type) {
    while (type && type->element.type) type = type->element.type;
    if (type && (type->kind == TypeKind::Int128 || type->kind == TypeKind::UInt128)) return f.has_int128;
    return true;
}
} // namespace

Result<SizeAlign> layout_of(const Abi& abi, QualType type) {
    const AbiFacts& f = abi.facts;
    const auto same = [](uint64_t n) { return SizeAlign{n, n}; };
    if (!type.type) return invalid("no type given");
    if (!exists(f, type.type)) return unsupported("the compiler has no such type for this target");
    switch (type.type->kind) {
    case TypeKind::Bool:
    case TypeKind::Char:
    case TypeKind::SChar:
    case TypeKind::UChar:
    case TypeKind::Char8: return same(1);
    case TypeKind::Char16:
    case TypeKind::Short:
    case TypeKind::UShort:
    case TypeKind::Float16: return same(2);
    case TypeKind::Char32:
    case TypeKind::Int:
    case TypeKind::UInt:
    case TypeKind::Float: return same(4);
    case TypeKind::WChar: return same(f.wchar_size);
    case TypeKind::Long:
    case TypeKind::ULong: return same(f.long_size);
    case TypeKind::LongLong:
    case TypeKind::ULongLong:
    case TypeKind::Double: return SizeAlign{8, f.align_8byte_scalar};
    case TypeKind::LongDouble: return f.long_double;
    case TypeKind::Int128:
    case TypeKind::UInt128:
    case TypeKind::Float128: return same(16);
    case TypeKind::NullPtr:
    case TypeKind::Pointer:
    case TypeKind::LValueRef: // as a member: a reference is stored as a pointer
    case TypeKind::RValueRef: return same(f.pointer_size);
    case TypeKind::Enum: return layout_of(abi, type.type->enumeration->underlying);
    case TypeKind::Array: {
        Result<SizeAlign> element = layout_of(abi, type.type->element);
        if (!element) return element;
        return SizeAlign{element->size * type.type->count, element->align};
    }
    case TypeKind::Record: {
        Result<RecordLayout> r = record_layout(abi, *type.type->record);
        if (!r) return r.error();
        return SizeAlign{r->size, r->align};
    }
    case TypeKind::Complex:
    case TypeKind::Vector:
    case TypeKind::MemberPointer: return unsupported("layout of this kind of type is not implemented yet");
    case TypeKind::Void:
    case TypeKind::FunctionProto:
    case TypeKind::TemplateParam: break;
    }
    return invalid("this type has no size");
}

Result<RecordLayout> record_layout(const Abi&, const Record&) {
    return unsupported("record layout is not implemented yet");
}

} // namespace linkrule
