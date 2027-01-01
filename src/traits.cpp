// Class traits, worked out from the declared special members, the bases and the fields.
#include "evidence.hpp"
#include "overriders.hpp"

#include <algorithm>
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

bool declared(Special s) { return s != Special::Implicit; }

bool is_move(CopyFunction::Takes t) { return t == CopyFunction::MovedRef || t == CopyFunction::ConstMovedRef; }

// Whether any copy (or move) of the class is written by hand, declared in another way or not at all.
Special written(Special usual, const std::vector<CopyFunction>& more, bool moves) {
    for (const CopyFunction& f : more)
        if (!f.is_template && is_move(f.takes) == moves && usual != Special::UserProvided) usual = f.written;
    return usual;
}
Special written_copy_ctor(const Record& r) { return written(r.copy_ctor, r.more_copy_ctors, false); }
Special written_move_ctor(const Record& r) { return written(r.move_ctor, r.more_copy_ctors, true); }
Special written_copy_assign(const Record& r) { return written(r.copy_assign, r.more_assigns, false); }
Special written_move_assign(const Record& r) { return written(r.move_assign, r.more_assigns, true); }

// Whether it has a constructor that keeps it from being plain data, apart from hand-written default, copy and move ones.
bool ctors_end_pod(const Record& r, const AbiFacts& facts) {
    // The C++03 idea of plain data, which some compilers kept: then a deleted one counts as well.
    const bool all = facts.cxx_abi == CxxAbi::Itanium && !facts.pod_allows_defaulted_ctors;
    const bool templates = all || facts.deleted_templates_are_ctors;
    bool is_explicit = r.has_explicit_ctor || r.copy_ctor_explicit || r.move_ctor_explicit;
    for (const CopyFunction& f : r.more_copy_ctors) is_explicit |= f.is_explicit;
    bool any = is_explicit && facts.explicit_ctors_end_pod;
    if (r.has_other_ctors)
        any |= all || r.other_ctors == OtherCtors::Written || (templates && r.other_ctors == OtherCtors::DeletedTemplates);
    for (const CopyFunction& f : r.more_copy_ctors) any |= f.is_template && (templates || f.written != Special::Deleted);
    return any;
}

unsigned quals_of(CopyFunction::Takes t) {
    switch (t) {
    case CopyFunction::ConstRef: case CopyFunction::ConstMovedRef: return QualConst;
    case CopyFunction::VolatileRef: return QualVolatile;
    case CopyFunction::ConstVolatileRef: return QualConst | QualVolatile;
    default: return QualNone;
    }
}

bool is_moved(CopySource s) {
    return s == CopySource::MovedConst || s == CopySource::Moved || s == CopySource::MovedConstVolatile || s == CopySource::MovedVolatile;
}
unsigned quals_of(CopySource s) {
    switch (s) {
    case CopySource::Object: case CopySource::Moved: return QualNone;
    case CopySource::Const: case CopySource::MovedConst: return QualConst;
    case CopySource::Volatile: case CopySource::MovedVolatile: return QualVolatile;
    default: return QualConst | QualVolatile;
    }
}
CopySource source_with(unsigned quals, bool moved) {
    if (quals & QualVolatile)
        return quals & QualConst ? (moved ? CopySource::MovedConstVolatile : CopySource::ConstVolatile) : moved ? CopySource::MovedVolatile : CopySource::Volatile;
    return quals & QualConst ? (moved ? CopySource::MovedConst : CopySource::Const) : moved ? CopySource::Moved : CopySource::Object;
}

// Whether a reference binds to it ([dcl.init.ref]): no qualifier may get lost, and only `const T&` takes what is moved from as well.
bool takes(CopyFunction::Takes t, CopySource from) {
    if (t == CopyFunction::Value) return true;
    if (quals_of(from) & ~quals_of(t)) return false;
    return is_moved(from) ? is_move(t) || t == CopyFunction::ConstRef : !is_move(t);
}

// [over.match.best] for two functions that both accept the source.
bool is_better(const CopyFunctions::Candidate& a, const CopyFunctions::Candidate& b) {
    const auto closer = [](CopyFunction::Takes x, CopyFunction::Takes y) {
        if (x == CopyFunction::Value || y == CopyFunction::Value) return false;
        if (is_move(x) != is_move(y)) return is_move(x);
        return quals_of(x) != quals_of(y) && (quals_of(x) & quals_of(y)) == quals_of(x);
    };
    return closer(a.takes, b.takes) || (!closer(b.takes, a.takes) && b.is_template && !a.is_template);
}

