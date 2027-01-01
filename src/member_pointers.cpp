// Pointers to members: the form a class has, the fields, and what is in them for a member, after a conversion and on use.
// Itanium C++ ABI 2.3. Microsoft wrote nothing down: every rule is observed behaviour, checked by verify/member_pointers.cpp.
#include "member_pointers.hpp"

#include <algorithm>

#include "evidence.hpp"
#include "names.hpp"

namespace linkrule {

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

// Whether the class has virtual functions and none of its bases has.
bool is_first_with_virtual_functions(const Record& r) {
    return has_virtual_functions(r) &&
           std::none_of(r.bases.begin(), r.bases.end(), [](const Base& b) { return has_virtual_functions(*b.record); });
}

bool is_microsoft(const AbiFacts& facts) { return facts.cxx_abi == CxxAbi::Microsoft; }

int find(const std::vector<MemberPointerField>& fields, MemberPointerField::Kind kind) {
    for (size_t i = 0; i < fields.size(); ++i)
        if (fields[i].kind == kind) return static_cast<int>(i);
    return -1;
}
void put(const std::vector<MemberPointerField>& fields, std::vector<int64_t>& numbers, MemberPointerField::Kind kind, int64_t n) {
    const int i = find(fields, kind);
    if (i >= 0) numbers[static_cast<size_t>(i)] = n;
}

// With virtual bases Microsoft's Offset counts from where the first entry of the vbtable leads, which need not be the class.
// The largest form does not go through that entry.
int64_t start_of(TableContext& context, const Record& r) {
    return is_microsoft(context.facts()) && inheritance_of(r) == Inheritance::Virtual ? vbtable_start(context, r) : 0;
}

// A class to point into: what is wrong with it is in the context's error.
bool known(TableContext& context, const Record& r) {
    if (!r.complete) context.fail(invalid("a member of class '" + r.name + "', which is not complete"));
    else context.layout(r);
    return !context.failed;
}

// The way from a class to the one of this type in it.
Shift shift_to(TableContext& context, const Record& derived, const Record& base) {
    const PlacedSubobjects all(context, derived, 0, derived), unmoved(context, derived, 0, derived, true);
    size_t found = 0, times = 0;
    for (size_t n = 0; n < all.nodes.size(); ++n)
        if (all.nodes[n].record == &base) found = n, ++times;
    if (times > 1) context.fail(invalid("class '" + derived.name + "' has the base '" + base.name + "' more than once"));
    if (all.offsets[found] != unmoved.offsets[found])
        context.fail(unsupported("a pointer to a member of an empty base that the compiler moved inside its class"));
    return all.shift(0, found);
}

bool has_base(const Record& r, const Record& base) {
    std::set<const Record*> all;
    collect_bases(r, all);
    return all.count(&base) != 0;
}

// How many steps it is from a class to a base that it has once.
int levels(const Record& r, const Record& base) {
    if (&r == &base) return 0;
    for (const Base& b : r.bases)
        if (b.record == &base || has_base(*b.record, base)) return 1 + levels(*b.record, base);
    return 0;
}

MemberPointerConversion conversion(TableContext& context, const Record& from, const Record& to, bool function) {
    MemberPointerConversion out;
    if (!known(context, from) || !known(context, to)) return out;
    const bool up = has_base(to, from); // from a base to the class, which is up for an object
    if (!up && !has_base(from, to)) {
        context.fail(invalid("a conversion between pointers to members of '" + from.name + "' and '" + to.name + "', of which none is a base of the other"));
        return out;
    }
    const Shift shift = up ? shift_to(context, to, from) : shift_to(context, from, to);
    if (context.failed) return out;
    if (shift.virtual_base) { // only cl does it, and only from the base
        context.fail(invalid("a pointer to member cannot be converted through a virtual base"));
        return out;
    }
    if (!is_microsoft(context.facts())) {
        const int64_t scale = function && context.facts().virtual_bit_in_offset ? 2 : 1;
        out.cases.push_back(MemberPointerConversion::Case{0, (up ? shift.offset : -shift.offset) * scale, 0, 0});
        return out;
    }
    // Such a class has its first base behind its vtable pointer, and pointers that cannot say so: cl's own then lead elsewhere.
    const Result<std::vector<MemberPointerField>> old_fields = member_pointer_fields(context.records, from, function),
                                                  new_fields = member_pointer_fields(context.records, to, function);
    if (!old_fields || !new_fields) {
        context.fail(old_fields ? new_fields.error() : old_fields.error());
        return out;
    }
    if (shift.offset && find(*old_fields, MemberPointerField::Offset) < 0 && find(*new_fields, MemberPointerField::Offset) < 0) {
        context.fail(unsupported("a conversion between pointers to members that have no room for the way between the classes"));
        return out;
    }
    const int64_t old_start = start_of(context, from), new_start = start_of(context, to);
    if (context.facts().constant_conversions_lose_levels && shift.offset && levels(up ? to : from, up ? from : to) > 1)
        context.fail(unsupported("a conversion between pointers to members over several levels of bases, which this compiler gets wrong in a constant"));
    if (context.facts().constant_conversions_lose_fields && !function && old_fields->size() + new_fields->size() > 2 &&
        (shift.offset || old_start || new_start || (old_fields->size() > 1 && old_fields->size() != new_fields->size())))
        context.fail(unsupported("a conversion between pointers to data members with several fields, which this compiler gets wrong in a constant"));
    if (context.failed) return out;
    // Without an entry nothing reads VbptrOffset, but comparing does. cl leaves a pointer alone where nothing else changes.
    // It fills a new field with the place in the new class, and an old one with that in the derived class.
    const bool has_vbptr = context.facts().converted_pointers_have_vbptr && &from != &to && has_virtual_bases(from) && has_virtual_bases(to) &&
                           (shift.offset || old_fields->size() != new_fields->size());
    const int64_t unused = has_vbptr ? context.layout(up || find(*old_fields, MemberPointerField::VbptrOffset) < 0 ? to : from).vbptr_offset : 0;
    out.cases.push_back(MemberPointerConversion::Case{0, old_start + (up ? shift.offset : -shift.offset) - new_start, unused, 0});
    // A member in a virtual base stays where it is in that; only its entry in the vbtable is another one.
    std::vector<const Record*> virtuals;
    collect_virtual_bases(up ? from : to, virtuals);
    for (const Record* v : virtuals)
        out.cases.push_back(MemberPointerConversion::Case{vbtable_offset(context, from, v), 0, context.layout(to).vbptr_offset, vbtable_offset(context, to, v)});
    return out;
}

// From a pointer to members of `from` to one of its class `to`.
Result<MemberPointerValue> converted(TableContext& context, MemberPointerValue value, const Record& from, const Record& to, bool function) {
    if (context.failed) return context.error;
    typedef MemberPointerField Field;
    const Result<std::vector<Field>> old_fields = member_pointer_fields(context.records, from, function),
                                     fields = member_pointer_fields(context.records, to, function);
    if (!old_fields) return old_fields.error();
    if (!fields) return fields.error();
    const MemberPointerConversion change = conversion(context, from, to, function);
    if (context.failed) return context.error;
    const int entry = find(*old_fields, Field::VbtableOffset), offset = find(*old_fields, Field::Offset);
    const int64_t in_vbtable = entry < 0 ? 0 : value.numbers[static_cast<size_t>(entry)];
    const auto fits = std::find_if(change.cases.begin(), change.cases.end(),
                                   [in_vbtable](const MemberPointerConversion::Case& c) { return c.from_vbtable_offset == in_vbtable; });
    const int64_t at = (offset < 0 ? 0 : value.numbers[static_cast<size_t>(offset)]) + fits->add;
    if (at && find(*fields, Field::Offset) < 0) return unsupported("a pointer to this member: the form has no room for its place");
    std::vector<int64_t> numbers(fields->size(), 0);
    if (function) numbers[0] = value.numbers[0];
    put(*fields, numbers, Field::Offset, at);
    put(*fields, numbers, Field::VbptrOffset, fits->vbptr_offset);
    put(*fields, numbers, Field::VbtableOffset, fits->vbtable_offset);
    value.numbers = numbers;
    for (size_t i = function ? 1 : 0; i < fields->size(); ++i)
        if ((*fields)[i].size == 4 && (numbers[i] > INT32_MAX || numbers[i] < INT32_MIN)) return unsupported("a pointer to a member further away than 2 GB");
    return value;
}

// Of a type that is meant to be a pointer to member: its class and whether it is one to a function.
Result<bool> points_to_function(QualType type) {
    if (!type.type || type.type->kind != TypeKind::MemberPointer || !type.type->member_of || !type.type->element.type)
        return invalid("this type is no pointer to member");
    return type.type->element.type->kind == TypeKind::FunctionProto;
}
} // namespace

