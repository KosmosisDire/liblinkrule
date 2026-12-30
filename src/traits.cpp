// Class traits, worked out from the declared special members, the bases and the fields.
#include "records.hpp"

#include <set>

namespace linkrule {

namespace {
typedef RecordTraits::Member Member;

Member member(Member::State state, bool trivial) {
    Member m;
    m.state = state;
    m.trivial = trivial;
    return m;
}

bool usable(const Member& m) { return m.state == Member::Usable; }

// What copying from an rvalue runs: the move, or the copy where there is no move.
const Member& for_rvalue(const Member& move, const Member& copy) { return move.state == Member::Absent ? copy : move; }

bool trivial_or_missing(const Member& m) { return !usable(m) || m.trivial; }

bool declared(Special s) { return s != Special::Implicit; }

bool is_const(QualType type) {
    while (type.type->kind == TypeKind::Array && !(type.quals & QualConst)) type = type.type->element;
    return (type.quals & QualConst) != 0;
}

// Unnamed bit-fields are not members: they are never initialized or copied.
bool is_member(const Field& f) { return !(f.is_bitfield && f.name.empty()); }

// The base subobjects of a class: a virtual base appears once, any other base once per path.
struct Subobjects {
    struct Node {
        const Record* record;
        std::vector<size_t> bases;
    };
    std::vector<Node> nodes;
    std::map<const Record*, size_t> virtuals;

    size_t add(const Record& r) {
        const size_t index = nodes.size();
        nodes.push_back(Node{&r, std::vector<size_t>()});
        for (const Base& b : r.bases) {
            size_t child;
            if (!b.is_virtual) child = add(*b.record);
            else if (virtuals.count(b.record)) child = virtuals[b.record];
            else {
                child = add(*b.record);
                virtuals[b.record] = child;
            }
            nodes[index].bases.push_back(child);
        }
        return index;
    }

    bool contains(size_t outer, size_t inner) const {
        for (size_t b : nodes[outer].bases)
            if (b == inner || contains(b, inner)) return true;
        return false;
    }

    // Like contains(), with any copy of the class of `inner`.
    bool contains_class(size_t outer, size_t inner) const {
        for (size_t n = 0; n < nodes.size(); ++n)
            if (nodes[n].record == nodes[inner].record && contains(outer, n)) return true;
        return false;
    }