// Of a field: const and volatile, which an array has from its elements.
unsigned quals_of(QualType type) {
    unsigned quals = type.quals;
    for (; type.type->kind == TypeKind::Array; quals |= type.quals) type = type.type->element;
    return quals & (QualConst | QualVolatile);
}
bool is_const(QualType type) { return (quals_of(type) & QualConst) != 0; }

// Unnamed bit-fields are not members: they are never initialized or copied.
bool is_member(const Field& f) { return !(f.is_bitfield && f.name.empty()); }

// Every virtual function of every subobject must have one final overrider. Returns false if one has not; `abstract` is set
// when one of them is pure.
bool find_final_overriders(const Record& r, bool compare_classes, bool& abstract) {
    const Subobjects all(r);
    for (size_t s = 0; s < all.nodes.size(); ++s)
        for (const Function* f : all.nodes[s].record->methods) {
            if (!f->is_virtual) continue;
            if (f->kind == FunctionKind::Destructor) { // every class has one, so it is always the outermost
                if (s == 0) abstract |= f->is_pure;
                continue;
            }
            if (all.overrides(s, *f)) continue; // decided where the function comes from
            const std::vector<Overrider> last = final_overriders(all, s, *f, compare_classes);
            for (const Overrider& o : last) abstract |= o.function->is_pure;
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
    const bool arrays_count = all.facts().overlapping_arrays_are_nothing && all.overlaps(f);
    const Record* record = arrays_count ? record_of(f.type) : all.overlapping_class(f);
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

// Whether `user` may call a function of `r`: from inside `r` or a friend it may ([class.access.nest], [class.local], [class.friend]).
bool within_reach(const Record& r, Access access, const Record& user, bool is_base) {
    if (access == Access::Public || (access == Access::Protected && is_base)) return true;
    const auto lets_in = [&r](const Record* c) { return c == &r || std::find(r.friends.begin(), r.friends.end(), c) != r.friends.end(); };
    if (lets_in(&user)) return true;
    for (const Scope* s = user.scope; s;) {
        const Scope* above = nullptr;
        if (s->kind == ScopeKind::Record && s->record) {
            if (lets_in(s->record)) return true;
            above = s->record->scope;
        }
        if (s->kind == ScopeKind::Function && s->function) above = s->function->scope;
        s = above ? above : s->parent;
    }
    return false;
}

// A union without anonymous members.
bool holds_only_named(const Record& r) {
    for (const Field& f : r.fields)
        if (f.name.empty() && !f.is_bitfield) return false;
    return r.tag == Tag::Union;
}

struct Piece {
    const RecordTraits* traits; // null for a type that is not a class
    const Field* field;         // null for a base
    enum Kind { Own, DirectVirtual, IndirectVirtual } kind;
    const Records::Copies* copies; // null for a type that is not a class
    const Record* record;          // null for a type that is not a class

    // What a function of this part is for the class around it, `user`.
    RecordTraits::Member seen_by(const Record& user, RecordTraits::Member m, Access access) const {
        if (m.state == RecordTraits::Member::Usable && !within_reach(*record, access, user, !field)) m.state = RecordTraits::Member::Deleted;
        return m;
    }
};
} // namespace

bool same_function(const Function& a, const Function& b) {
    if (a.kind == FunctionKind::Destructor || b.kind == FunctionKind::Destructor) return a.kind == b.kind;
    if (a.kind != b.kind || a.op != b.op || a.name != b.name) return false;
    if (a.kind == FunctionKind::Conversion && !same_type(a.type->result, b.type->result)) return false;
    // `__restrict` behind the parameters belongs to the definition alone: one without it overrides one with it. `__unaligned` does not.
    return same_parameters(*a.type, *b.type) && !((a.type->this_quals ^ b.type->this_quals) & ~unsigned(QualRestrict)) && a.type->ref_qual == b.type->ref_qual;
}

bool has_virtual_dtor(const Record& r) {
    for (const Function* m : r.methods)
        if (m->is_virtual && m->kind == FunctionKind::Destructor) return true;
    for (const Base& b : r.bases)
        if (has_virtual_dtor(*b.record)) return true;
    return false;
}

QualType element_of(QualType type) {
    while (type.type && type.type->kind == TypeKind::Array) type = type.type->element;
    return type;
}

bool holds_empty_array(const Record& r, bool unsized) {
    for (const Base& b : r.bases)
        if (holds_empty_array(*b.record, unsized)) return true;
    for (const Field& f : r.fields) {
        for (QualType t = f.type; t.type && t.type->kind == TypeKind::Array; t = t.type->element)
            if (!t.type->count && (t.type->unsized || !unsized)) return true;
        const Record* part = record_of(f.type);
        if (part && holds_empty_array(*part, unsized)) return true;
    }
    return false;
}

bool is_std(const Scope* s) { return s && s->kind == ScopeKind::Namespace && !s->parent && s->name == "std"; }

const Record* record_of(QualType type) {
    type = element_of(type);
    return type.type && type.type->kind == TypeKind::Record ? type.type->record : nullptr;
}

bool CopyFunctions::accepts(const Candidate& c, CopySource from, bool passes) const {
    return takes(c.takes, from) && (c.takes != CopyFunction::Value || arguments[static_cast<int>(from)].taken) && !(passes && c.is_explicit);
}

const CopyFunctions::Candidate* CopyFunctions::chosen(CopySource from, bool passes) const {
    for (const Candidate& c : candidates) {
        bool best = accepts(c, from, passes);
        for (const Candidate& other : candidates)
            best &= &other == &c || !accepts(other, from, passes) || is_better(c, other);
        if (best) return &c;
    }
    return nullptr;
}

Member CopyFunctions::used(CopySource from, bool passes) const {
    if (const Candidate* c = chosen(from, passes)) return c->member;
    Member none = member(Member::Absent, false);
    for (const Candidate& c : candidates)
        if (accepts(c, from, passes)) none = member(Member::Deleted, none.trivial || c.member.trivial); // seen in Clang 20
    return none;
}

Access CopyFunctions::access(CopySource from, bool passes) const {
    const Candidate* c = chosen(from, passes);
    return c ? c->access : Access::Public;
}

bool CopyFunctions::takes_const() const {
    for (const Candidate& c : candidates)
        if (!c.is_template && !is_move(c.takes) && (c.takes == CopyFunction::Value || quals_of(c.takes) & QualConst)) return true;
    return false;
}

bool CopyFunctions::may_run_code() const {
    for (const Candidate& c : candidates)
        if (usable(c.member) && !c.member.trivial) return true;
    return false;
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
        if (!b.is_virtual) parts.push_back(Piece{&*traits(*b.record), nullptr, Piece::Own, &copies(*b.record), b.record});
    for (const Record* v : virtual_bases) {
        bool direct = false;
        for (const Base& b : r.bases) direct |= b.record == v && b.is_virtual;
        parts.push_back(Piece{&*traits(*v), nullptr, direct ? Piece::DirectVirtual : Piece::IndirectVirtual, &copies(*v), v});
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
            if (facts_.msvc_overlapping_fields && overlapping_class(f) && holds_nothing(*this, *record)) {
                // Its size is not always zero then, nor is the class around it always empty.
                const Result<ClassLayout>& inner = layout(*record);
                if (!inner) return inner.error();
                if (has_overlapping_fields(*record) || inner->nv_size)
                    return unsupported("an empty [[msvc::no_unique_address]] field of a class made of several empty ones");
            }
            if (facts_.aligned_empty_fields_unknown && f.no_unique_address && f.align && field->empty)
                return unsupported("an empty [[no_unique_address]] field with alignas, by GCC 9");
            traits_of_field = &*field;
        }
        if (is_member(f)) parts.push_back(Piece{traits_of_field, &f, Piece::Own, record ? &copies(*record) : nullptr, record});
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
    bool destroy = true, trivial_construct = plain && !any_initializer, trivial_destroy = !has_virtual_dtor(r);
    bool const_class = false;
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
    // A union does not know which member lives, so it can only do what needs no code ([class.union]).
    const auto works = [is_union](const Member& m) { return usable(m) && (!is_union || m.trivial); };
    bool parts_destroyed = true; // which a constructor needs, too
    for (const Piece& p : parts) {
        const bool initialized = p.field && p.field->has_initializer;
        const bool constant = p.field && is_const(p.field->type);
        if (p.field && is_reference(p.field->type)) construct &= initialized;
        if (!p.traits) {
            if (constant && !initialized && const_needs_initializer(any_initializer)) construct = false;
            continue;
        }
        const RecordTraits& s = *p.traits;
        const Member default_ctor = p.seen_by(r, s.default_ctor, p.record->default_ctor_access), dtor_of_part = p.seen_by(r, s.dtor, p.record->dtor_access);
        const_class |= constant;
        const bool shared = p.kind != Piece::Own; // a virtual base
        const bool skipped = shared && destroy_leaves;
        if (!initialized && !(shared && construct_leaves)) construct &= is_union && any_initializer ? true : works(default_ctor);
        if (constant && !initialized && const_needs_initializer(any_initializer))
            construct &= can_be_const(*record_of(p.field->type), facts_);
        destroy &= works(dtor_of_part) || skipped;
        parts_destroyed &= usable(dtor_of_part) || skipped;
        trivial_construct &= s.default_ctor.trivial;
        // Microsoft's compiler asks only the direct bases here, and an abstract one may have skipped its virtual bases.
        trivial_destroy &= s.dtor.trivial || (microsoft && (skipped || p.kind == Piece::IndirectVirtual));
    }
    construct &= parts_destroyed;
    const auto settle = [](Special written, bool possible, bool trivial) {
        if (written == Special::Deleted || (!possible && written != Special::UserProvided))
            return member(Member::Deleted, trivial && written != Special::UserProvided);
        return member(Member::Usable, trivial && written != Special::UserProvided);
    };

    // ---- Copies and moves. One that nobody wrote uses the function that is chosen for each part.
    bool nested_too_deep = false; // for the rule about anonymous members, which was only found for a union directly in a class
    bool unclear_assign = false;  // of a class with an anonymous member that cannot be assigned
    bool qualified_assign = false; // a field that only an assignment of its own kind could reach
    bool template_constructs = false, template_assigns = false; // one that nobody wrote uses a template for a part
    const auto made = [&](Special written, CopySource from, bool assigns, bool leaves) {
        const bool moves = from == CopySource::Moved;
        bool possible = assigns || parts_destroyed, trivial = plain;
        for (const Piece& p : parts) {
            const unsigned quals = p.field ? quals_of(p.field->type) : 0u;
            qualified_assign |= assigns && p.traits && quals && p.record->has_qualified_assign;
            if (assigns && ((quals & QualConst) || (p.traits && quals) || (p.field && is_reference(p.field->type)))) possible = false;
            if (p.field && p.field->type.type->kind == TypeKind::RValueRef && !moves) possible = false;
            if (!p.traits) continue;
            // The part has its own qualifiers and those of the object.
            const CopySource source = source_with(quals_of(from) | (assigns ? quals & QualVolatile : quals), moves);
            const CopyFunctions& own = assigns ? p.copies->assigns : p.copies->ctors;
            const CopyFunctions::Candidate* const chosen = own.chosen(source);
            (assigns ? template_assigns : template_constructs) |= chosen && chosen->is_template;
            const bool anonymous = p.field && p.field->name.empty();
            // Of an anonymous union Clang and GCC ask each member, as if it stood in this class, and find what lost the union its move.
            const bool looks_inside = anonymous && moves && own.lost_move && facts_.anonymous_members_are_own;
            nested_too_deep |= looks_inside && facts_.nested_anonymous_unknown && (is_union || !holds_only_named(*p.field->type.type->record));
            const Member used = looks_inside ? member(Member::Deleted, false) : p.seen_by(r, own.used(source), own.access(source));
            unclear_assign |= assigns && facts_.anonymous_assigns_unknown && anonymous && !works(used);
            // Assignment leaves indirect virtual bases to the direct bases.
            if (!assigns || p.kind != Piece::IndirectVirtual) possible &= works(used) || (p.kind != Piece::Own && leaves);
            trivial &= used.trivial;
        }
        return settle(written, possible, trivial);
    };
    const bool user_move = declared(written_move_ctor(r)) || declared(written_move_assign(r));
    const bool user_copy = declared(written_copy_ctor(r)) || declared(written_copy_assign(r));
    const bool implicit_move = !user_copy && !user_move && !declared(r.dtor);
    const auto functions = [&](bool assigns) {
        const Special usual_copy = assigns ? r.copy_assign : r.copy_ctor, usual_move = assigns ? r.move_assign : r.move_ctor;
        const std::vector<CopyFunction>& more = assigns ? r.more_assigns : r.more_copy_ctors;
        const bool copies_leave = !assigns && copy_leaves, moves_leave = !assigns && move_leaves;
        CopyFunctions all;
        const Access copy_access = assigns ? r.copy_assign_access : r.copy_ctor_access, move_access = assigns ? r.move_assign_access : r.move_ctor_access;
        const auto add = [&](CopyFunction::Takes takes, bool is_template, const Member& m, Access access = Access::Public, bool is_explicit = false) {
            all.candidates.push_back(CopyFunctions::Candidate{takes, is_template, m, access, is_explicit});
        };
        if (declared(usual_copy)) {
            add(CopyFunction::ConstRef, false, made(usual_copy, CopySource::Const, assigns, copies_leave), copy_access, !assigns && r.copy_ctor_explicit);
        } else if (!declared(written(usual_copy, more, false))) {
            // It takes `T&` if a part can only be copied from that ([class.copy.ctor] 7, [class.copy.assign] 2).
            bool from_const = true;
            for (const Piece& p : parts) {
                if (!p.traits || (assigns && p.kind == Piece::IndirectVirtual)) continue;
                from_const &= (assigns ? p.copies->assigns : p.copies->ctors).takes_const();
            }
            Member m = made(usual_copy, from_const ? CopySource::Const : CopySource::Object, assigns, copies_leave);
            if (user_move) m.state = Member::Deleted;
            if (!from_const && facts_.other_copies_need_code) m.trivial = false;
            add(from_const ? CopyFunction::ConstRef : CopyFunction::Ref, false, m);
        }
        bool ignored_is_quiet = true;
        if (declared(usual_move) || implicit_move) {
            const Member m = made(usual_move, CopySource::Moved, assigns, moves_leave);
            // A defaulted move that would be deleted is ignored by overload resolution (CWG1402).
            if (usable(m) || usual_move == Special::Deleted) add(CopyFunction::MovedRef, false, m, move_access, !assigns && r.move_ctor_explicit);
            else ignored_is_quiet = m.trivial, all.lost_move = !m.trivial;
        }
        for (const CopyFunction& f : more) {
            const CopySource from = is_move(f.takes)                        ? CopySource::Moved
                                    : quals_of(f.takes) & QualConst ? CopySource::Const
                                                                            : CopySource::Object;
            Member m = made(f.written, from, assigns, is_move(f.takes) ? moves_leave : copies_leave);
            const bool unusual = f.takes == CopyFunction::Value || f.takes == CopyFunction::ConstMovedRef;
            const bool other = !is_move(f.takes) && quals_of(f.takes) != QualConst;
            if (f.is_template || (unusual && facts_.unusual_copies_need_code) || (other && facts_.other_copies_need_code)) m.trivial = false;
            add(f.takes, f.is_template, m, f.access, f.is_explicit);
        }
        // Whether they need code.
        if (facts_.unusable_copies_count) { // a class has code for copies if one is written by hand, in it or in a part
            all.quiet_copies = plain && written(usual_copy, more, false) != Special::UserProvided;
            all.quiet_moves = plain && written(usual_move, more, true) != Special::UserProvided;
            for (const Piece& p : parts)
                if (p.traits) {
                    all.quiet_copies &= (assigns ? p.copies->assigns : p.copies->ctors).quiet_copies;
                    all.quiet_moves &= (assigns ? p.copies->assigns : p.copies->ctors).quiet_moves;
                }
        } else if (!facts_.copyable_ignores_deleted) {
            all.quiet_moves = ignored_is_quiet;
        }
        for (CopyFunctions::Candidate& c : all.candidates) {
            if (c.is_template) continue;
            const bool moves = is_move(c.takes);
            bool& quiet = moves ? all.quiet_moves : all.quiet_copies;
            if (facts_.unusable_copies_count) c.member.trivial &= quiet;
            else if (usable(c.member) || !facts_.copyable_ignores_deleted) quiet &= c.member.trivial;
            (moves ? all.can_move : all.can_copy) |= usable(c.member);
            all.has_quiet_copy |= !moves && usable(c.member) && c.member.trivial;
            all.others_run_code |= !moves && c.takes != CopyFunction::ConstRef && facts_.other_copies_need_code && (usable(c.member) || facts_.calls_ignore_moves);
        }
        return all;
    };
    Copies& copies = copies_[&r];
    copies.ctors = functions(false);
    copies.assigns = functions(true);
    for (CopySource from : {CopySource::Const, CopySource::Object, CopySource::MovedConst, CopySource::Moved, CopySource::ConstVolatile,
                            CopySource::Volatile, CopySource::MovedConstVolatile, CopySource::MovedVolatile}) {
        const Member ctor = copies.ctors.used(from, true); // an argument
        CopyFunctions::Argument& argument = copies.assigns.arguments[static_cast<int>(from)];
        argument.taken = ctor.state != Member::Absent || !facts_.assigned_values_ask_ctors;
        argument.made = usable(ctor) && copies.ctors.access(from, true) == Access::Public;
        if (facts_.assigned_values_are_destroyed) argument.made &= usable(settle(r.dtor, destroy, false)) && r.dtor_access == Access::Public;
    }
    if (qualified_assign) return unsupported("a const or volatile field of a class with an assignment that is itself const or volatile");
    if (unclear_assign) return unsupported("a class around an anonymous member that cannot be assigned, by Clang before 8");
    if (nested_too_deep)
        return unsupported("this compiler's answers about moving a class depend on how deep its anonymous unions and structs are nested");
    const auto quiet_for_cl = [&](Special written) {
        bool quiet = plain && written != Special::Deleted && written != Special::UserProvided;
        for (const Piece& p : parts) {
            quiet &= !p.field || p.field->type.type->kind != TypeKind::RValueRef;
            const unsigned quals = p.traits && p.field ? quals_of(p.field->type) : 0u;
            quiet &= !(quals & QualConst) || p.copies->ctors.takes_const();
            quiet &= !(quals & QualVolatile); // only a function written by hand takes that
            quiet &= !p.traits || (p.copies->ctors.part_is_quiet && within_reach(*p.record, p.copies->ctors.part_access, r, !p.field));
        }
        return quiet;
    };
    Special last = declared(r.copy_ctor) ? r.copy_ctor : user_move ? Special::Deleted : Special::Implicit, from_const = last;
    const auto distance = [](unsigned quals) { return (quals & QualConst ? 0 : 2) + (quals & QualVolatile ? 1 : 0); }; // from a const object
    int nearest = 4;
    if (declared(r.copy_ctor)) nearest = 0, copies.ctors.part_access = r.copy_ctor_access;
    for (const CopyFunction& f : r.more_copy_ctors) {
        if (f.is_template || is_move(f.takes)) continue;
        if (!declared(r.copy_ctor) || !f.before_usual) last = f.written;
        const int from_here = distance(quals_of(f.takes));
        if (from_here < nearest) nearest = from_here, from_const = f.written, copies.ctors.part_access = f.access;
    }
    copies.ctors.part_is_quiet = quiet_for_cl(from_const);
    copies.ctors.last_is_quiet = quiet_for_cl(last);

    if (declared(r.default_ctor) || (!declared(r.copy_ctor) && !declared(r.move_ctor) && !r.has_other_ctors && r.more_copy_ctors.empty()))
        t.default_ctor = settle(r.default_ctor, construct, trivial_construct);
    t.dtor = settle(r.dtor, destroy, trivial_destroy);
    const auto seen = [&](const CopyFunctions& all, Member& copy, Member& move) {
        const CopyFunctions::Candidate* const from_const = all.chosen(CopySource::Const);
        const CopyFunctions::Candidate* const from_moved = all.chosen(CopySource::Moved);
        const bool made = all.arguments[static_cast<int>(CopySource::Const)].made, moved = all.arguments[static_cast<int>(CopySource::Moved)].made;
        copy = all.used(CopySource::Const);
        if (from_const && from_const->takes == CopyFunction::Value && !made) copy.state = Member::Deleted;
        if (copy.state == Member::Absent) copy.state = Member::Deleted;
        move = all.used(CopySource::Moved);
        const bool by_value = from_moved && from_moved->takes == CopyFunction::Value;
        if (by_value && !moved) move.state = Member::Deleted;
        if (from_const && from_const == from_moved && !(by_value && made != moved)) move = member(Member::Absent, all.quiet_moves);
        else if (move.state == Member::Absent) move.state = Member::Deleted; // it cannot even be copied from
    };
    seen(copies.ctors, t.copy_ctor, t.move_ctor);
    seen(copies.assigns, t.copy_assign, t.move_assign);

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

    t.trivially_copyable = copies.ctors.quiet_copies && copies.ctors.quiet_moves && copies.assigns.quiet_copies &&
                           copies.assigns.quiet_moves && t.dtor.trivial;
    if (facts_.template_copies_seen_late && ((template_constructs && copies.ctors.quiet_copies && copies.ctors.quiet_moves) ||
                                             (template_assigns && t.trivially_copyable)))
        return unsupported("this compiler's answers about a class whose parts are copied by a template change once something copies it");
    if (facts_.copyable_ignores_deleted)
        t.trivially_copyable &= usable(t.dtor) && (copies.ctors.can_copy || copies.ctors.can_move || copies.assigns.can_copy ||
                                                   copies.assigns.can_move);
    else if (const_class && implicit_move && facts_.const_members_move_by_code)
        t.trivially_copyable = false;

    // ---- Plain data, in the sense of the binary interface
    bool public_fields = true;
    for (const Field& f : r.fields)
        if (is_member(f) || facts_.pod_asks_access_of_unnamed_bitfields) public_fields &= f.access == Access::Public;
    bool pod_parts = true, overlapping = false;
    for (const Piece& p : parts) {
        if (!p.field) continue;
        overlapping |= overlaps(*p.field);
        pod_parts &= !is_reference(p.field->type) && (!p.traits || p.traits->abi_pod) &&
                     (facts_.pod_allows_atomics || element_of(p.field->type).type->kind != TypeKind::Atomic);
    }
    if (facts_.cxx_abi == CxxAbi::Microsoft) {
        // Observed, and the same as Clang's isTrivialForMSVC: a C++14 aggregate without bases that assigns and destroys
        // trivially.
        t.abi_pod = public_fields && r.bases.empty() && !t.polymorphic && copies.assigns.can_copy &&
                    copies.assigns.quiet_copies && t.dtor.trivial && !ctors_end_pod(r, facts_) &&
                    r.default_ctor != Special::UserProvided && written_copy_ctor(r) != Special::UserProvided &&
                    written_move_ctor(r) != Special::UserProvided;
    } else if (facts_.pod_is_cxx11) {
        t.abi_pod = !t.dynamic && was_standard_layout(*this, r) && t.trivially_copyable &&
                    t.default_ctor.trivial && // even if it is deleted
                    t.default_ctor.state != RecordTraits::Member::Absent;
        if (r.align && facts_.pod_forbids_alignas_with_members)
            t.abi_pod &= !declared(r.default_ctor) && !declared(written_copy_ctor(r)) && !declared(written_copy_assign(r)) &&
                         !declared(r.dtor);
    } else {
        // Itanium C++ ABI 1.1, "POD for the purpose of layout": the C++03 rule, which each compiler carried over to the
        // later language in its own way.
        const auto keeps = [](Special s, bool defaulted_is_fine) {
            return s == Special::Implicit || (s != Special::UserProvided && defaulted_is_fine);
        };
        t.abi_pod = public_fields && pod_parts && (!overlapping || facts_.pod_allows_overlapping_fields) &&
                    r.bases.empty() && !t.polymorphic && !ctors_end_pod(r, facts_) &&
                    keeps(r.default_ctor, facts_.pod_allows_defaulted_ctors) &&
                    keeps(written_copy_ctor(r), facts_.pod_allows_defaulted_ctors) &&
                    keeps(written_move_ctor(r), facts_.pod_allows_defaulted_ctors) &&
                    keeps(written_copy_assign(r), facts_.pod_allows_defaulted_members) &&
                    keeps(r.dtor, facts_.pod_allows_defaulted_members) &&
                    (keeps(written_move_assign(r), facts_.pod_allows_defaulted_members) || facts_.pod_allows_user_move_assign) &&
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
    const CopyFunctions& copies = this->copies(r).ctors;
    CallTraits inside; // what the bases and members ask for
    inside.copy = inside.move = inside.dtor = inside.by_value = true;
    bool from_const = false; // what its copy constructor takes
    for (const CopyFunctions::Candidate& c : copies.candidates) from_const |= !c.is_template && c.takes == CopyFunction::ConstRef;
    const auto add = [&](const Record& part, const Field* field) {
        const Result<CallTraits>& c = calls(part);
        if (!c) return false;
        const bool forgotten = part.trivial_abi && part.copies_defined_early;
        const bool copy = c->copy && !(forgotten && written_copy_ctor(part) == Special::UserProvided);
        const bool move = c->move && !(forgotten && written_move_ctor(part) == Special::UserProvided);
        // What the class uses for this part. Without code of its own, or only with some that trivial_abi allows, which no template has.
        // Where nothing takes the part, as when it is volatile, the class's own is deleted, but not one without code: Apple's Clang counts it.
        const auto quiet = [&](CopySource from) {
            const CopyFunctions::Candidate* const used = this->copies(part).ctors.chosen(from);
            if (!used) return false;
            if (used->member.trivial || used->is_template) return used->member.trivial;
            return is_move(used->takes) ? move : copy;
        };
        const unsigned quals = field ? quals_of(field->type) : 0u;
        inside.copy &= quiet(source_with(from_const ? quals | QualConst : quals, false));
        inside.move &= quiet(source_with(quals, true));
        inside.dtor &= c->dtor;
        inside.by_value &= c->by_value;
        return true;
    };
    if (facts_.has_trivial_abi) {
        for (const Base& b : r.bases)
            if (!add(*b.record, nullptr)) return calls(*b.record).error();
        for (const Field& f : r.fields)
            if (const Record* part = record_of(f.type))
                if (!add(*part, &f)) return calls(*part).error();
    }
    // Clang drops the attribute from a class that cannot follow it. Members that were never declared stay free of code even
    // then (seen in Clang 7, 13, 20 and 21).
    const bool asked = r.trivial_abi && facts_.has_trivial_abi;
    const bool can_copy = copies.can_copy, can_move = copies.can_move;
    const bool applies = asked && !t.dynamic && inside.by_value && (can_copy || can_move);
    const auto quiet = [&](bool own, Special s, bool parts) {
        if (own || applies) return true;
        if (s == Special::UserProvided || !facts_.has_trivial_abi || t.dynamic) return false;
        return parts || (asked && s == Special::Implicit);
    };
    CallTraits c;
    c.copy = quiet(copies.quiet_copies, written_copy_ctor(r), inside.copy && !copies.others_run_code);
    c.move = quiet(copies.quiet_moves, written_move_ctor(r), inside.move);
    c.dtor = quiet(t.dtor.trivial, r.dtor, inside.dtor);
    if (facts_.cxx_abi == CxxAbi::Microsoft) {
        // Observed: one trivial copy constructor is enough. A destructor only matters to classes that do not fit the
        // registers of one argument.
        const bool quiet_copy = facts_.last_copy_decides_calls ? copies.last_is_quiet : copies.has_quiet_copy;
        c.by_value = (quiet_copy || (can_copy && c.copy && !facts_.last_copy_decides_calls)) && usable(t.dtor) && c.dtor;
        if (!c.by_value && quiet_copy) {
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
        const bool user_move = declared(written_move_ctor(r)) || declared(written_move_assign(r));
        const bool unwritten = facts_.unwritten_copies_count_as_usable && !declared(written_copy_ctor(r)) && !user_move;
        c.by_value = !needs_code && (can_copy || can_move || unwritten || !facts_.deleted_copies_by_address);
    }
    return c;
}

Result<RecordTraits> record_traits(const Session& session, const Record& r) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::Layout)) return unverified(abi.target, Question::Layout);
    return traits_of(session.records(), r);
}

Result<RecordTraits> traits_of(Records& all, const Record& r) {
    const Result<CallTraits>& calls = all.calls(r);
    if (!calls) return calls.error();
    RecordTraits t = *all.traits(r);
    t.trivial_for_calls = calls->by_value;
    return t;
}

} // namespace linkrule