Result<Inheritance> member_pointer_form(Records& all, const Record& of) {
    const Inheritance kind = inheritance_of(of);
    if (kind != Inheritance::Multiple || !all.facts().member_pointers_ask_offsets) return kind;
    const bool moved = is_first_with_virtual_functions(of); // the new vtable pointer goes in front of the bases
    if (moved && (!all.facts().member_pointers_fixed_in_class || first_needed(of) == MemberPointersNeeded::AfterClass)) return kind;
    // The bases alone: between the braces nothing else is known, and a class may hold such a pointer to itself.
    Record bases = of;
    bases.fields.clear();
    bases.methods.clear();
    Records alone(all.abi()); // `bases` is gone after this, and `all` may know nothing by its address
    if (!alone.layout(bases)) return unsupported("a member pointer into a class whose layout is not known");
    if (!bases_at_zero(alone, bases)) return kind;
    return Inheritance::Single;
}

Result<std::vector<MemberPointerField>> member_pointer_fields(Records& all, const Record& of, bool function) {
    typedef MemberPointerField Field;
    const AbiFacts& f = all.facts();
    const unsigned pointer = f.pointer_size;
    std::vector<Field> fields;
    if (function) fields.push_back(Field{Field::Function, 0, pointer, 0});
    if (!is_microsoft(f)) {
        if (function) fields.push_back(Field{Field::Offset, pointer, pointer, 0});
        else fields.push_back(Field{Field::Offset, 0, pointer, -1});
        return fields;
    }
    const Result<Inheritance> form = member_pointer_form(all, of);
    if (!form) return form.error();
    const bool vbtable = *form == Inheritance::Virtual || *form == Inheritance::Unknown;
    unsigned at = function ? pointer : 0;
    const auto add_number = [&](Field::Kind kind, int64_t null) {
        fields.push_back(Field{kind, at, 4, null});
        at += 4;
    };
    if (!function) add_number(Field::Offset, vbtable || (f.null_data_member_by_class && has_virtual_functions(of)) ? 0 : -1);
    else if (*form != Inheritance::Single) add_number(Field::Offset, 0);
    if (*form == Inheritance::Unknown) add_number(Field::VbptrOffset, 0);
    if (vbtable) add_number(Field::VbtableOffset, function && *form == Inheritance::Virtual ? 0 : -1);
    return fields;
}

