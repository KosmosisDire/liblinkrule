<<<<<<< HEAD
#include "linkrule/abi.hpp"
=======
// Size and alignment of every type, and the layout of classes.
#include "records.hpp"

#include <algorithm>
>>>>>>> origin/main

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
<<<<<<< HEAD
    while (type && type->element.type) type = type->element.type;
    if (type && (type->kind == TypeKind::Int128 || type->kind == TypeKind::UInt128)) return f.has_int128;
    return true;
}
} // namespace

Result<SizeAlign> layout_of(const Abi& abi, QualType type) {
    const AbiFacts& f = abi.facts;
=======
    for (; type && type->element.type; type = type->element.type)
        if (type->kind == TypeKind::Complex && !f.has_complex) return false;
    if (type && (type->kind == TypeKind::Int128 || type->kind == TypeKind::UInt128)) return f.has_int128;
    return true;
}

uint64_t round_up(uint64_t n, uint64_t align) { return (n + align - 1) / align * align; }

// How many extra 4-byte offsets a Microsoft member pointer holds follows from what the class inherits.
enum class Inheritance { Single, Multiple, Virtual, Unknown };

bool has_virtual_bases(const Record& r) {
    for (const Base& b : r.bases)
        if (b.is_virtual || has_virtual_bases(*b.record)) return true;
    return false;
}

bool has_virtual_functions(const Record& r) {
    for (const Function* m : r.methods)
        if (m->is_virtual) return true;
    for (const Base& b : r.bases)
        if (has_virtual_functions(*b.record)) return true;
    return false;
}

Inheritance inheritance_of(const Record& r) {
    if (!r.complete) return Inheritance::Unknown;
    if (has_virtual_bases(r)) return Inheritance::Virtual;
    for (const Record* c = &r; !c->bases.empty(); c = c->bases[0].record) {
        if (c->bases.size() > 1) return Inheritance::Multiple;
        // A new vtable pointer goes in front, so the only base is not at offset zero.
        if (has_virtual_functions(*c) && !has_virtual_functions(*c->bases[0].record)) return Inheritance::Multiple;
    }
    return Inheritance::Single;
}

SizeAlign member_pointer(const AbiFacts& f, const Type& type) {
    const bool function = type.element.type->kind == TypeKind::FunctionProto;
    // Itanium C++ ABI 2.3: an offset, or an address and an adjustment.
    if (f.cxx_abi == CxxAbi::Itanium) return SizeAlign{f.pointer_size * (function ? 2u : 1u), f.pointer_size};
    const Inheritance kind = inheritance_of(*type.member_of);
    if (!function) {
        const uint64_t offsets = kind == Inheritance::Virtual ? 2 : kind == Inheritance::Unknown ? 3 : 1;
        return SizeAlign{offsets * 4, 4};
    }
    const uint64_t offsets = static_cast<uint64_t>(kind);
    return SizeAlign{round_up(f.pointer_size + offsets * 4, f.pointer_size), f.pointer_size};
}

Result<SizeAlign> vector(const AbiFacts& f, SizeAlign element, uint64_t count) {
    const uint64_t size = element.size * count;
    if (!count || (size & (size - 1))) return unsupported("vectors whose size is not a power of two");
    if (!f.gnu_vectors && (size < 8 || size > 64)) return unsupported("the compiler has no vector of this size");
    const bool limited = f.max_vector_align && size > f.max_vector_align;
    return SizeAlign{size, limited ? f.max_vector_align : size};
}
} // namespace

Result<SizeAlign> Records::size_of(QualType type) {
    const AbiFacts& f = facts_;
>>>>>>> origin/main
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
<<<<<<< HEAD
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
=======
    case TypeKind::Enum: return size_of(type.type->enumeration->underlying);
    case TypeKind::Array: {
        Result<SizeAlign> element = size_of(type.type->element);
        if (!element) return element;
        if (type.type->count && element->size > UINT64_MAX / 8 / type.type->count) return invalid("the array is too large");
        return SizeAlign{element->size * type.type->count, element->align};
    }
    case TypeKind::Record: {
        const Result<RecordLayout>& r = layout(*type.type->record);
        if (!r) return r.error();
        return SizeAlign{r->size, r->align};
    }
    case TypeKind::Complex: {
        Result<SizeAlign> element = size_of(type.type->element);
        if (!element) return element;
        return SizeAlign{element->size * 2, element->align};
    }
    case TypeKind::Vector: {
        Result<SizeAlign> element = size_of(type.type->element);
        if (!element) return element;
        return vector(f, *element, type.type->count);
    }
    case TypeKind::MemberPointer: return member_pointer(f, *type.type);
>>>>>>> origin/main
    case TypeKind::Void:
    case TypeKind::FunctionProto:
    case TypeKind::TemplateParam: break;
    }
    return invalid("this type has no size");
}

<<<<<<< HEAD
Result<RecordLayout> record_layout(const Abi&, const Record&) {
    return unsupported("record layout is not implemented yet");
}

=======
const Result<RecordLayout>& Records::layout(const Record& r) {
    std::unique_ptr<Result<RecordLayout>>& slot = layouts_[&r];
    if (!slot) {
        // Replaced below; a class that contains itself finds this error.
        slot.reset(new Result<RecordLayout>(invalid("class '" + r.name + "' contains itself")));
        const Result<RecordLayout> done = work_out_layout(r);
        *slot = done;
    }
    return *slot;
}

Result<RecordLayout> Records::work_out_layout(const Record& r) {
    const Result<RecordTraits>& t = traits(r);
    if (!t) return t.error();
    if (!r.bases.empty() || t->dynamic) return unsupported("layout of classes with bases or virtual functions");
    if (r.packed || r.pack || r.align) return unsupported("layout of packed or over-aligned classes");

    RecordLayout l;
    uint64_t end = 0;
    for (const Field& f : r.fields) {
        if (f.is_bitfield) return unsupported("layout of bit-fields");
        if (f.align || f.no_unique_address) return unsupported("layout of fields with attributes");
        const Result<SizeAlign> field = size_of(f.type);
        if (!field) return field.error();
        const uint64_t offset = r.tag == Tag::Union ? 0 : round_up(end, field->align);
        l.field_bit_offsets.push_back(offset * 8);
        end = std::max(end, offset + field->size);
        l.align = std::max(l.align, field->align);
    }
    l.is_empty = t->empty;
    l.size = round_up(std::max<uint64_t>(end, 1), l.align); // two objects never share an address
    // Itanium C++ ABI 2.2: the tail padding of plain data is never reused.
    l.nv_size = l.data_size = t->abi_pod ? l.size : end;
    l.nv_align = l.align;
    return l;
}

Result<SizeAlign> layout_of(const Abi& abi, QualType type) { return Records(abi).size_of(type); }
Result<RecordLayout> record_layout(const Abi& abi, const Record& record) { return Records(abi).layout(record); }

>>>>>>> origin/main
} // namespace linkrule
