// Class traits, worked out from the declared special members, the bases and the fields.
#include "records.hpp"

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

bool declared(Special s) { return s != Special::Implicit; }

bool is_const(QualType type) {
    while (type.type->kind == TypeKind::Array && !(type.quals & QualConst)) type = type.type->element;
    return (type.quals & QualConst) != 0;
}

bool is_reference(QualType type) {
    return type.type->kind == TypeKind::LValueRef || type.type->kind == TypeKind::RValueRef;
}

// Unnamed bit-fields are not members: they are never initialized or copied.
bool is_member(const Field& f) { return !(f.is_bitfield && f.name.empty()); }

bool same_function(const Function& a, const Function& b) {
    if (a.kind == FunctionKind::Destructor || b.kind == FunctionKind::Destructor) return a.kind == b.kind;
    if (a.kind != b.kind || a.op != b.op || a.name != b.name) return false;
    if (a.kind == FunctionKind::Conversion && !same_type(a.type->result, b.type->result)) return false;
    return same_parameters(*a.type, *b.type) && a.type->this_quals == b.type->this_quals && a.type->ref_qual == b.type->ref_qual;
}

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
};

bool has_pure(const Record& r) {
    for (const Function* m : r.methods)
        if (m->is_pure) return true;
    for (const Base& b : r.bases)
        if (has_pure(*b.record)) return true;
    return false;
}

// [class.abstract]: abstract when a pure virtual function is its own final overrider in some subobject.
bool is_abstract(const Record& r) {
    if (!has_pure(r)) return false;
    Subobjects all;
    all.add(r);
    for (size_t s = 0; s < all.nodes.size(); ++s)
        for (const Function* pure : all.nodes[s].record->methods) {
            if (!pure->is_pure) continue;
            // Every class has a destructor, so any derived class overrides a pure one.
            bool overridden = pure->kind == FunctionKind::Destructor && s != 0;
            for (size_t t = 0; t < all.nodes.size() && !overridden; ++t)
                for (const Function* m : all.nodes[t].record->methods)
                    if (m != pure && same_function(*m, *pure) && all.contains(t, s)) overridden = true;
            if (!overridden) return true;
        }
    return false;
}

bool has_fields(const Record& r) {
    if (!r.fields.empty()) return true;
    for (const Base& b : r.bases)
        if (has_fields(*b.record)) return true;
    return false;
}

// Adds the class and all its bases; false when one was there already.
bool collect_bases(const Record& r, std::set<const Record*>& out) {
    bool fresh = out.insert(&r).second;
    for (const Base& b : r.bases) fresh &= collect_bases(*b.record, out);
    return fresh;
}

// Whether a field that shares its address with the start of the class has one of these types.
bool starts_with(const Record& r, const std::set<const Record*>& types) {
    if (types.empty()) return false;
    for (const Field& f : r.fields) {
        if (!is_member(f)) continue;
        const Record* record = record_of(f.type);
        if (record && (types.count(record) || starts_with(*record, types))) return true;
        if (r.tag != Tag::Union) return false;
    }
    for (const Base& b : r.bases)
        if (starts_with(*b.record, types)) return true;
    return false;
}

struct Piece {
    const RecordTraits* traits; // null for a type that is not a class
    const Field* field;         // null for a base
};
} // namespace

const Record* record_of(QualType type) {
    while (type.type && type.type->kind == TypeKind::Array) type = type.type->element;
    return type.type && type.type->kind == TypeKind::Record ? type.type->record : nullptr;
}

