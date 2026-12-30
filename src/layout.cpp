// Size and alignment of every type, and the layout of classes.
#include <algorithm>

#include "evidence.hpp"
#include "records.hpp"

namespace linkrule {

void collect_virtual_bases(const Record& r, std::vector<const Record*>& out) {
    for (const Base& b : r.bases) {
        collect_virtual_bases(*b.record, out);
        if (b.is_virtual && std::find(out.begin(), out.end(), b.record) == out.end()) out.push_back(b.record);
    }
}

Result<Abi> make_abi(const Target& target) {
    Result<AbiFacts> facts = facts_for(target);
    if (!facts) return facts.error();
    Abi abi;
    abi.target = target;
    abi.facts = *facts;
    for (int q = 0; q < kQuestions; ++q) abi.seen[q] = how_seen(target, static_cast<Question>(q));
    return abi;
}

namespace {
// Whether the target's compiler has this type at all: a pointer to a type that does not exist does not exist either.
bool exists(const AbiFacts& f, const Type* type) {
    for (; type && type->element.type; type = type->element.type)
        if (type->kind == TypeKind::Complex && !f.has_complex) return false;
    if (!type) return true;
    if (type->kind == TypeKind::Int128 || type->kind == TypeKind::UInt128) return f.has_int128;
    if (type->kind == TypeKind::Float16) return f.has_float16;
    return type->kind != TypeKind::Float128 || f.has_float128;
}

} // namespace

bool has_virtual_bases(const Record& r) {
    std::vector<const Record*> all;
    collect_virtual_bases(r, all);
    return !all.empty();
}

bool has_virtual_functions(const Record& r) {
    for (const Function* m : r.methods)
        if (m->is_virtual) return true;
    for (const Base& b : r.bases)
        if (has_virtual_functions(*b.record)) return true;
    return false;
}

bool collect_bases(const Record& r, std::set<const Record*>& out) {
    bool fresh = out.insert(&r).second;
    for (const Base& b : r.bases) fresh &= collect_bases(*b.record, out);
    return fresh;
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

namespace {
// Microsoft's compiler does not count the bases: what matters is that none is away from offset zero, so an empty class in
// front of another base changes nothing. A base that was moved inside its class (since 19.51) counts where it was before.
bool bases_at_zero(Records& all, const Record& r) {
    const Result<ClassLayout>& l = all.layout(r);
    if (!l->unmoved_base_offsets.empty()) return false;
    for (size_t i = 0; i < r.bases.size(); ++i)
        if (l->base_offsets[i] || !bases_at_zero(all, *r.bases[i].record)) return false;
    return true;
}

} // namespace

Result<Inheritance> member_pointer_form(Records& all, const Record& of) {
    const Inheritance kind = inheritance_of(of);
    if (kind != Inheritance::Multiple || !all.facts().member_pointers_ask_offsets) return kind;
    // Fails for a class that holds such a pointer to itself, too: its offsets are not known yet.
    if (!all.layout(of)) return unsupported("a member pointer into a class whose layout is not known");
    return bases_at_zero(all, of) ? Inheritance::Single : kind;
}

namespace {
Result<SizeAlign> member_pointer(Records& all, const Type& type) {
    const AbiFacts& f = all.facts();
    const bool function = type.element.type->kind == TypeKind::FunctionProto;
    // Itanium C++ ABI 2.3: an offset, or an address and an adjustment.
    if (f.cxx_abi == CxxAbi::Itanium) return SizeAlign{f.pointer_size * (function ? 2u : 1u), f.pointer_size};
    const Result<Inheritance> form = member_pointer_form(all, *type.member_of);
    if (!form) return form.error();
    const Inheritance kind = *form;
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
    case TypeKind::Enum: return size_of(type.type->enumeration->underlying);
    case TypeKind::Array: {
        Result<SizeAlign> element = size_of(type.type->element);
        if (!element) return element;
        if (type.type->count && element->size > UINT64_MAX / 8 / type.type->count) return invalid("the array is too large");
        return SizeAlign{element->size * type.type->count, element->align};
    }
    case TypeKind::Record: {
        const Result<ClassLayout>& r = layout(*type.type->record);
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
    case TypeKind::MemberPointer: return member_pointer(*this, *type.type);
    case TypeKind::Void:
    case TypeKind::FunctionProto:
    case TypeKind::TemplateParam:
    case TypeKind::PackExpansion:
    case TypeKind::Auto:
    case TypeKind::DecltypeAuto: break;
    }
    return invalid("this type has no size");
}

const Result<ClassLayout>& Records::layout(const Record& r) {
    std::unique_ptr<Result<ClassLayout>>& slot = layouts_[&r];
    if (!slot) {
        // Replaced below; a class that contains itself finds this error.
        slot.reset(new Result<ClassLayout>(invalid("class '" + r.name + "' contains itself")));
        const Result<ClassLayout> done = work_out_layout(r);
        *slot = done;
    }
    return *slot;
}

Result<ClassLayout> Records::work_out_layout(const Record& r) {
    const bool microsoft = facts_.cxx_abi == CxxAbi::Microsoft;
    if (!r.complete) return invalid("class '" + r.name + "' is incomplete");
    if (r.align & (r.align - 1) || r.pack & (r.pack - 1)) return invalid("an alignment is not a power of two");
    if (r.tag == Tag::Union && !r.bases.empty()) return invalid("a union has no bases");
    const Result<RecordTraits>& t = traits(r);
    if (!t) return t.error();
    for (const Base& b : r.bases) {
        const Result<ClassLayout>& base = layout(*b.record);
        if (!base) return base.error();
    }
    for (const Field& f : r.fields) {
        const Result<SizeAlign> field = size_of(f.type);
        if (!field) return field.error();
        if (f.align & (f.align - 1)) return invalid("an alignment is not a power of two");
        if (!f.is_bitfield) continue;
        if (f.align) return unsupported("bit-fields with an alignment of their own"); // alignas may not be used there
        if (microsoft && f.bit_width > field->size * 8) return invalid("a bit-field is wider than its type");
        if (!f.bit_width && !f.name.empty()) return invalid("a bit-field without width cannot have a name");
    }
    if (microsoft) return microsoft_layout(*this, r);
    return itanium_layout(*this, r);
}

Result<SizeAlign> layout_of(const Abi& abi, QualType type) {
    const Type* t = type.type;
    while (t && t->kind == TypeKind::Array) t = t->element.type;
    const Question question = !t || t->kind == TypeKind::Pointer || t->kind <= TypeKind::LastScalar ? Question::Scalars : Question::Layout;
    if (!may_answer(abi, question)) return unverified(abi.target, question);
    return Records(abi).size_of(type);
}

Result<RecordLayout> record_layout(const Abi& abi, const Record& record) {
    if (!may_answer(abi, Question::Layout)) return unverified(abi.target, Question::Layout);
    Records all(abi);
    const Result<ClassLayout>& layout = all.layout(record);
    if (!layout) return layout.error();
    return RecordLayout(*layout);
}

} // namespace linkrule