SizeAlign size_of_member_pointer(const std::vector<MemberPointerField>& fields) {
    const uint64_t align = fields[0].size, end = fields.back().offset + fields.back().size;
    return SizeAlign{round_up(end, align), align};
}

Result<MemberPointerValue> member_pointer_value(TableContext& context, const Record& of, const Function& f) {
    if (!f.scope || f.scope->kind != ScopeKind::Record || !f.scope->record || !f.type ||
        (f.kind != FunctionKind::Method && f.kind != FunctionKind::Conversion) || f.is_deleted)
        return invalid("a pointer to member only points to a member function that is not static, deleted, a constructor or a destructor");
    const Record& in = *f.scope->record;
    if (!known(context, in)) return context.error;
    if (&in != &of && !has_base(of, in)) return invalid("class '" + in.name + "' is no base of '" + of.name + "'");
    typedef MemberPointerField Field;
    const Result<std::vector<Field>> fields = member_pointer_fields(context.records, in, true);
    if (!fields) return fields.error();
    MemberPointerValue value;
    value.numbers.resize(fields->size());
    const bool microsoft = is_microsoft(context.facts());
    if (!f.is_virtual || microsoft) value.function = &f;
    int64_t offset = -start_of(context, in);
    if (f.is_virtual) {
        const VirtualCall call = call_of(context, in, f, StructorVariant::Complete, true);
        if (context.failed) return context.error;
        if (!microsoft) {
            const bool in_offset = context.facts().virtual_bit_in_offset;
            value.numbers[0] = call.slot + (in_offset ? 0 : 1);
            offset = in_offset ? 1 : 0;
        } else {
            value.thunk.kind = SpecialKind::VirtualCallThunk;
            value.thunk.function = &f;
            value.thunk.offset = call.slot;
            for (const PointerStep& s : call.to_this) {
                if (s.kind != PointerStep::AddLoaded) {
                    offset += s.offset;
                    continue;
                }
                offset = 0; // the vbtable's entry leads to the virtual base itself
                put(*fields, value.numbers, Field::VbptrOffset, context.layout(in).vbptr_offset);
                put(*fields, value.numbers, Field::VbtableOffset, s.offset);
            }
        }
    }
    put(*fields, value.numbers, Field::Offset, offset);
    return converted(context, value, in, of, true);
}