    bool overrides(size_t node, const Function& f) const {
        for (size_t b : nodes[node].bases) {
            for (const Function* m : nodes[b].record->methods)
                if (m->is_virtual && same_function(*m, f)) return true;
            if (overrides(b, f)) return true;
        }
        return false;
    }
};

// [class.virtual]: the last class to override a virtual function decides, and there must be one such class for every
// subobject that has the function. Returns false if there is not; `abstract` is set when one of them is pure.
// MSVC compares classes instead of subobjects: with two copies of a class, what overrides one overrides the other.
bool find_final_overriders(const Record& r, bool compare_classes, bool& abstract) {
    Subobjects all;
    all.add(r);
    for (size_t s = 0; s < all.nodes.size(); ++s)
        for (const Function* f : all.nodes[s].record->methods) {
            if (!f->is_virtual) continue;
            if (f->kind == FunctionKind::Destructor) { // every class has one, so it is always the outermost
                if (s == 0) abstract |= f->is_pure;
                continue;
            }
            if (all.overrides(s, *f)) continue; // decided where the function comes from
            std::vector<std::pair<size_t, const Function*>> overriders(1, std::make_pair(s, f));
            for (size_t t = 0; t < all.nodes.size(); ++t)
                for (const Function* m : all.nodes[t].record->methods)
                    if (t != s && same_function(*m, *f) && all.contains(t, s)) overriders.push_back(std::make_pair(t, m));
            std::vector<const Function*> last;
            for (const auto& o : overriders) {
                bool overridden = false;
                for (const auto& other : overriders)
                    overridden |= compare_classes ? all.contains_class(other.first, o.first) : all.contains(other.first, o.first);
                if (overridden) continue;
                if (!compare_classes || last.empty() || last[0] != o.second) last.push_back(o.second);
                abstract |= o.second->is_pure;
            }
            if (last.size() != 1) return false;
        }
    return true;
}

void find_virtual_bases(const Record& r, bool reachable, std::set<const Record*>& all, std::set<const Record*>& reached) {
    for (const Base& b : r.bases) {
        const bool reaches = reachable && b.access != Access::Private;
        if (b.is_virtual) {
            all.insert(b.record);
            if (reaches) reached.insert(b.record);
        }
        find_virtual_bases(*b.record, reaches, all, reached);
    }
}

// All virtual bases, direct and inherited. False when one is only inherited privately by another base: every class builds
// and destroys its virtual bases itself, which it may not do with that one.
bool find_virtual_bases(const Record& r, std::set<const Record*>& all) {
    std::set<const Record*> reached;
    for (const Base& b : r.bases) {
        if (b.is_virtual) {
            all.insert(b.record);
            reached.insert(b.record);
        }
        find_virtual_bases(*b.record, true, all, reached);
    }
    return all == reached;
}

// Compilers do not agree what makes a base a class with fields. All traits of `r` are known.
bool has_fields(Records& all, const Record& r, bool direct) {
    const AbiFacts& facts = all.facts();
    const bool empty = all.traits(r)->empty;
    if (facts.empty_bases_with_fields == EmptyBases::OnlyEmptinessCounts) return !empty;
    if (empty && facts.empty_bases_with_fields == EmptyBases::CountDirectly && !direct) return false;
    for (const Field& f : r.fields)
        if (is_member(f) || (!facts.unnamed_bitfields_are_nothing && (f.bit_width || facts.zero_bitfields_are_fields)))
            return true;
    for (const Base& b : r.bases)
        if (has_fields(all, *b.record, false)) return true;
    return false;
}

// Whether a const object of the class can go without an initializer.
bool can_be_const(const Record& r, const AbiFacts& facts) {
    if (facts.const_class == ConstClass::Always || r.default_ctor == Special::UserProvided) return true;
    if (facts.const_class == ConstClass::WrittenConstructor) return false;
    const bool one_is_enough = r.tag == Tag::Union && facts.one_initializer_fills_union;
    bool any_member = false, all = true;
    for (const Field& f : r.fields) {
        if (!is_member(f) && (!f.bit_width || !facts.unnamed_bitfields_need_initializer)) continue;
        any_member = true;
        if (f.has_initializer && one_is_enough) return true;
        const Record* record = record_of(f.type);
        all &= f.has_initializer || (record && can_be_const(*record, facts));
    }
    if (one_is_enough) return !any_member;
    for (const Base& b : r.bases) all &= can_be_const(*b.record, facts);
    return all;
}

bool has_members(const Record& r) {
    for (const Field& f : r.fields)
        if (is_member(f)) return true;
    for (const Base& b : r.bases)
        if (has_members(*b.record)) return true;
    return false;
}

bool has_overlapping_fields(const Record& r) {
    for (const Field& f : r.fields)
        if (f.no_unique_address) return true;
    for (const Base& b : r.bases)
        if (has_overlapping_fields(*b.record)) return true;
    return false;
}

bool holds_nothing(Records& all, const Record& r);

// Whether the field is a [[no_unique_address]] one that takes no room. An array takes some.
bool has_no_size(Records& all, const Field& f) {
    const bool counts = f.type.type->kind == TypeKind::Record || all.facts().overlapping_arrays_are_nothing;
    const Record* record = all.overlaps(f) && counts ? record_of(f.type) : nullptr;
    if (!record || !holds_nothing(all, *record)) return false;
    if (all.facts().overlapping_class_fields_have_size)
        for (const Field& inner : record->fields)
            if (record_of(inner.type)) return false;
    return true;
}

bool is_nothing(Records& all, const Field& f) {
    if (f.is_bitfield) return is_no_data(f, all.facts());
    return has_no_size(all, f);
}

// std::is_empty never holds for a union, and still one without data takes no room.
bool holds_nothing(Records& all, const Record& r) {
    if (r.tag != Tag::Union) return all.traits(r)->empty;
    for (const Field& f : r.fields)
        if (!is_nothing(all, f)) return false;
    return true;
}

// Whether a field has the type of a base, where the compiler looks for one.
bool has_type_of_base(Records& all, const Record& r, const std::set<const Record*>& bases) {
    const AbiFacts& facts = all.facts();
    const bool anywhere = facts.base_in_field == BaseInField::Anywhere;
    if (bases.empty()) return false;
    if (facts.base_in_field == BaseInField::First) {
        if (r.fields.empty() || r.fields[0].type.type->kind != TypeKind::Record) return false;
        for (const Base& b : r.bases)
            if (b.record == r.fields[0].type.type->record) return true;
        return false;
    }
    bool first = true;
    for (const Field& f : r.fields) {
        if (!is_member(f)) continue;
        const Record* record = record_of(f.type);
        const bool counts = first || anywhere || r.tag == Tag::Union || has_no_size(all, f);
        if (record && counts && (bases.count(record) || has_type_of_base(all, *record, bases))) return true;
        first = false;
    }
    if (anywhere)
        for (const Base& b : r.bases)
            if (has_type_of_base(all, *b.record, bases)) return true;
    return false;
}

// Standard layout as C++11 first had it, which Clang still asks for plain data where that means the C++11 kind. Unlike today
// a base may be there twice, unnamed bit-fields are nothing, and only direct bases may not have the type of the first field.
bool was_standard_layout(Records& all, const Record& r) { // without virtual functions and bases of its own
    const auto fits = [&all](const Record& part) { return !all.traits(part)->dynamic && was_standard_layout(all, part); };
    const Field* first = nullptr;
    for (const Field& f : r.fields) {
        if (!is_member(f)) continue;
        if (!first) first = &f;
        const Record* record = record_of(f.type);
        if (is_reference(f.type) || f.access != first->access || (record && !fits(*record))) return false;
    }
    unsigned with_fields = first != nullptr;
    for (const Base& b : r.bases) {
        if (!fits(*b.record) || (first && record_of(first->type) == b.record)) return false;
        with_fields += has_members(*b.record);
    }
    return with_fields <= 1;
}

struct Piece {
    const RecordTraits* traits; // null for a type that is not a class
    const Field* field;         // null for a base
    enum Kind { Own, DirectVirtual, IndirectVirtual } kind;
};
} // namespace

bool same_function(const Function& a, const Function& b) {
    if (a.kind == FunctionKind::Destructor || b.kind == FunctionKind::Destructor) return a.kind == b.kind;
    if (a.kind != b.kind || a.op != b.op || a.name != b.name) return false;
    if (a.kind == FunctionKind::Conversion && !same_type(a.type->result, b.type->result)) return false;
    return same_parameters(*a.type, *b.type) && a.type->this_quals == b.type->this_quals && a.type->ref_qual == b.type->ref_qual;
}

bool has_virtual_dtor(const Record& r) {
    for (const Function* m : r.methods)
        if (m->is_virtual && m->kind == FunctionKind::Destructor) return true;
    for (const Base& b : r.bases)
        if (has_virtual_dtor(*b.record)) return true;
    return false;
}

const Record* record_of(QualType type) {
    while (type.type && type.type->kind == TypeKind::Array) type = type.type->element;
    return type.type && type.type->kind == TypeKind::Record ? type.type->record : nullptr;
}

const Result<RecordTraits>& Records::traits(const Record& r) {
    std::unique_ptr<Result<RecordTraits>>& slot = traits_[&r];
    if (!slot) {
        // Replaced below; a class that contains itself finds this error.
        slot.reset(new Result<RecordTraits>(invalid("class '" + r.name + "' contains itself")));
        const Result<RecordTraits> done = work_out_traits(r);
        *slot = done;
    }
    return *slot;
}

Result<RecordTraits> Records::work_out_traits(const Record& r) {
    if (!r.complete) return invalid("class '" + r.name + "' is incomplete");
    const bool is_union = r.tag == Tag::Union;
    RecordTraits t;

    // ---- Virtual functions
    for (const Function* m : r.methods) t.polymorphic |= m->is_virtual;
    t.empty = !is_union;
    t.standard_layout = true;
    for (const Base& b : r.bases) {
        const Result<RecordTraits>& base = traits(*b.record);
        if (!base) return base.error();
        t.polymorphic |= base->polymorphic;
        t.dynamic |= base->dynamic || b.is_virtual; // virtual bases need a table, too
        t.empty &= base->empty;
        t.standard_layout &= base->standard_layout;
    }
    t.dynamic |= t.polymorphic;
    std::set<const Record*> virtual_bases;
    if (!find_virtual_bases(r, virtual_bases)) return unsupported("a virtual base that another base inherits privately");
    if (t.polymorphic && !find_final_overriders(r, facts_.overriders_compare_classes, t.abstract))
        return invalid("a virtual function of '" + r.name + "' has no unique final overrider");

    // ---- What the class is made of: each part has a say in every special member
    std::vector<Piece> parts;
    for (const Base& b : r.bases)
        if (!b.is_virtual) parts.push_back(Piece{&*traits(*b.record), nullptr, Piece::Own});
    for (const Record* v : virtual_bases) {
        bool direct = false;
        for (const Base& b : r.bases) direct |= b.record == v && b.is_virtual;
        parts.push_back(Piece{&*traits(*v), nullptr, direct ? Piece::DirectVirtual : Piece::IndirectVirtual});
    }
    for (const Field& f : r.fields) {
        if (!f.type.type) return invalid("a field of '" + r.name + "' has no type");
        if (f.no_unique_address && facts_.overlapping_fields_are_unknown)
            return unsupported("[[msvc::no_unique_address]] before MSVC 19.43");
        const Record* record = record_of(f.type);
        const RecordTraits* traits_of_field = nullptr;
        if (record) {
            const Result<RecordTraits>& field = traits(*record);
            if (!field) return field.error();
            if (facts_.msvc_overlapping_fields && overlaps(f) && holds_nothing(*this, *record)) {
                // Its size is not always zero then, nor is the class around it always empty.
                const Result<ClassLayout>& inner = layout(*record);
                if (!inner) return inner.error();
                if (has_overlapping_fields(*record) || inner->nv_size)
                    return unsupported("an empty [[msvc::no_unique_address]] field of a class made of several empty ones");
            }
            traits_of_field = &*field;
        }
        if (is_member(f)) parts.push_back(Piece{traits_of_field, &f, Piece::Own});
    }

    const auto const_needs_initializer = [&](bool any_initializer) {
        if (!is_union || facts_.const_union == ConstUnion::NotAnyUninitialized) return true;
        return facts_.const_union == ConstUnion::NotAny && !any_initializer;
    };

    // ---- Special members: [class.default.ctor], [class.copy.ctor], [class.copy.assign], [class.dtor]
    bool all_const = is_union, any_member = false, any_initializer = false;
    for (const Piece& p : parts) {
        if (!p.field) continue;
        any_member = true;
        all_const &= is_const(p.field->type);
        any_initializer |= p.field->has_initializer;
    }
    const bool plain = !t.dynamic;
    bool construct = !(all_const && any_member && facts_.const_union == ConstUnion::NotAll);
    bool copy = true, move = true, assign = true, move_assign = true, destroy = true;
    bool trivial_construct = plain && !any_initializer, trivial_copy = plain, trivial_move = plain;
    bool trivial_assign = plain, trivial_move_assign = plain, trivial_destroy = !has_virtual_dtor(r);
    bool const_class = false;
    bool quiet_move = plain, quiet_move_assign = plain; // whether a move of this class would need code if it had one
    const bool microsoft = facts_.virtual_bases_of_abstract == AbstractRule::Microsoft;
    bool has_pure = false;
    for (const Function* m : r.methods) has_pure |= m->is_pure;
    // Only a whole object builds, copies and destroys virtual bases, and an abstract class is never one ([special] 7).
    // Microsoft's compiler only sees that where the class itself declares a pure virtual function.
    const auto leaves_virtual_bases = [&](Special written, bool copies) {
        if (has_pure || !t.abstract || microsoft) return has_pure;
        return facts_.inherited_pure == InheritedPure::UnknownToDefaulted ? written != Special::Defaulted
                                                                          : !copies || declared(written);
    };
    const bool ignores = facts_.virtual_bases_of_abstract != AbstractRule::Count;
    const bool construct_leaves = ignores && leaves_virtual_bases(r.default_ctor, false);
    const bool copy_leaves = ignores && leaves_virtual_bases(r.copy_ctor, true);
    const bool move_leaves = ignores && leaves_virtual_bases(r.move_ctor, true);
    // GCC defaults a destructor that overrides one as soon as it has seen the class, as if that were written.
    const Special dtor = !declared(r.dtor) && has_virtual_dtor(r) ? Special::Defaulted : r.dtor;
    const bool destroy_leaves = ignores && facts_.virtual_bases_of_abstract != AbstractRule::CountDestructor &&
                                leaves_virtual_bases(dtor, false);
    for (const Piece& p : parts) {
        const bool initialized = p.field && p.field->has_initializer;
        const bool constant = p.field && is_const(p.field->type);
        if (p.field && is_reference(p.field->type)) {
            construct &= initialized;
            assign = move_assign = false;
            if (p.field->type.type->kind == TypeKind::RValueRef) copy = false;
        }
        if (constant) {
            assign &= p.traits != nullptr;
            move_assign &= p.traits != nullptr;
        }
        if (!p.traits) {
            if (constant && !initialized && const_needs_initializer(any_initializer)) construct = false;
            continue;
        }
        const RecordTraits& s = *p.traits;
        const_class |= constant;
        const bool shared = p.kind != Piece::Own; // a virtual base
        const bool skipped = shared && destroy_leaves;
        // An object that is const can only be copied from, and never assigned to.
        const Member& moved = constant ? s.copy_ctor : for_rvalue(s.move_ctor, s.copy_ctor);
        const Member& move_assigned = for_rvalue(s.move_assign, s.copy_assign);
        // A union does not know which member lives, so it can only do what needs no code ([class.union]).
        const auto works = [is_union](const Member& m) { return usable(m) && (!is_union || m.trivial); };
        if (!initialized && !(shared && construct_leaves)) construct &= is_union && any_initializer ? true : works(s.default_ctor);
        if (constant && !initialized && const_needs_initializer(any_initializer))
            construct &= can_be_const(*record_of(p.field->type), facts_);
        copy &= works(s.copy_ctor) || (shared && copy_leaves);
        move &= works(moved) || (shared && move_leaves);
        if (p.kind != Piece::IndirectVirtual) { // assignment leaves those to the direct bases
            assign &= works(s.copy_assign) && !constant;
            move_assign &= works(move_assigned) && !constant;
        }
        destroy &= works(s.dtor) || skipped;
        if (!usable(s.dtor) && !skipped) construct = copy = move = false;
        trivial_construct &= s.default_ctor.trivial;
        trivial_copy &= s.copy_ctor.trivial;
        trivial_move &= moved.trivial;
        trivial_assign &= s.copy_assign.trivial;
        trivial_move_assign &= move_assigned.trivial;
        // Microsoft's compiler asks only the direct bases here, and an abstract one may have skipped its virtual bases.
        trivial_destroy &= s.dtor.trivial || (microsoft && (skipped || p.kind == Piece::IndirectVirtual));
        quiet_move &= s.move_ctor.trivial;
        quiet_move_assign &= s.move_assign.trivial;
    }
    if (facts_.unusable_copies_count) {
        trivial_move &= quiet_move;
        trivial_move_assign &= quiet_move_assign;
    }
    const auto settle = [](Special written, bool possible, bool trivial) {
        if (written == Special::Deleted || (!possible && written != Special::UserProvided))
            return member(Member::Deleted, trivial && written != Special::UserProvided);
        return member(Member::Usable, trivial && written != Special::UserProvided);
    };
    const bool user_move = declared(r.move_ctor) || declared(r.move_assign);
    const bool user_copy = declared(r.copy_ctor) || declared(r.copy_assign);
    const bool implicit_move = !user_copy && !user_move && !declared(r.dtor);
    if (declared(r.default_ctor) || (!declared(r.copy_ctor) && !declared(r.move_ctor) && !r.has_other_ctors))
        t.default_ctor = settle(r.default_ctor, construct, trivial_construct);
    t.copy_ctor = settle(r.copy_ctor, copy && (declared(r.copy_ctor) || !user_move), trivial_copy);
    t.copy_assign = settle(r.copy_assign, assign && (declared(r.copy_assign) || !user_move), trivial_assign);
    t.dtor = settle(r.dtor, destroy, trivial_destroy);
    const auto settle_move = [&](Special written, bool possible, bool trivial, bool quiet) {
        if (!declared(written) && !implicit_move) return member(Member::Absent, quiet);
        // A defaulted move that would be deleted is ignored by overload resolution (CWG1402).
        if (written != Special::Deleted && written != Special::UserProvided && !possible)
            return member(Member::Absent, trivial);
        return settle(written, possible, trivial);
    };
    t.move_ctor = settle_move(r.move_ctor, move, trivial_move, quiet_move);
    t.move_assign = settle_move(r.move_assign, move_assign, trivial_move_assign, quiet_move_assign);

    // ---- Shape
    t.empty &= !t.dynamic && !(r.align > 1 && facts_.alignas_ends_empty);
    bool same_access = true;
    const Field* first = nullptr;
    for (const Field& f : r.fields) {
        if (!is_nothing(*this, f)) t.empty = false;
        if (!is_member(f) && !facts_.unnamed_bitfields_have_access) continue;
        if (!first) first = &f;
        same_access &= f.access == first->access;
    }

    // [class.prop]: only one class of the hierarchy has fields, no base appears twice, and no field that
    // may share its address with a base has the same type.
    unsigned with_fields = 0;
    for (const Field& f : r.fields)
        if (is_member(f) || facts_.own_unnamed_bitfields_are_fields) with_fields = 1;
    std::set<const Record*> bases;
    bool repeated = false;
    for (const Base& b : r.bases) {
        with_fields += has_fields(*this, *b.record, true);
        repeated |= !collect_bases(*b.record, bases) && !facts_.repeated_bases_are_standard;
    }
    t.standard_layout &= !t.dynamic && same_access && with_fields <= 1 && !repeated && !has_type_of_base(*this, r, bases);
    for (const Piece& p : parts) {
        if (p.traits) t.standard_layout &= p.traits->standard_layout;
        if (p.field && is_reference(p.field->type)) t.standard_layout = false;
    }

    if (facts_.copyable_ignores_deleted) {
        t.trivially_copyable = trivial_or_missing(t.copy_ctor) && trivial_or_missing(t.move_ctor) &&
                               trivial_or_missing(t.copy_assign) && trivial_or_missing(t.move_assign) &&
                               usable(t.dtor) && t.dtor.trivial &&
                               (usable(t.copy_ctor) || usable(t.move_ctor) || usable(t.copy_assign) ||
                                usable(t.move_assign));
    } else {
        // Every operation the class declares or would get, deleted or not, must need no code.
        const bool every = implicit_move || facts_.unusable_copies_count;
        const bool has_move = declared(r.move_ctor) || every, has_move_assign = declared(r.move_assign) || every;
        t.trivially_copyable = t.copy_ctor.trivial && t.copy_assign.trivial && t.dtor.trivial &&
                               (t.move_ctor.trivial || !has_move) && (t.move_assign.trivial || !has_move_assign) &&
                               !(const_class && implicit_move && facts_.const_members_move_by_code);
    }

    // ---- Plain data, in the sense of the binary interface
    bool public_fields = true;
    for (const Field& f : r.fields)
        if (is_member(f) || facts_.pod_asks_access_of_unnamed_bitfields) public_fields &= f.access == Access::Public;
    bool pod_parts = true, overlapping = false;
    for (const Piece& p : parts) {
        if (!p.field) continue;
        overlapping |= overlaps(*p.field);
        pod_parts &= !is_reference(p.field->type) && (!p.traits || p.traits->abi_pod);
    }
    if (facts_.cxx_abi == CxxAbi::Microsoft) {
        // Observed, and the same as Clang's isTrivialForMSVC: a C++14 aggregate without bases that assigns and destroys
        // trivially.
        t.abi_pod = public_fields && r.bases.empty() && !t.polymorphic && usable(t.copy_assign) &&
                    t.copy_assign.trivial && t.dtor.trivial && !r.has_other_ctors &&
                    r.default_ctor != Special::UserProvided && r.copy_ctor != Special::UserProvided &&
                    r.move_ctor != Special::UserProvided;
    } else if (facts_.pod_is_cxx11) {
        t.abi_pod = !t.dynamic && was_standard_layout(*this, r) && t.trivially_copyable &&
                    t.default_ctor.trivial && // even if it is deleted
                    t.default_ctor.state != RecordTraits::Member::Absent;
        if (r.align && facts_.pod_forbids_alignas_with_members)
            t.abi_pod &= !declared(r.default_ctor) && !declared(r.copy_ctor) && !declared(r.copy_assign) &&
                         !declared(r.dtor);
    } else {
        // Itanium C++ ABI 1.1, "POD for the purpose of layout": the C++03 rule, which each compiler carried over to the
        // later language in its own way.
        const auto keeps = [](Special s, bool defaulted_is_fine) {
            return s == Special::Implicit || (s != Special::UserProvided && defaulted_is_fine);
        };
        t.abi_pod = public_fields && pod_parts && (!overlapping || facts_.pod_allows_overlapping_fields) &&
                    r.bases.empty() && !t.polymorphic && !r.has_other_ctors &&
                    keeps(r.default_ctor, facts_.pod_allows_defaulted_ctors) &&
                    keeps(r.copy_ctor, facts_.pod_allows_defaulted_ctors) &&
                    keeps(r.move_ctor, facts_.pod_allows_defaulted_ctors) &&
                    keeps(r.copy_assign, facts_.pod_allows_defaulted_members) &&
                    keeps(r.dtor, facts_.pod_allows_defaulted_members) &&
                    (keeps(r.move_assign, facts_.pod_allows_defaulted_members) || facts_.pod_allows_user_move_assign) &&
                    (!any_initializer || facts_.pod_allows_field_initializers);
    }

    return t;
}

const Result<CallTraits>& Records::calls(const Record& r) {
    std::unique_ptr<Result<CallTraits>>& known = calls_[&r];
    if (!known) known.reset(new Result<CallTraits>(work_out_calls(r)));
    return *known;
}

Result<CallTraits> Records::work_out_calls(const Record& r) {
    const Result<RecordTraits>& known = traits(r);
    if (!known) return known.error();
    const RecordTraits& t = *known;
    CallTraits inside; // what the bases and members ask for
    inside.copy = inside.move = inside.dtor = inside.by_value = true;
    const auto add = [&](const Record& part) {
        const Result<CallTraits>& c = calls(part);
        if (!c) return false;
        const bool forgotten = part.trivial_abi && part.copies_defined_early;
        const bool copy = c->copy && !(forgotten && part.copy_ctor == Special::UserProvided);
        const bool move = c->move && !(forgotten && part.move_ctor == Special::UserProvided);
        inside.copy &= copy;
        inside.move &= traits(part)->move_ctor.state == Member::Absent ? copy : move;
        inside.dtor &= c->dtor;
        inside.by_value &= c->by_value;
        return true;
    };
    if (facts_.has_trivial_abi) {
        for (const Base& b : r.bases)
            if (!add(*b.record)) return calls(*b.record).error();
        for (const Field& f : r.fields)
            if (const Record* part = record_of(f.type))
                if (!add(*part)) return calls(*part).error();
    }
    // Clang drops the attribute from a class that cannot follow it. Members that were never declared stay free of code even
    // then (seen in Clang 7, 13, 20 and 21).
    const bool written = r.trivial_abi && facts_.has_trivial_abi;
    const bool applies = written && !t.dynamic && inside.by_value && (usable(t.copy_ctor) || usable(t.move_ctor));
    const auto quiet = [&](const Member& own, Special s, bool parts) {
        if (own.trivial || applies) return true;
        if (s == Special::UserProvided || !facts_.has_trivial_abi || t.dynamic) return false;
        return parts || (written && s == Special::Implicit);
    };
    CallTraits c;
    c.copy = quiet(t.copy_ctor, r.copy_ctor, inside.copy);
    c.move = quiet(t.move_ctor, r.move_ctor, inside.move);
    c.dtor = quiet(t.dtor, r.dtor, inside.dtor);
    const bool can_copy = usable(t.copy_ctor), can_move = usable(t.move_ctor);
    if (facts_.cxx_abi == CxxAbi::Microsoft) {
        // Observed: a trivial copy constructor is what counts. A destructor only matters to classes that do not fit the
        // registers of one argument.
        c.by_value = can_copy && c.copy && usable(t.dtor) && c.dtor;
        if (!c.by_value && can_copy && t.copy_ctor.trivial) {
            const Result<ClassLayout>& l = layout(r);
            if (!l) return l.error();
            c.by_value = l->size <= facts_.max_register_class;
        }
    } else if (facts_.calls_ignore_moves) {
        c.by_value = c.copy && c.dtor;
    } else {
        // Itanium C++ ABI 1.1, "non-trivial for the purposes of calls".
        const bool all = facts_.unusable_copies_count;
        const bool needs_code = (!c.copy && (all || can_copy)) || (!c.move && (all || can_move)) ||
                                (!c.dtor && (all || usable(t.dtor)));
        const bool user_move = declared(r.move_ctor) || declared(r.move_assign);
        const bool unwritten = facts_.unwritten_copies_count_as_usable && !declared(r.copy_ctor) && !user_move;
        c.by_value = !needs_code && (can_copy || can_move || unwritten || !facts_.deleted_copies_by_address);
    }
    return c;
}

Result<RecordTraits> record_traits(const Abi& abi, const Record& r) {
    Records all(abi);
    const Result<CallTraits>& calls = all.calls(r);
    if (!calls) return calls.error();
    RecordTraits t = *all.traits(r);
    t.trivial_for_calls = calls->by_value;
    return t;
}

} // namespace linkrule