namespace {
bool holds_nothing(Records& all, const Record& r);

// Whether the field is a [[no_unique_address]] one that takes no room. An array of empty objects does.
bool has_no_size(Records& all, const Field& f) {
    const bool object = f.no_unique_address && f.type.type && f.type.type->kind == TypeKind::Record;
    return object && holds_nothing(all, *f.type.type->record);
}

bool is_nothing(Records& all, const Field& f) { return f.is_bitfield ? f.bit_width == 0 : has_no_size(all, f); }

// std::is_empty never holds for a union, and still one without data takes no room. The traits must be known.
bool holds_nothing(Records& all, const Record& r) {
    if (r.tag != Tag::Union) return all.traits(r)->empty;
    for (const Field& f : r.fields)
        if (!is_nothing(all, f)) return false;
    return true;
}
} // namespace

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
    if (!r.bases.empty()) return unsupported("traits of classes with bases");
    for (const Function* m : r.methods)
        if (m->is_virtual) return unsupported("traits of classes with virtual functions");
    const bool is_union = r.tag == Tag::Union;
    RecordTraits t;

    std::vector<Piece> parts;
    for (const Base& b : r.bases) {
        const Result<RecordTraits>& base = traits(*b.record);
        if (!base) return base.error();
        parts.push_back(Piece{&*base, nullptr});
    }
    for (const Field& f : r.fields) {
        if (!f.type.type) return invalid("a field of '" + r.name + "' has no type");
        const Record* record = record_of(f.type);
        const RecordTraits* traits_of_field = nullptr;
        if (record) {
            const Result<RecordTraits>& field = traits(*record);
            if (!field) return field.error();
            traits_of_field = &*field;
        }
        if (is_member(f)) parts.push_back(Piece{traits_of_field, &f});
    }

    // ---- Virtual functions
    bool virtual_dtor = false;
    bool has_virtual_base = false;
    for (const Function* m : r.methods) {
        t.polymorphic |= m->is_virtual;
        virtual_dtor |= m->is_virtual && m->kind == FunctionKind::Destructor;
    }
    for (size_t i = 0; i < r.bases.size(); ++i) {
        t.polymorphic |= parts[i].traits->polymorphic;
        // A dynamic base that is not polymorphic has virtual bases itself.
        t.dynamic |= parts[i].traits->dynamic || r.bases[i].is_virtual;
        has_virtual_base |= r.bases[i].is_virtual;
    }
    t.dynamic |= t.polymorphic;
    t.abstract = is_abstract(r);

    // ---- Special members: [class.default.ctor], [class.copy.ctor], [class.copy.assign], [class.dtor]
    bool all_const = is_union, any_member = false, any_initializer = false;
    for (const Piece& p : parts) {
        if (!p.field) continue;
        any_member = true;
        all_const &= is_const(p.field->type);
        any_initializer |= p.field->has_initializer;
    }
    const bool plain = !t.polymorphic && !has_virtual_base; // of this class; its bases answer for themselves
    const bool all_const_works = facts_.const_union == ConstUnion::Always ||
                                 (any_initializer && facts_.const_union == ConstUnion::WithInitializer);
    bool construct = !(all_const && any_member) || all_const_works, copy = true, move = true, assign = true;
    bool move_assign = true, destroy = true;
    bool trivial_construct = plain && !any_initializer, trivial_copy = plain, trivial_move = plain;
    bool trivial_assign = plain, trivial_move_assign = plain, trivial_destroy = !virtual_dtor;
    bool quiet_move = plain, quiet_move_assign = plain; // whether a move of this class would need code if it had one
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
            if (constant && !initialized && !is_union) construct = false;
            continue;
        }
        const RecordTraits& s = *p.traits;
        // An object that is const can only be copied from, and never assigned to.
        const Member& moved = constant ? s.copy_ctor : for_rvalue(s.move_ctor, s.copy_ctor);
        const Member& move_assigned = for_rvalue(s.move_assign, s.copy_assign);
        // A union does not know which member lives, so it can only do what needs no code ([class.union]).
        const auto works = [is_union](const Member& m) { return usable(m) && (!is_union || m.trivial); };
        if (!initialized) construct &= is_union && any_initializer ? true : works(s.default_ctor);
        if (constant && !initialized && !is_union) construct &= !s.default_ctor.trivial;
        copy &= works(s.copy_ctor);
        move &= works(moved);
        assign &= works(s.copy_assign) && !constant;
        move_assign &= works(move_assigned) && !constant;
        destroy &= works(s.dtor);
        if (!usable(s.dtor)) construct = copy = move = false;
        trivial_construct &= s.default_ctor.trivial;
        trivial_copy &= s.copy_ctor.trivial;
        trivial_move &= moved.trivial;
        trivial_assign &= s.copy_assign.trivial;
        trivial_move_assign &= move_assigned.trivial;
        trivial_destroy &= s.dtor.trivial;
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
    t.empty = !is_union && !t.dynamic;
    bool same_access = true;
    const Field* first = nullptr;
    for (size_t i = 0; i < r.bases.size(); ++i) t.empty &= parts[i].traits->empty;
    for (const Field& f : r.fields) {
        if (!is_nothing(*this, f)) t.empty = false;
        if (!is_member(f)) continue;
        if (!first) first = &f;
        same_access &= f.access == first->access;
    }

    // [class.prop]: only one class of the hierarchy has fields, no base appears twice, and no base has the type of
    // something that shares its address with the first field.
    unsigned with_fields = r.fields.empty() ? 0 : 1;
    std::set<const Record*> bases;
    bool repeated = false;
    for (const Base& b : r.bases) {
        with_fields += has_fields(*b.record);
        repeated |= !collect_bases(*b.record, bases);
    }
    t.standard_layout = !t.dynamic && same_access && with_fields <= 1 && !repeated && !starts_with(r, bases);
    for (const Piece& p : parts) {
        if (p.traits) t.standard_layout &= p.traits->standard_layout;
        if (p.field && is_reference(p.field->type)) t.standard_layout = false;
    }

    const auto trivial_or_missing = [](const Member& m) { return !usable(m) || m.trivial; };
    if (facts_.copyable_ignores_deleted) {
        t.trivially_copyable = trivial_or_missing(t.copy_ctor) && trivial_or_missing(t.move_ctor) &&
                               trivial_or_missing(t.copy_assign) && trivial_or_missing(t.move_assign) &&
                               usable(t.dtor) && t.dtor.trivial &&
                               (usable(t.copy_ctor) || usable(t.move_ctor) || usable(t.copy_assign) || usable(t.move_assign));
    } else {
        // Every operation the class declares or would get, deleted or not, must need no code.
        const bool every = implicit_move || facts_.unusable_copies_count;
        const bool has_move = declared(r.move_ctor) || every, has_move_assign = declared(r.move_assign) || every;
        t.trivially_copyable = t.copy_ctor.trivial && t.copy_assign.trivial && t.dtor.trivial &&
                               (t.move_ctor.trivial || !has_move) && (t.move_assign.trivial || !has_move_assign);
    }

    // ---- Plain data, in the sense of the binary interface
    bool public_fields = true, pod_parts = true, overlapping = false;
    for (const Piece& p : parts) {
        if (!p.field) continue;
        public_fields &= p.field->access == Access::Public;
        overlapping |= p.field->no_unique_address;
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
        t.abi_pod = t.standard_layout && t.trivially_copyable && usable(t.default_ctor) && t.default_ctor.trivial;
    } else {
        // Itanium C++ ABI 1.1, "POD for the purpose of layout": the C++03 rule, which each compiler carried over to the
        // later language in its own way.
        const auto keeps = [](Special s, bool defaulted_is_fine) {
            return s == Special::Implicit || (s != Special::UserProvided && defaulted_is_fine);
        };
        t.abi_pod = public_fields && pod_parts && !overlapping && r.bases.empty() && !t.polymorphic &&
                    !r.has_other_ctors && keeps(r.default_ctor, facts_.pod_allows_defaulted_ctors) &&
                    keeps(r.copy_ctor, facts_.pod_allows_defaulted_ctors) &&
                    keeps(r.move_ctor, facts_.pod_allows_defaulted_ctors) &&
                    keeps(r.copy_assign, facts_.pod_allows_defaulted_members) &&
                    keeps(r.dtor, facts_.pod_allows_defaulted_members) &&
                    (keeps(r.move_assign, facts_.pod_allows_defaulted_members) || facts_.pod_allows_user_move_assign) &&
                    (!any_initializer || facts_.pod_allows_field_initializers);
    }

    // ---- Calls
    if (r.trivial_abi) {
        t.trivial_for_calls = true;
    } else if (facts_.cxx_abi == CxxAbi::Microsoft) {
        // Observed: a trivial copy constructor is what counts. A destructor only matters to classes that do not fit the
        // registers of one argument.
        t.trivial_for_calls = usable(t.copy_ctor) && t.copy_ctor.trivial;
        if (t.trivial_for_calls && !(usable(t.dtor) && t.dtor.trivial)) {
            const Result<RecordLayout>& l = layout(r);
            if (!l) return l.error();
            t.trivial_for_calls = l->size <= facts_.max_register_class;
        }
    } else {
        // Itanium C++ ABI 1.1, "non-trivial for the purposes of calls".
        const bool quiet = facts_.unusable_copies_count
                               ? t.copy_ctor.trivial && t.move_ctor.trivial && t.dtor.trivial
                               : trivial_or_missing(t.copy_ctor) && trivial_or_missing(t.move_ctor) && trivial_or_missing(t.dtor);
        t.trivial_for_calls = quiet && (usable(t.copy_ctor) || usable(t.move_ctor));
    }
    return t;
}

Result<RecordTraits> record_traits(const Abi& abi, const Record& record) { return Records(abi).traits(record); }

} // namespace linkrule