Result<MemberPointerValue> member_pointer_value(TableContext& context, const Record& of, const Record& in, uint64_t offset) {
    if (!known(context, in)) return context.error;
    if (&in != &of && !has_base(of, in)) return invalid("class '" + in.name + "' is no base of '" + of.name + "'");
    // Where a virtual base is depends on the whole object.
    if (has_virtual_bases(in) && offset >= context.layout(in).nv_size)
        return invalid("at this offset class '" + in.name + "' has only its virtual bases, which no pointer to a member leads into");
    if (offset > context.layout(in).size) return invalid("class '" + in.name + "' ends before this offset");
    const Result<std::vector<MemberPointerField>> fields = member_pointer_fields(context.records, in, false);
    if (!fields) return fields.error();
    MemberPointerValue value;
    value.numbers.resize(fields->size());
    value.numbers[0] = static_cast<int64_t>(offset) - start_of(context, in);
    return converted(context, value, in, of, false);
}

Result<MemberPointerLayout> member_pointer_layout(const Session& session, QualType type) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::MemberPointers)) return unverified(abi.target, Question::MemberPointers);
    const Result<bool> function = points_to_function(type);
    if (!function) return function.error();
    Records& all = session.records();
    const Result<std::vector<MemberPointerField>> fields = member_pointer_fields(all, *type.type->member_of, *function);
    if (!fields) return fields.error();
    MemberPointerLayout out;
    out.fields = *fields;
    return out;
}

Result<MemberPointerUse> member_pointer_use(const Session& session, QualType type) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::MemberPointerUse)) return unverified(abi.target, Question::MemberPointerUse);
    typedef MemberPointerField Field;
    const Result<bool> function = points_to_function(type);
    if (!function) return function.error();
    TableContext context(session.records());
    const Record& of = *type.type->member_of;
    const Result<std::vector<Field>> fields = member_pointer_fields(context.records, of, *function);
    if (!fields) return fields.error();
    MemberPointerUse out;
    const auto from = [&](PointerStep step, Field::Kind kind) {
        step.field = find(*fields, kind);
        out.way.push_back(step);
    };
    const int vbptr = find(*fields, Field::VbptrOffset), entry = find(*fields, Field::VbtableOffset);
    if (entry >= 0) {
        if (vbptr >= 0) {
            out.skip_unless = entry;
            from(add(0), Field::VbptrOffset);
        } else {
            append(out.way, context.layout(of).vbptr_offset);
        }
        from(add_loaded(0, 4), Field::VbtableOffset);
    }
    if (find(*fields, Field::Offset) >= 0) from(add(0), Field::Offset);
    if (*function && !is_microsoft(abi.facts)) out.virtual_field = out.shift = abi.facts.virtual_bit_in_offset ? 1 : 0;
    if (context.failed) return context.error;
    return out;
}

Result<MemberPointerValue> member_pointer_to(const Session& session, QualType type, const Function& function) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::MemberPointers)) return unverified(abi.target, Question::MemberPointers);
    const Result<bool> to_function = points_to_function(type);
    if (!to_function) return to_function.error();
    if (!*to_function) return invalid("a pointer to a data member does not point to a function");
    const FunctionType& wanted = *type.type->element.type->function;
    if (function.type && (!same_type(wanted.result, function.type->result) || !same_parameters(wanted, *function.type) ||
                          wanted.this_quals != function.type->this_quals || wanted.ref_qual != function.type->ref_qual))
        return invalid("the function '" + function.name + "' has another type than this pointer points to");
    TableContext context(session.records());
    return member_pointer_value(context, *type.type->member_of, function);
}

Result<MemberPointerValue> member_pointer_to(const Session& session, QualType type, const Record& in, uint64_t offset) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::MemberPointers)) return unverified(abi.target, Question::MemberPointers);
    const Result<bool> to_function = points_to_function(type);
    if (!to_function) return to_function.error();
    if (*to_function) return invalid("a pointer to member function does not point to a field");
    TableContext context(session.records());
    return member_pointer_value(context, *type.type->member_of, in, offset);
}

Result<std::string> symbol_name(const Session& session, const MemberPointerValue& value) {
    if (!value.function) return invalid("this pointer to member holds no address");
    if (value.thunk.function) return symbol_name(session, value.thunk);
    return symbol_name(session, *value.function, StructorVariant::Complete);
}

Result<MemberPointerConversion> member_pointer_conversion(const Session& session, QualType from, QualType to) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::MemberPointers)) return unverified(abi.target, Question::MemberPointers);
    const Result<bool> function = points_to_function(from), same = points_to_function(to);
    if (!function) return function.error();
    if (!same) return same.error();
    if (*function != *same) return invalid("pointers to data members and to functions do not convert to each other");
    TableContext context(session.records());
    const MemberPointerConversion out = conversion(context, *from.type->member_of, *to.type->member_of, *function);
    if (context.failed) return context.error;
    return out;
}

} // namespace linkrule
