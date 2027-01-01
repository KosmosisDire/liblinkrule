#include "verify/generate.hpp"

#include <algorithm>
#include <functional>
#include <string>

#include "src/overriders.hpp"
#include "src/records.hpp" // has_virtual_dtor, record_of
#include "verify/check.hpp"

using namespace linkrule;

namespace verify {

namespace {
Special Record::*const kSpecials[] = {&Record::default_ctor, &Record::copy_ctor,   &Record::move_ctor,
                                      &Record::copy_assign,  &Record::move_assign, &Record::dtor};
const Special kWritten[] = {Special::Defaulted, Special::UserProvided, Special::Deleted};

// Whether `base` is somewhere in the bases of `r`, inherited virtually or not as asked.
bool inherits(const Record& r, const Record* base, bool is_virtual) {
    for (const Base& b : r.bases)
        if ((b.record == base && b.is_virtual == is_virtual) || inherits(*b.record, base, is_virtual)) return true;
    return false;
}

// Microsoft's compiler refuses a direct base that is also inherited the other way (C2584).
bool mixes_virtual(const Record& r) {
    for (const Base& b : r.bases)
        if (inherits(r, b.record, !b.is_virtual)) return true;
    return false;
}
// Microsoft's compiler goes through the direct bases in order and refuses a class (C2250) once neither of two overriders overrides
// the other, although one that overrides both may follow. It compares classes: the same one twice is no second overrider.
bool overriders_meet_too_early(const Record& r) {
    const Subobjects all(r);
    for (const Subobjects::Node& node : all.nodes)
        for (const Function* f : node.record->methods) {
            if (!f->is_virtual || f->kind == FunctionKind::Destructor) continue;
            const size_t origin = static_cast<size_t>(&node - all.nodes.data());
            size_t last = all.nodes.size(); // the overrider so far
            for (const Function* own : r.methods)
                if (same_function(*own, *f)) last = 0;
            if (!last || all.overrides(origin, *f)) continue;
            for (size_t b : all.nodes[0].bases) {
                if (b != origin && !all.contains(b, origin)) continue;
                size_t here = origin; // the overrider in this base; it was accepted, so there is one
                for (size_t n = 0; n < all.nodes.size(); ++n)
                    for (const Function* m : all.nodes[n].record->methods)
                        if ((n == b || all.contains(b, n)) && all.contains(n, origin) && all.contains_class(n, here) && same_function(*m, *f)) here = n;
                if (last == all.nodes.size() || all.contains_class(here, last)) last = here;
                else if (all.nodes[here].record != all.nodes[last].record && !all.contains_class(last, here)) return true;
            }
        }
    return false;
}
// GCC says that such a class can be default constructed, and then does not compile the constructor if that needs code.
bool holds_const_class(const Record& r) {
    for (const Field& f : r.fields)
        if (const Record* record = record_of(f.type))
            if ((f.type.quals & QualConst && !f.has_initializer) || holds_const_class(*record)) return true;
    for (const Base& b : r.bases)
        if (holds_const_class(*b.record)) return true;
    return false;
}

bool inherits_function(const Record& r, const std::string& name) {
    for (const Base& b : r.bases) {
        for (const Function* m : b.record->methods)
            if (m->is_virtual && m->name == name) return true;
        if (inherits_function(*b.record, name)) return true;
    }
    return false;
}
} // namespace

Generator::Generator(Context& context, const Abi& abi, uint64_t seed) : context_(context), abi_(abi), random_(seed) {
    const TypeKind kinds[] = {TypeKind::Bool,   TypeKind::Char,     TypeKind::SChar,     TypeKind::UChar,
                              TypeKind::WChar,  TypeKind::Char16,   TypeKind::Char32,    TypeKind::Short,
                              TypeKind::UShort, TypeKind::Int,      TypeKind::UInt,      TypeKind::Long,
                              TypeKind::ULong,  TypeKind::LongLong, TypeKind::ULongLong, TypeKind::Int128,
                              TypeKind::Float,  TypeKind::Double,   TypeKind::LongDouble, TypeKind::NullPtr};
    for (TypeKind k : kinds)
        if (layout_of(abi, context.scalar(k))) scalars_.push_back(context.scalar(k));
    for (const QualType& t : scalars_) {
        const TypeKind k = t.type->kind;
        if (k != TypeKind::Float && k != TypeKind::Double && k != TypeKind::LongDouble && k != TypeKind::NullPtr)
            integers_.push_back(t);
    }
    scalars_.push_back(context.pointer(context.scalar(TypeKind::Void)));
    FunctionType callback;
    callback.result = context.scalar(TypeKind::Int);
    callback.params.push_back(context.scalar(TypeKind::Double));
    scalars_.push_back(context.pointer(context.function(callback)));
    for (TypeKind k : {TypeKind::UChar, TypeKind::Int, TypeKind::LongLong}) {
        Enum* e = context.new_enum();
        e->name = "E" + std::to_string(enums_.size());
        e->scoped = k == TypeKind::UChar;
        e->underlying = context.scalar(k);
        enums_.push_back(e);
        scalars_.push_back(context.enumeration(e));
        integers_.push_back(context.enumeration(e));
    }
    scalars_.push_back(context.vector(context.scalar(TypeKind::Float), 4));
    scalars_.push_back(context.vector(context.scalar(TypeKind::Double), 4));
}

Record* Generator::start(Tag tag) {
    Record* r = context_.new_record();
    r->name = "R" + std::to_string(names_++);
    r->tag = tag;
    r->complete = true;
    return r;
}

void Generator::add_field(Record& r, QualType type) {
    Field f;
    f.name = "f" + std::to_string(r.fields.size());
    f.type = type;
    r.fields.push_back(f);
}

void Generator::add_base(Record& r, const Record* base, bool is_virtual, Access access) {
    Base b;
    b.record = base;
    b.is_virtual = is_virtual;
    b.access = access;
    r.bases.push_back(b);
}

// One of a few functions with the same signature, so that classes often override each other's. The last is the destructor.
Function* Generator::add_virtual(Record& r, unsigned name) {
    Function* f = context_.new_function();
    FunctionType type;
    type.result = context_.scalar(TypeKind::Void);
    if (name == 4) type.params.push_back(context_.scalar(TypeKind::Int));
    f->type = context_.function(type)->function;
    f->scope = context_.scope_of(&r);
    f->is_virtual = f->is_inline = true;
    if (name == 4) name = 0; // an overload
    if (name == 3) f->kind = FunctionKind::Destructor;
    else f->kind = FunctionKind::Method, f->name = "v" + std::to_string(name);
    r.methods.push_back(f);
    if (name == 3 && r.dtor == Special::Implicit) r.dtor = Special::UserProvided;
    return f;
}

// `result* w()`, which may override one that returns a pointer to a base.
Function* Generator::add_converting(Record& r, const Record* result) {
    Function* f = add_virtual(r, 0);
    f->name = "w";
    FunctionType type = *f->type;
    type.result = context_.pointer(context_.record(result));
    f->type = context_.function(type)->function;
    return f;
}

// What w() may return in a class with these bases.
std::vector<const Record*> Generator::results_for(const Record& r) {
    if (results_.empty()) {
        Record* made[5];
        for (Record*& one : made) one = start(Tag::Struct);
        Record* before = start(Tag::Struct);
        add_base(*made[1], before, false); // at an offset
        add_base(*made[1], made[0], false);
        add_base(*made[2], made[0], true); // in a virtual base
        add_base(*made[3], made[1], false); // nothing new
        add_base(*made[4], before, false);
        add_base(*made[4], made[2], false);
        add_field(*before, context_.scalar(TypeKind::Int));
        finish(before);
        for (Record* one : made) {
            add_field(*one, context_.scalar(TypeKind::Int));
            finish(one);
            results_.push_back(one);
        }
    }
    std::vector<const Record*> all;
    for (const Record* result : results_) {
        std::set<const Record*> bases;
        collect_bases(*result, bases);
        bool fits = true;
        std::set<const Record*> classes;
        collect_bases(r, classes);
        for (const Record* c : classes)
            for (const Function* f : c->methods)
                if (f->name == "w") fits &= bases.count(f->type->result.type->element.type->record) != 0;
        if (fits) all.push_back(result);
    }
    return all;
}

// Everything that a class inherits from `from` and does not override yet.
void Generator::override_rest(Record& r, const Record& from) {
    for (const Base& b : from.bases) {
        for (const Function* f : b.record->methods) {
            bool there = !f->is_virtual || f->kind == FunctionKind::Destructor;
            for (const Function* m : r.methods) there |= same_function(*m, *f);
            if (there) continue;
            if (f->name == "w") {
                add_converting(r, results_for(r)[0]);
                continue;
            }
            Function* own = add_virtual(r, 0);
            own->name = f->name, own->op = f->op;
            own->type = f->type;
            own->is_deleted = f->is_deleted;
        }
        override_rest(r, *b.record);
    }
}

void Generator::finish(Record* r, bool answered) {
    finish(r);
    expected_.push_back(std::make_pair(r, answered));
}

bool Generator::finish(Record* r) {
    // Before C++20 cl up to 19.39 takes some pairs of copies, or of moves, for the same function if one of them is defaulted (C2580), each
    // version others. Every class with such a pair is left out, also those that this cl takes. A template does not count.
    const Target& target = abi_.target;
    if (target.compiler == Compiler::Msvc && target.compiler_major == 19 && target.compiler_minor < 40 && target.cxx_std < 20) {
        const auto beside = [](Special usual, const std::vector<CopyFunction>& more, bool moves) {
            bool defaulted = usual == Special::Defaulted;
            unsigned all = usual != Special::Implicit;
            for (const CopyFunction& f : more) {
                const bool is_move = f.takes == CopyFunction::MovedRef || f.takes == CopyFunction::ConstMovedRef;
                if (!f.is_template && is_move == moves) ++all, defaulted |= f.written == Special::Defaulted;
            }
            return defaulted && all > 1;
        };
        if (beside(r->copy_ctor, r->more_copy_ctors, false) || beside(r->move_ctor, r->more_copy_ctors, true) ||
            beside(r->copy_assign, r->more_assigns, false) || beside(r->move_assign, r->more_assigns, true))
            return leave_out("a defaulted copy or move beside another, by cl before 19.40: it refuses some of them");
    }
    // A destructor that is written overrides a virtual one, and may not be deleted then.
    bool listed = false;
    for (const Function* m : r->methods) listed |= m->kind == FunctionKind::Destructor;
    const bool virtual_dtor = has_virtual_dtor(*r);
    if (virtual_dtor && r->dtor == Special::Deleted && !listed) r->dtor = Special::Implicit;
    if (virtual_dtor && r->dtor != Special::Implicit && !listed) add_virtual(*r, 3);
    // GCC refuses a destructor with a body in a class that ends in `E f[]`, if E has a destructor that is declared ("unknown array size in delete").
    if (target.compiler == Compiler::Gcc && (r->dtor == Special::UserProvided || has_virtual_dtor(*r)))
        for (const Field& f : r->fields) {
            const Record* const element = f.type.type->kind == TypeKind::Array && f.type.type->unsized ? record_of(f.type) : nullptr;
            if (element && (element->dtor != Special::Implicit || !record_traits(abi_, *element)->dtor.trivial))
                return leave_out("a destructor of a class that ends in an array without a size, which GCC refuses");
        }
    if (r->align) { // C++ forbids an alignas that asks for less than the class has without it
        Record without = *r;
        without.align = 0;
        const Result<RecordLayout> natural = record_layout(abi_, without);
        if (natural) r->align = std::max(r->align, static_cast<unsigned>(natural->align));
    }
    Result<RecordTraits> traits = record_traits(abi_, *r);
    if (!traits && traits.error().code == Errc::InvalidInput) {
        // Two classes override a function of a shared virtual base. With an override of its own the class is fine.
        forbid(*r);
        for (unsigned name = 0; name < 3; ++name) {
            const std::string text = "v" + std::to_string(name);
            bool there = false;
            for (const Function* m : r->methods) there |= m->name == text && m->type->params.empty();
            if (!there && inherits_function(*r, text)) add_virtual(*r, name);
        }
        if (!results_.empty()) override_rest(*r, *r);
        traits = record_traits(abi_, *r);
    }
    if (!traits) return decline(traits.error());
    // A constructor or destructor written by the user needs every part to have a usable one. Whether the parts do is what
    // the compiler would decide for the same class with nothing written.
    Record plain = *r;
    for (Special Record::*s : kSpecials) plain.*s = Special::Implicit;
    plain.has_other_ctors = false;
    plain.more_copy_ctors.clear();
    plain.more_assigns.clear();
    // Written ones know that the class is abstract; GCC does not always know it for the others.
    if (traits->abstract && abi_.facts.virtual_bases_of_abstract != AbstractRule::Microsoft) add_virtual(plain, 0)->is_pure = true;
    const Result<RecordTraits> parts = record_traits(abi_, plain);
    // A union's own constructor and destructor may leave its members alone.
    const bool is_union = r->tag == Tag::Union;
    const bool destroy = is_union || parts->dtor.state == RecordTraits::Member::Usable;
    const bool construct = is_union || parts->default_ctor.state == RecordTraits::Member::Usable;
    // Without what C++ forbids the class stays, so that the compiler still says whether the parts really are unusable.
    if (r->default_ctor == Special::UserProvided && !(construct && destroy)) r->default_ctor = Special::Implicit;
    if (r->dtor == Special::UserProvided && !destroy) {
        r->dtor = Special::Implicit;
        r->methods.erase(std::remove_if(r->methods.begin(), r->methods.end(),
                                        [](const Function* m) { return m->kind == FunctionKind::Destructor; }),
                         r->methods.end());
    }
    traits = record_traits(abi_, *r);
    // A deleted destructor cannot override one that is not deleted, nor the other way round.
    for (const Base& b : r->bases)
        if (has_virtual_dtor(*b.record) && record_traits(abi_, *b.record)->dtor.state != traits->dtor.state) {
            forbid(*r);
            return false;
        }
    // Clang before 11 takes the destructor of a class above such a one for one that is not deleted, and refuses it.
    if (abi_.target.compiler == Compiler::Clang && abi_.target.compiler_major < 11 && traits->dtor.state != RecordTraits::Member::Usable)
        for (const Base& b : r->bases)
            if (has_virtual_dtor(*b.record)) return false;
    // GCC 9 refuses the first virtual destructor that is deleted once a constructor needs the table with it.
    if (abi_.target.compiler == Compiler::Gcc && abi_.target.compiler_major == 9 && has_virtual_dtor(*r) &&
        traits->dtor.state != RecordTraits::Member::Usable && r->default_ctor == Special::UserProvided)
        r->default_ctor = Special::Implicit;
    const Result<RecordLayout> layout = record_layout(abi_, *r);
    if (!layout && layout.error().code != Errc::Unsupported) return decline(layout.error());
    if (with_tables_ && traits->dynamic) { // some compilers refuse a class whose tables no rule is known for
        // From 11 on Clang for Windows makes the complete destructor of an abstract class, too, wherever it makes its tables.
        const bool needs_whole = abi_.facts.cxx_abi == CxxAbi::Microsoft && abi_.target.compiler == Compiler::Clang && abi_.target.compiler_major >= 11;
        if (needs_whole && traits->abstract && has_virtual_dtor(*r)) {
            std::set<const Record*> bases;
            collect_bases(*r, bases);
            for (const Record* b : bases)
                if (record_traits(abi_, *b)->dtor.state != RecordTraits::Member::Usable) return false;
        }
        const Result<VirtualTables> tables = virtual_tables(abi_, *r);
        if (!tables) return decline(tables.error());
    }
    if (abi_.target.compiler == Compiler::Msvc && overriders_meet_too_early(*r)) return false;
    records_.push_back(r);
    if (random_now_) seeds_.insert(r);
    return true;
}

void Generator::forbid(const Record& r) {
    Record* copy = context_.new_record();
    *copy = r;
    forbidden_.push_back(copy);
}

bool Generator::decline(const Error& error) {
    if (error.code == Errc::Unsupported) ++declined_[random_now_][error.message];
    else if (wrong_.empty()) wrong_ = error.message;
    return false;
}

bool Generator::leave_out(const std::string& why) {
    ++declined_[random_now_][why];
    return false;
}

void Generator::tell(const Request& request, Program& program) const {
    if (!wrong_.empty()) program.is_wrong(wrong_);
    if (request.part != 0) return;
    for (const bool of_seed : {false, true}) {
        program.of_seed = of_seed;
        for (const auto& reason : declined_[of_seed]) program.decline(reason.first, reason.second);
    }
    program.of_seed = false;
}

void Generator::every_small_record() {
    for (QualType scalar : scalars_) {
        Record* r = start(Tag::Struct);
        add_field(*r, context_.scalar(TypeKind::Char));
        add_field(*r, scalar);
        finish(r);
    }
    std::vector<QualType> types;
    const TypeKind kinds[] = {TypeKind::Char, TypeKind::Short, TypeKind::Int, TypeKind::Double, TypeKind::LongDouble};
    for (TypeKind k : kinds) types.push_back(context_.scalar(k));
    Record* empty = start(Tag::Struct);
    finish(empty);
    types.push_back(context_.record(empty));
    Record* padded = start(Tag::Struct); // has tail padding
    add_field(*padded, context_.scalar(TypeKind::Int));
    add_field(*padded, context_.scalar(TypeKind::Char));
    finish(padded);
    types.push_back(context_.record(padded));
    types.push_back(context_.array(context_.scalar(TypeKind::Short), 3));

    const size_t n = types.size();
    for (Tag tag : {Tag::Struct, Tag::Union})
        for (size_t code = 1; code < (n + 1) * (n + 1) * (n + 1); ++code) {
            // The digits of `code` in base n + 1 are the fields; zero ends the list.
            Record* r = nullptr;
            bool ended = false, skip = false;
            for (size_t rest = code; rest; rest /= n + 1) {
                const size_t digit = rest % (n + 1);
                if (!digit) ended = true;
                else if (ended) skip = true;
            }
            if (skip || code % (n + 1) == 0) continue;
            r = start(tag);
            for (size_t rest = code; rest; rest /= n + 1) add_field(*r, types[rest % (n + 1) - 1]);
            finish(r);
        }
}

// Of one integer, with a default constructor and one of another kind, or only one of them, explicit or not. Not finished yet.
std::vector<Record*> Generator::every_other_ctor(Tag tag) {
    std::vector<Record*> made;
    for (int other = 0; other < 4; ++other) // the last has none
        for (Special usual : {Special::Implicit, Special::Defaulted, Special::Deleted})
            for (bool is_explicit : {false, true}) {
                if (other == 3 && usual == Special::Implicit) continue;
                Record* r = start(tag);
                r->has_other_ctors = other < 3;
                if (r->has_other_ctors) r->other_ctors = static_cast<OtherCtors>(other);
                r->default_ctor = usual;
                r->has_explicit_ctor = is_explicit;
                add_field(*r, context_.scalar(TypeKind::Int));
                made.push_back(r);
            }
    return made;
}

void Generator::every_special_member() {
    const QualType integer = context_.scalar(TypeKind::Int);
    const auto wrap = [&](const Record* inner) {
        for (Tag tag : {Tag::Struct, Tag::Union}) {
            Record* outer = start(tag);
            add_field(*outer, context_.record(inner));
            add_field(*outer, context_.scalar(TypeKind::Char));
            finish(outer);
            Record* array = start(tag);
            add_field(*array, context_.array(context_.record(inner), 2));
            finish(array);
        }
    };
    for (size_t i = 0; i < 6; ++i)
        for (Special a : kWritten) {
            for (size_t j = i; j < 6; ++j)
                for (Special b : kWritten) {
                    if (i == j && a != b) continue;
                    Record* r = start(Tag::Struct);
                    r->*kSpecials[i] = a;
                    r->*kSpecials[j] = b;
                    add_field(*r, integer);
                    add_field(*r, context_.scalar(TypeKind::Char));
                    if (!finish(r)) continue;
                    wrap(r);
                    Record* derived = start(Tag::Struct); // in the tail padding, unless the base is plain data
                    add_base(*derived, r, false);
                    add_field(*derived, context_.scalar(TypeKind::Char));
                    finish(derived);
                }
        }
    std::vector<Record*> with_ctors = every_other_ctor(Tag::Struct);
    for (Special usual : {Special::Implicit, Special::Defaulted}) // and an explicit copy or move, which is a constructor as well
        for (Special written : {Special::Defaulted, Special::Deleted})
            for (bool moves : {false, true}) {
                Record* r = start(Tag::Struct);
                r->default_ctor = usual;
                (moves ? r->move_ctor : r->copy_ctor) = written;
                (moves ? r->move_ctor_explicit : r->copy_ctor_explicit) = true;
                add_field(*r, integer);
                with_ctors.push_back(r);
            }
    for (Record* r : with_ctors) {
        add_field(*r, context_.scalar(TypeKind::Char));
        if (!finish(r)) continue;
        wrap(r);
        Record* derived = start(Tag::Struct);
        add_base(*derived, r, false);
        add_field(*derived, context_.scalar(TypeKind::Char));
        finish(derived);
    }
    // A written member in a class around another: its own move may be gone while that of the part still needs code.
    for (Special Record::*inner_special : kSpecials) {
        Record* inner = start(Tag::Struct);
        inner->*inner_special = Special::UserProvided;
        add_field(*inner, integer);
        if (!finish(inner)) continue;
        for (Special Record::*special : kSpecials)
            for (Special written : kWritten) {
                Record* outer = start(Tag::Struct);
                outer->*special = written;
                add_field(*outer, context_.record(inner));
                finish(outer);
            }
    }
    // A virtual base that cannot be built, copied, moved or destroyed, below a class that is abstract or not. Only a class
    // that derives from that one can show what its members are.
    for (Special Record::*special : kSpecials)
        for (Special written : kWritten) {
            Record* shared = start(Tag::Struct);
            shared->*special = written;
            shared->has_other_ctors = special == &Record::default_ctor && written == Special::Deleted;
            if (special != &Record::default_ctor) shared->default_ctor = Special::UserProvided;
            add_field(*shared, integer);
            if (!finish(shared)) continue;
            // Plain, a destructor, a pure one, a pure function, that from another base, from one with the virtual base. And with
            // the last three: nothing written, a destructor, a defaulted copy constructor, the special member defaulted.
            for (int code = 0; code < 3 + 3 * 4; ++code) {
                const int shape = code < 3 ? code : 3 + (code - 3) / 4, own = code < 3 ? 0 : (code - 3) % 4;
                Record* pure = nullptr;
                if (shape >= 4) {
                    pure = start(Tag::Struct);
                    if (shape == 5) add_base(*pure, shared, true);
                    add_virtual(*pure, 0)->is_pure = true;
                    if (!finish(pure)) continue;
                }
                Record* middle = start(Tag::Struct);
                if (shape != 5) add_base(*middle, shared, true);
                if (pure) add_base(*middle, pure, false);
                if (shape == 1 || shape == 2) add_virtual(*middle, 3)->is_pure = shape == 2;
                if (shape == 3) add_virtual(*middle, 0)->is_pure = true;
                if (own == 1) add_virtual(*middle, 3);
                if (own == 2) middle->copy_ctor = middle->default_ctor = Special::Defaulted;
                if (own == 3) middle->*special = Special::Defaulted;
                if (!finish(middle)) continue;
                for (Special constructor : {Special::Implicit, Special::UserProvided}) {
                    Record* whole = start(Tag::Struct);
                    whole->default_ctor = constructor;
                    add_base(*whole, middle, false);
                    if (shape >= 3) add_virtual(*whole, 0);
                    finish(whole);
                }
            }
            // An abstract class that only inherits its pure function, over a virtual destructor of a base: nothing written,
            // with members, with a pure function of its own, with a destructor. The virtual one is that of a class with the
            // virtual base or, last, of another base. And a class above each.
            Record* pure = start(Tag::Struct);
            add_virtual(*pure, 0)->is_pure = true;
            finish(pure);
            Record* base = start(Tag::Struct);
            add_base(*base, shared, true);
            add_base(*base, pure, false);
            add_virtual(*base, 3);
            const bool usable = finish(base);
            Record* other = start(Tag::Struct);
            add_virtual(*other, 3);
            finish(other);
            for (int shape = usable ? 0 : 4; shape < 5; ++shape) {
                Record* r = start(Tag::Struct);
                if (shape == 4) add_base(*r, shared, true), add_base(*r, pure, false), add_base(*r, other, false);
                else add_base(*r, base, false);
                if (shape == 1) add_virtual(*r, 1), add_field(*r, integer);
                if (shape == 2) add_virtual(*r, 1)->is_pure = true;
                if (shape == 3) add_virtual(*r, 3);
                if (!finish(r)) continue;
                Record* above = start(Tag::Struct);
                add_base(*above, r, false);
                finish(above);
            }
            // The first virtual destructor may be a deleted one, and then so is that of every class above.
            for (bool abstract : {false, true}) {
                Record* below = start(Tag::Struct);
                add_base(*below, shared, true);
                if (abstract) add_virtual(*below, 0)->is_pure = true;
                if (!finish(below)) continue;
                Record* first = start(Tag::Struct);
                first->default_ctor = Special::UserProvided;
                add_base(*first, below, false);
                add_virtual(*first, 3);
                first->dtor = Special::Defaulted;
                if (!finish(first)) continue;
                Record* above = start(Tag::Struct);
                add_base(*above, first, false);
                finish(above);
            }
        }
    // The same classes with alignas, seen in the tail padding.
    for (Special Record::*special : kSpecials)
        for (Special written : kWritten)
            for (Special first : {Special::Implicit, Special::Defaulted}) { // or a constructor hides the default one
                Record* r = start(Tag::Struct);
                r->align = 16;
                r->default_ctor = first;
                r->*special = written;
                add_field(*r, integer);
                if (!finish(r)) continue;
                Record* derived = start(Tag::Struct);
                add_base(*derived, r, false);
                add_field(*derived, context_.scalar(TypeKind::Char));
                finish(derived);
            }
    // Const members and initializers: compilers agree on little, most of all in unions.
    Record* simple = start(Tag::Struct);
    add_field(*simple, integer);
    finish(simple);
    const QualType members[] = {integer, QualType(integer.type, QualConst), context_.record(simple),
                                QualType(context_.record(simple), QualConst)};
    for (Tag tag : {Tag::Struct, Tag::Union})
    for (unsigned code = 0; code < 4 + 16 + 64; ++code) {
        if (tag == Tag::Struct && code >= 4 + 16) continue; // members of a struct do not affect each other
        const unsigned count = code < 4 ? 1 : code < 20 ? 2 : 3;
        for (unsigned initialized = 0; initialized <= count; ++initialized) { // which member is, from one on
            Record* r = start(tag);
            unsigned rest = code - (count == 1 ? 0 : count == 2 ? 4 : 20);
            for (unsigned i = 0; i < count; ++i, rest /= 4) add_field(*r, members[rest % 4]);
            if (initialized) r->fields[initialized - 1].has_initializer = true;
            if (finish(r) && count == 1) wrap(r);
        }
    }
    // Which classes can be const without an initializer.
    std::vector<const Record*> inner(1, simple);
    for (unsigned shape = 0; shape < 9; ++shape) {
        Record* r = start(shape < 6 ? Tag::Struct : Tag::Union);
        if (shape == 1 || shape == 6) { // a value for the first of two members
            add_field(*r, integer);
            r->fields[0].has_initializer = true;
        }
        if (shape == 2) r->default_ctor = Special::UserProvided;
        if (shape == 3) add_field(*r, context_.record(simple)), r->fields[0].has_initializer = true;
        if (shape == 4) add_base(*r, inner[3], false); // the one with a written constructor
        if (shape == 5 || shape == 8) add_field(*r, context_.record(inner[1])); // the empty one
        if (shape == 1 || shape == 2 || shape == 6 || shape == 7) add_field(*r, integer);
        if (finish(r)) inner.push_back(r);
    }
    Record* unnamed = start(Tag::Struct);
    add_field(*unnamed, integer);
    unnamed->fields[0].is_bitfield = true;
    unnamed->fields[0].bit_width = 3;
    unnamed->fields[0].name.clear();
    if (finish(unnamed)) inner.push_back(unnamed);
    for (const Record* record : inner)
        for (unsigned around = 0; around < 3; ++around) {
            Record* r = start(around ? Tag::Union : Tag::Struct);
            add_field(*r, QualType(context_.record(record), QualConst));
            if (around == 2) add_field(*r, integer);
            finish(r);
        }
    // What a field alone does to them.
    const QualType types[] = {QualType(integer.type, QualConst), context_.lvalue_ref(integer), context_.rvalue_ref(integer)};
    for (QualType t : types)
        for (bool initialized : {false, true})
            for (Tag tag : {Tag::Struct, Tag::Union}) {
                const bool reference = t.type->kind != TypeKind::Int;
                if (reference && (initialized || tag == Tag::Union)) continue;
                Record* r = start(tag);
                add_field(*r, t);
                r->fields[0].has_initializer = initialized;
                if (finish(r)) wrap(r);
            }
}

void Generator::every_unreachable() {
    struct Function { Special Record::*written; Access Record::*access; };
    const Function all[] = {{&Record::default_ctor, &Record::default_ctor_access}, {&Record::copy_ctor, &Record::copy_ctor_access},
                            {&Record::move_ctor, &Record::move_ctor_access},       {&Record::copy_assign, &Record::copy_assign_access},
                            {&Record::move_assign, &Record::move_assign_access},   {&Record::dtor, &Record::dtor_access}};
    // One of them, both constructors, both assignments, the two copies, and all four.
    const std::vector<std::vector<int>> groups = {{0}, {1}, {2}, {3}, {4}, {5}, {1, 2}, {3, 4}, {1, 3}, {1, 2, 3, 4}};
    for (const std::vector<int>& group : groups)
        for (Special written : {Special::Defaulted, Special::UserProvided})
            for (int how = 0; how < 3; ++how) { // protected, private, and private with friends
                Record* r = start(Tag::Struct);
                r->default_ctor = r->copy_ctor = r->copy_assign = Special::Defaulted; // a move alone would delete the copies
                for (int which : group) {
                    r->*all[which].written = written;
                    r->*all[which].access = how ? Access::Private : Access::Protected;
                }
                add_field(*r, context_.scalar(TypeKind::Int));
                Record* const holder = start(Tag::Struct);
                Record* const derived = start(Tag::Struct);
                Record* const shared = start(Tag::Struct);
                Record* const either = start(Tag::Union);
                if (how == 2) r->friends = {holder, derived, shared, either};
                if (!finish(r)) continue;
                add_field(*holder, context_.record(r));
                add_base(*derived, r, false);
                add_base(*shared, r, true);
                add_field(*either, context_.record(r));
                for (Record* user : {holder, derived, shared, either}) {
                    if (!finish(user)) continue;
                    Record* const outer = start(Tag::Struct);
                    add_field(*outer, context_.record(user));
                    finish(outer);
                }
            }
}

void Generator::every_class_inside() {
    struct Function { Special Record::*written; Access Record::*access; };
    const Function all[] = {{&Record::default_ctor, &Record::default_ctor_access}, {&Record::copy_ctor, &Record::copy_ctor_access},
                            {&Record::move_ctor, &Record::move_ctor_access},       {&Record::copy_assign, &Record::copy_assign_access},
                            {&Record::move_assign, &Record::move_assign_access},   {&Record::dtor, &Record::dtor_access}};
    for (const Function& f : all)
        for (Special written : {Special::Defaulted, Special::UserProvided})
            for (Access access : {Access::Private, Access::Protected})
                for (bool of_friend : {false, true}) {
                    Record* const r = start(Tag::Struct);
                    r->default_ctor = r->copy_ctor = r->copy_assign = Special::Defaulted; // a move alone would delete the copies
                    r->*f.written = written;
                    r->*f.access = access;
                    add_field(*r, context_.scalar(TypeKind::Int));
                    Record* const around = of_friend ? start(Tag::Struct) : r;
                    Record *const one = start(Tag::Struct), *const middle = start(Tag::Struct), *const deep = start(Tag::Struct);
                    if (of_friend) r->friends = {around};
                    one->scope = middle->scope = context_.scope_of(around);
                    deep->scope = context_.scope_of(middle);
                    beside(*around).inside = {one, middle};
                    beside(*middle).inside = {deep};
                    if (!finish(r) || (of_friend && !finish(around))) continue;
                    add_field(*one, context_.record(r));
                    if (access == Access::Private && written == Special::Defaulted) add_base(*deep, r, false);
                    else add_field(*deep, context_.record(r));
                    for (Record* user : {one, middle, deep}) finish(user);
                    for (const Record* user : {one, deep}) {
                        Record* const outer = start(Tag::Struct);
                        add_field(*outer, context_.record(user));
                        finish(outer);
                    }
                }
}

void Generator::every_beaten_template() {
    const Target& t = abi_.target;
    if (t.cxx_std < 20 || ((t.compiler == Compiler::Clang || t.compiler == Compiler::Gcc) && t.compiler_major < 10)) return;
    for (bool assigns : {false, true})
        for (int takes = CopyFunction::ConstRef; takes <= CopyFunction::ConstMovedRef; ++takes)
            for (Special written : {Special::UserProvided, Special::Deleted}) {
                CopyFunction f;
                f.takes = static_cast<CopyFunction::Takes>(takes);
                f.written = written;
                f.is_template = true;
                if (!assigns && f.takes == CopyFunction::Value) continue;
                Record* const r = start(Tag::Struct);
                r->default_ctor = r->copy_ctor = r->copy_assign = Special::Defaulted; // or a move that nobody wrote beats every template
                r->has_other_ctors = !assigns;
                (assigns ? r->more_assigns : r->more_copy_ctors).push_back(f);
                f.written = written == Special::Deleted ? Special::UserProvided : Special::Deleted;
                beside(*r).beaten = {f};
                add_field(*r, context_.scalar(TypeKind::Int));
                if (!finish(r)) continue;
                Record* const holder = start(Tag::Struct);
                add_field(*holder, context_.record(r));
                finish(holder);
            }
}

void Generator::every_assigned_value() {
    const auto taking = [](CopyFunction::Takes takes, Special written, bool is_template) {
        CopyFunction f;
        f.takes = takes, f.written = written, f.is_template = is_template;
        return f;
    };
    for (int made = 0; made < 20; ++made) // from 14 on something is explicit
        for (int beside = 0; beside < 5; ++beside) {
            Record* r = start(Tag::Struct);
            r->default_ctor = Special::Defaulted;
            if (made == 1 || made == 4 || made == 5 || made == 7 || made == 13) r->copy_ctor = Special::Deleted;
            if (made == 2 || made == 12) r->more_copy_ctors.push_back(taking(CopyFunction::Ref, Special::UserProvided, false));
            if (made == 12) r->more_copy_ctors.push_back(taking(CopyFunction::VolatileRef, Special::UserProvided, false));
            if (made == 3 || made == 5) r->move_ctor = Special::UserProvided;
            if (made == 4) r->move_ctor = Special::Deleted;
            if (made == 6) r->more_copy_ctors.push_back(taking(CopyFunction::ConstMovedRef, Special::UserProvided, false));
            if (made == 7) r->more_copy_ctors.push_back(taking(CopyFunction::MovedRef, Special::Deleted, true));
            if (made == 8 || made == 9) r->copy_ctor = Special::UserProvided, r->copy_ctor_access = made == 8 ? Access::Private : Access::Protected;
            if (made == 10) r->copy_ctor = r->move_ctor = Special::UserProvided, r->move_ctor_access = Access::Private;
            if (made == 11) r->dtor = Special::Deleted;
            if (made == 13) r->more_copy_ctors.push_back(taking(CopyFunction::ConstMovedRef, Special::UserProvided, true));
            if (made >= 14) r->copy_ctor = Special::Defaulted, r->copy_ctor_explicit = made != 15 && made != 19;
            if (made == 15 || made == 16) r->move_ctor = Special::UserProvided, r->move_ctor_explicit = made == 15;
            if (made == 17) r->more_copy_ctors.push_back(taking(CopyFunction::ConstVolatileRef, Special::UserProvided, false));
            if (made == 18 || made == 19) r->more_copy_ctors.push_back(taking(CopyFunction::Ref, Special::UserProvided, false)), r->more_copy_ctors[0].is_explicit = made == 19;
            if (beside == 1) r->copy_assign = Special::UserProvided;
            if (beside == 2 || beside == 3) r->move_assign = beside == 2 ? Special::UserProvided : Special::Deleted;
            r->more_assigns.push_back(taking(CopyFunction::Value, Special::UserProvided, beside == 4));
            add_field(*r, context_.scalar(TypeKind::Int));
            if (!finish(r)) continue;
            Record* holder = start(Tag::Struct);
            add_field(*holder, context_.record(r));
            finish(holder);
            for (bool is_virtual : {false, true}) {
                Record* above = start(Tag::Struct);
                above->default_ctor = Special::Defaulted;
                add_base(*above, r, is_virtual);
                finish(above);
            }
        }
}

void Generator::every_anonymous() {
    std::vector<QualType> parts = {context_.scalar(TypeKind::Int), context_.scalar(TypeKind::Double), context_.array(context_.scalar(TypeKind::Short), 3)};
    const auto add_part = [&](const std::function<void(Record&)>& write) {
        Record* r = start(Tag::Struct);
        r->default_ctor = Special::Defaulted;
        write(*r);
        add_field(*r, context_.scalar(TypeKind::Int));
        if (finish(r)) parts.push_back(context_.record(r));
    };
    for (Special Record::*which : kSpecials)
        for (Special written : kWritten)
            for (bool copied : {false, true}) // a move alone leaves a class without copies
                add_part([&](Record& r) {
                    if (copied) r.copy_ctor = r.copy_assign = Special::Defaulted;
                    r.*which = written;
                });
    for (int takes = CopyFunction::ConstRef; takes <= CopyFunction::ConstMovedRef; ++takes)
        for (bool is_template : {false, true})
            for (bool assigns : {false, true}) {
                CopyFunction f;
                f.takes = static_cast<CopyFunction::Takes>(takes);
                f.written = Special::UserProvided;
                f.is_template = is_template;
                if (!is_template && (f.takes == CopyFunction::ConstRef || f.takes == CopyFunction::MovedRef)) continue; // above
                if (!assigns && f.takes == CopyFunction::Value) continue;
                add_part([&](Record& r) {
                    r.copy_ctor = r.copy_assign = Special::Defaulted;
                    (assigns ? r.more_assigns : r.more_copy_ctors).push_back(f);
                });
            }
    // The members of an anonymous one are members of the class around it, so all names have to differ.
    const auto around = [&](Tag tag, QualType inner, bool anonymous) {
        Record* r = start(tag);
        add_field(*r, context_.scalar(TypeKind::Char));
        add_field(*r, inner);
        for (Field& f : r->fields) f.name = "a" + std::to_string(names_) + f.name;
        if (anonymous) r->fields.back().name.clear();
        return finish(r) ? context_.record(r) : nullptr;
    };
    // GCC takes no class with constructors in an anonymous struct.
    const auto refused = [&](Tag tag, QualType part) { return tag == Tag::Struct && record_of(part) && abi_.target.compiler == Compiler::Gcc; };
    for (QualType part : parts)
        for (Tag inner : {Tag::Union, Tag::Struct}) {
            if (refused(inner, part)) continue;
            const Type* const one = around(inner, part, false);
            if (!one) continue;
            for (Tag middle : {Tag::Union, Tag::Struct}) {
                const Type* const two = around(middle, one, true);
                if (two && !refused(middle, part)) around(Tag::Struct, two, true);
                if (two) around(Tag::Struct, two, false);
            }
        }
    Record* bits = start(Tag::Struct);
    add_field(*bits, context_.scalar(TypeKind::Int));
    add_field(*bits, context_.scalar(TypeKind::Int));
    bits->fields[0].name = "low", bits->fields[1].name = "high";
    for (Field& f : bits->fields) f.is_bitfield = true, f.bit_width = 13;
    if (finish(bits)) around(Tag::Union, context_.record(bits), true), around(Tag::Struct, context_.record(bits), true);
}

void Generator::every_copy_function(bool pairs) {
    std::vector<CopyFunction> all;
    for (int takes = CopyFunction::ConstRef; takes <= CopyFunction::ConstMovedRef; ++takes)
        for (Special written : kWritten)
            for (bool is_template : {false, true}) {
                CopyFunction f;
                f.takes = static_cast<CopyFunction::Takes>(takes);
                f.written = written;
                f.is_template = is_template;
                const bool can_be_defaulted = f.takes == CopyFunction::ConstRef || f.takes == CopyFunction::Ref || f.takes == CopyFunction::MovedRef;
                if (written != Special::Defaulted || (can_be_defaulted && !is_template)) all.push_back(f);
            }
    const auto add = [](Record& r, const CopyFunction& f, bool assigns) {
        if (f.is_template || (f.takes != CopyFunction::ConstRef && f.takes != CopyFunction::MovedRef))
            (assigns ? r.more_assigns : r.more_copy_ctors).push_back(f);
        else if (f.takes == CopyFunction::ConstRef)
            (assigns ? r.copy_assign : r.copy_ctor) = f.written;
        else
            (assigns ? r.move_assign : r.move_ctor) = f.written;
    };
    for (bool assigns : {false, true})
        for (size_t i = 0; i < all.size(); ++i)
            for (size_t j = pairs ? 0 : i; j <= i; ++j) {
                if (!assigns && (all[i].takes == CopyFunction::Value || all[j].takes == CopyFunction::Value)) continue;
                if (i != j && all[i].takes == all[j].takes && all[i].is_template == all[j].is_template) continue;
                // Which of two templates is more special is not for the model to say.
                if (i != j && all[i].is_template && all[j].is_template && (all[i].takes == CopyFunction::Value || all[j].takes == CopyFunction::Value)) continue;
                // Of two copy constructors either can be the last one, by which cl goes.
                const auto copies = [](const CopyFunction& f) { return !f.is_template && f.takes != CopyFunction::MovedRef && f.takes != CopyFunction::ConstMovedRef; };
                for (bool turned : {false, true}) {
                    if (turned && (assigns || i == j || !copies(all[i]) || !copies(all[j]))) continue;
                    const auto turn = [turned](Record& of) {
                        if (!turned) return;
                        for (CopyFunction& f : of.more_copy_ctors) f.before_usual = true;
                        std::reverse(of.more_copy_ctors.begin(), of.more_copy_ctors.end());
                    };
                    Record* r = start(Tag::Struct);
                    r->default_ctor = Special::Defaulted;
                    if (assigns) r->copy_ctor = Special::Defaulted; // or a move would delete it, and nothing could be made
                    add(*r, all[i], assigns);
                    if (i != j) add(*r, all[j], assigns);
                    turn(*r);
                    if (r->more_copy_ctors.empty() && r->more_assigns.empty()) continue; // see every_special_member
                    add_field(*r, context_.scalar(TypeKind::Int));
                    add_field(*r, context_.scalar(TypeKind::Char));
                    if (!finish(r)) continue;
                    Record* holder = start(Tag::Struct);
                    add_field(*holder, context_.record(r));
                    if (!finish(holder)) continue;
                    if (!pairs) continue;
                    Record* derived = start(Tag::Struct); // in the tail padding, unless the base is plain data
                    derived->default_ctor = Special::Defaulted; // no aggregate, which C++20 makes from the base in parentheses
                    add_base(*derived, r, false);
                    add_field(*derived, context_.scalar(TypeKind::Char));
                    finish(derived);
                    Record* outer = start(Tag::Struct);
                    outer->default_ctor = Special::Defaulted;
                    add_base(*outer, holder, false);
                    add_field(*outer, context_.scalar(TypeKind::Char));
                    finish(outer);
                    Record* either = start(Tag::Union);
                    add_field(*either, context_.record(r));
                    finish(either);
                    Record* again = start(Tag::Struct); // the same functions around it, as in a pair of pairs
                    again->default_ctor = Special::Defaulted;
                    if (assigns) again->copy_ctor = Special::Defaulted;
                    add(*again, all[i], assigns);
                    if (i != j) add(*again, all[j], assigns);
                    turn(*again);
                    add_field(*again, context_.record(r));
                    if (finish(again)) {
                        Record* holder_of_both = start(Tag::Struct);
                        add_field(*holder_of_both, context_.record(again));
                        finish(holder_of_both);
                    }
                    if (i != j) continue;
                    Record* constant = start(Tag::Struct);
                    add_field(*constant, QualType(context_.record(r), QualConst));
                    finish(constant);
                    Record* shared = start(Tag::Struct);
                    add_base(*shared, r, true);
                    finish(shared);
                    Record* aligned = start(Tag::Struct); // Clang asks for the members before it knows that they are trivial
                    *aligned = Record(*r);
                    aligned->name = "R" + std::to_string(names_ - 1);
                    aligned->align = 8;
                    if (!finish(aligned)) continue;
                    Record* above = start(Tag::Struct);
                    add_base(*above, aligned, false);
                    add_field(*above, context_.scalar(TypeKind::Char));
                    finish(above);
                }
            }
}

void Generator::every_volatile_field() {
    struct Part { const Record* record; bool from_const; }; // whether a defaulted `const T&` around it is C++ at all
    std::vector<Part> parts;
    const auto add_part = [&](bool from_const, const std::function<void(Record&)>& write) {
        Record* r = start(Tag::Struct);
        write(*r);
        add_field(*r, context_.scalar(TypeKind::Int));
        if (finish(r)) parts.push_back(Part{r, from_const});
    };
    add_part(true, [](Record&) {});
    for (Special Record::*which : kSpecials)
        for (Special written : kWritten)
            if (written != Special::Implicit) add_part(true, [&](Record& r) { r.*which = written; });
    for (int takes = CopyFunction::ConstRef; takes <= CopyFunction::ConstMovedRef; ++takes)
        for (Special written : {Special::UserProvided, Special::Deleted})
            for (bool is_template : {false, true})
                for (bool assigns : {false, true})
                    for (bool usual : {false, true}) { // beside `const T&`
                        CopyFunction f;
                        f.takes = static_cast<CopyFunction::Takes>(takes), f.written = written, f.is_template = is_template;
                        if (!is_template && (f.takes == CopyFunction::ConstRef || f.takes == CopyFunction::MovedRef)) continue; // above
                        if (!assigns && f.takes == CopyFunction::Value) continue;
                        const bool only_other = !usual && !is_template && (f.takes == CopyFunction::Ref || f.takes == CopyFunction::VolatileRef);
                        add_part(!only_other, [&](Record& r) {
                            r.default_ctor = Special::Defaulted;
                            if (usual) r.copy_ctor = r.copy_assign = Special::Defaulted;
                            (assigns ? r.more_assigns : r.more_copy_ctors).push_back(f);
                        });
                    }
    parts.push_back(Part{nullptr, true}); // a number
    for (const Part& part : parts) {
        const QualType type = part.record ? context_.record(part.record) : context_.scalar(TypeKind::Int);
        for (unsigned quals : {unsigned(QualVolatile), unsigned(QualConst | QualVolatile)})
            for (int shape = 0; shape < 4; ++shape) { // a field, an array, in a union, with copies that are asked for
                if (shape == 3 && !part.from_const) continue;
                Record* holder = start(shape == 2 ? Tag::Union : Tag::Struct);
                if (shape == 3) holder->default_ctor = holder->copy_ctor = holder->copy_assign = holder->move_ctor = holder->move_assign = Special::Defaulted;
                const QualType field(type.type, quals);
                add_field(*holder, shape == 1 ? QualType(context_.array(field, 2)) : field);
                if (!finish(holder)) continue;
                Record* outer = start(Tag::Struct);
                add_field(*outer, context_.record(holder));
                finish(outer);
                Record* derived = start(Tag::Struct); // in the tail padding, unless the base is plain data
                derived->default_ctor = Special::Defaulted;
                if (shape == 2) continue;
                add_base(*derived, holder, false);
                add_field(*derived, context_.scalar(TypeKind::Char));
                finish(derived);
            }
    }
}

void Generator::every_homogeneous() {
    const QualType real = context_.scalar(TypeKind::Float), wide = context_.scalar(TypeKind::Double);
    std::vector<QualType> types = {real, wide, context_.scalar(TypeKind::LongDouble), QualType(context_.vector(real, 4)),
                                   QualType(context_.vector(wide, 2))};
    if (abi_.facts.gnu_vectors) types.push_back(context_.vector(real, 2));
    if (abi_.facts.has_complex) {
        types.push_back(context_.complex(real));
        types.push_back(context_.complex(wide));
    }
    for (QualType type : types)
        for (unsigned count = 1; count <= 5; ++count) {
            Record* fields = start(Tag::Struct);
            for (unsigned i = 0; i < count; ++i) add_field(*fields, type);
            finish(fields);
            Record* nested = start(Tag::Struct);
            add_field(*nested, context_.array(type, count));
            finish(nested);
            Record* choice = start(Tag::Union);
            add_field(*choice, context_.record(fields));
            add_field(*choice, type);
            finish(choice);
            Record* mixed = start(Tag::Struct);
            add_field(*mixed, context_.record(nested));
            add_field(*mixed, type.type == real.type ? context_.scalar(TypeKind::Int) : real);
            finish(mixed);
        }
}

void Generator::every_with_base() {
    const QualType real = context_.scalar(TypeKind::Float);
    Record* empty = start(Tag::Struct);
    finish(empty);
    Record* above = start(Tag::Struct);
    add_base(*above, empty, false);
    finish(above);
    std::vector<QualType> types = {real, context_.scalar(TypeKind::Double), context_.vector(real, 4),
                                   context_.scalar(TypeKind::Int), context_.scalar(TypeKind::LongLong)};
    if (abi_.facts.gnu_vectors) types.push_back(context_.vector(real, 2));
    std::vector<const Record*> single; // one field of each type
    for (QualType type : types)
        for (unsigned count = 1; count <= 2; ++count) {
            const auto fill = [&](Record* r) {
                for (unsigned i = 0; i < count; ++i) add_field(*r, type);
                finish(r);
                return r;
            };
            const Record* plain = fill(start(Tag::Struct));
            const Record* other = fill(start(Tag::Struct));
            if (count == 1) single.push_back(plain);
            for (bool apart : {false, true}) {
                Record* both = start(Tag::Struct);
                add_base(*both, plain, false);
                if (apart) add_base(*both, empty, false);
                add_base(*both, other, false);
                finish(both);
                Record* derived = start(Tag::Struct);
                add_base(*derived, both, false);
                finish(derived);
            }
            for (const Record* base : {empty, above}) {
                Record* r = start(Tag::Struct);
                add_base(*r, base, false);
                fill(r);
                if (base == above) continue;
                for (Tag tag : {Tag::Struct, Tag::Union}) {
                    Record* holder = start(tag);
                    add_field(*holder, context_.record(r));
                    finish(holder);
                }
                Record* derived = start(Tag::Struct);
                add_base(*derived, r, false);
                finish(derived);
            }
            // Only a base, one more member, one more base that is empty, a virtual base. The last has its own copy: the
            // compiler's would look for the base through a vtable pointer, and the calls check makes values from bytes.
            for (int form = 0; form < 4; ++form) {
                Record* r = start(Tag::Struct);
                if (form == 3) r->copy_ctor = Special::UserProvided;
                add_base(*r, plain, form == 3);
                if (form == 1) add_field(*r, type);
                if (form == 2) add_base(*r, empty, false);
                finish(r);
            }
            for (bool first : {false, true}) {
                Record* r = start(Tag::Struct);
                if (!first) add_field(*r, type);
                add_field(*r, context_.record(empty));
                r->fields.back().no_unique_address = true;
                if (first) add_field(*r, type);
                finish(r);
            }
        }
    for (const Record* one : single) // a vector and something else
        for (const Record* other : single) {
            const auto is_vector = [](const Record* r) { return r->fields[0].type.type->kind == TypeKind::Vector; };
            if (one == other || !(is_vector(one) || is_vector(other))) continue;
            Record* both = start(Tag::Struct);
            add_base(*both, one, false);
            add_base(*both, other, false);
            finish(both);
        }
    if (!abi_.facts.gnu_vectors) return;
    // Two 8-byte vectors and one of 16, all in bases, alone and behind another 16 bytes.
    const auto with = [&](QualType type, unsigned count) {
        Record* r = start(Tag::Struct);
        for (unsigned i = 0; i < count; ++i) add_field(*r, type);
        finish(r);
        return r;
    };
    const Record* inner = nullptr;
    for (unsigned level = 0; level < 2; ++level) {
        const Record* before = level ? with(context_.vector(real, 4), 1) : with(context_.vector(real, 2), 2);
        const Record* behind = level ? inner : with(context_.vector(context_.scalar(TypeKind::Double), 2), 1);
        Record* both = start(Tag::Struct);
        add_base(*both, before, false);
        add_base(*both, behind, false);
        finish(both);
        inner = both;
    }
}

std::vector<const Record*> Generator::every_inheritance() {
    const Record* parts[2];
    for (const Record*& part : parts) {
        Record* r = start(Tag::Struct);
        add_field(*r, context_.scalar(TypeKind::Int));
        finish(r);
        part = r;
    }
    Record* two = start(Tag::Struct);
    add_base(*two, parts[0], false);
    add_base(*two, parts[1], false);
    finish(two);
    Record* shared = start(Tag::Struct);
    shared->copy_ctor = Special::UserProvided; // see every_with_base
    add_base(*shared, parts[0], true);
    finish(shared);
    Record* unknown = start(Tag::Struct);
    unknown->complete = false;
    records_.push_back(unknown);
    const std::vector<const Record*> all = {parts[0], two, shared, unknown};
    FunctionType method;
    method.result = context_.scalar(TypeKind::Int);
    for (const Record* of : all)
        for (QualType to : {QualType(context_.scalar(TypeKind::Int)), QualType(context_.function(method))}) {
            Record* holder = start(Tag::Struct);
            add_field(*holder, context_.member_pointer(of, to));
            finish(holder);
        }
    return all;
}

void Generator::every_own_pointer(bool in_bases) {
    const auto made = [&](std::initializer_list<const Record*> bases, bool has_field, bool is_virtual) {
        Record* r = start(Tag::Struct);
        for (const Record* b : bases) add_base(*r, b, false);
        if (has_field) add_field(*r, context_.scalar(TypeKind::Int));
        if (is_virtual) add_virtual(*r, 0);
        finish(r);
        return static_cast<const Record*>(r);
    };
    const Record *plain = made({}, true, false), *other = made({}, true, false), *empty = made({}, false, false), *dynamic = made({}, true, true),
                 *moved = made({plain}, true, true), *behind = made({empty, plain}, true, false);
    FunctionType method;
    method.result = context_.scalar(TypeKind::Int);
    const std::vector<std::vector<const Record*>> all = {{}, {plain}, {empty}, {dynamic}, {moved}, {behind}, {plain, other}, {empty, plain}, {plain, dynamic}, {empty, dynamic}, {dynamic, moved}};
    for (const std::vector<const Record*>& bases : all)
        for (bool is_virtual : {false, true})
            for (bool in_virtual_base : {false, true})
                for (int how = 0; how < 7; ++how) {
                    enum { Data, Method, Array, Nested, Earlier, Template, TemplateBase }; // the field, or what holds it
                    if ((in_virtual_base && bases.size() != 1) || (how == TemplateBase && !in_bases)) continue;
                    Record* r = start(Tag::Struct);
                    const Type* pointer = context_.member_pointer(r, how == Data ? QualType(context_.scalar(TypeKind::Int)) : QualType(context_.function(method)));
                    Record* holder = nullptr;
                    if (how >= Nested) {
                        holder = start(Tag::Struct);
                        if (how >= Template) { // in the prelude
                            holder->name = "LrHold";
                            holder->is_template = true;
                            TemplateArg arg;
                            arg.type = context_.record(r);
                            holder->template_args.push_back(arg);
                        }
                        if (how == Nested) holder->scope = context_.scope_of(r);
                        add_field(*holder, pointer);
                        if (how == Earlier) {
                            r->complete = false; // as it is there
                            finish(holder);
                            r->complete = true;
                        }
                    }
                    if (in_virtual_base) r->copy_ctor = Special::UserProvided; // see every_with_base
                    for (const Record* b : bases) add_base(*r, b, in_virtual_base);
                    if (how == TemplateBase) add_base(*r, holder, false);
                    if (is_virtual) add_virtual(*r, 0);
                    if (how != TemplateBase) add_field(*r, how == Array ? QualType(context_.array(pointer, 2)) : holder ? QualType(context_.record(holder)) : QualType(pointer));
                    add_field(*r, context_.scalar(TypeKind::Int));
                    finish(r);
                }
}

void Generator::every_table_choice() {
    typedef std::vector<std::pair<const Record*, bool>> Bases; // and whether they are virtual
    const auto made = [&](const Bases& bases) {
        Record* r = start(Tag::Struct);
        for (const auto& b : bases) {
            if (b.second) r->copy_ctor = Special::UserProvided; // see every_with_base
            add_base(*r, b.first, b.second);
        }
        add_virtual(*r, 0);
        add_field(*r, context_.scalar(TypeKind::Int));
        finish(r);
        return static_cast<const Record*>(r);
    };
    const Record *a = made({}), *b = made({});
    for (int which = 0; which < 4; ++which) { // of a and b is virtual
        const Record* both = made({{a, (which & 1) != 0}, {b, (which & 2) != 0}});
        const Record* one = made({{b, false}});
        made({{both, true}});
        made({{both, true}, {b, true}});
        made({{both, true}, {one, true}});
        made({{one, true}, {both, true}});
        made({{made({{both, false}}), true}});
    }
    // The same class again, directly or not, in front or behind.
    const Record *one = made({{b, false}}), *other = made({{b, false}});
    made({{one, false}, {other, false}});
    for (const Bases& bases : {Bases{{one, false}, {b, false}}, Bases{{b, false}, {one, false}}, Bases{{one, false}, {other, false}, {b, false}},
                               Bases{{a, false}, {one, false}, {b, false}}, Bases{{one, false}, {b, false}, {a, true}}})
        made({{made(bases), false}});
}

void Generator::every_destroyed() {
    for (unsigned size : {4, 8, 16, 24})
        for (Special copy : {Special::Implicit, Special::UserProvided})
            for (Special move : {Special::Implicit, Special::UserProvided}) {
                Record* r = start(Tag::Struct);
                r->dtor = Special::UserProvided;
                r->copy_ctor = copy;
                r->move_ctor = move;
                add_field(*r, context_.array(context_.scalar(TypeKind::Int), size / 4));
                finish(r);
            }
}

void Generator::every_copied() {
    const QualType real = context_.scalar(TypeKind::Float);
    const QualType types[] = {context_.scalar(TypeKind::Int), real, context_.scalar(TypeKind::Double), context_.vector(real, 4)};
    for (QualType type : types)
        for (unsigned form = 0; form < 6; ++form) {
            Record* r = start(Tag::Struct);
            if (form < 4) r->copy_ctor = Special::UserProvided;
            if (form >= 2) r->dtor = Special::UserProvided;
            for (unsigned i = 0; i <= form % 2; ++i) add_field(*r, type);
            finish(r);
            if (form >= 2) continue;
            Record* holder = start(Tag::Struct);
            add_field(*holder, context_.record(r));
            finish(holder);
        }
}

void Generator::every_almost_plain() {
    const QualType integer = context_.scalar(TypeKind::Int);
    for (Tag tag : {Tag::Struct, Tag::Union}) {
        for (Access access : {Access::Private, Access::Protected}) {
            Record* named = start(tag);
            add_field(*named, integer);
            named->fields.back().access = access;
            finish(named);
            for (unsigned width : {0, 4})
                for (bool first : {false, true}) {
                    Record* r = start(tag);
                    for (bool nameless : {first, !first}) {
                        add_field(*r, integer);
                        if (!nameless) continue;
                        Field& f = r->fields.back();
                        f.name.clear();
                        f.is_bitfield = true;
                        f.bit_width = width;
                        f.access = access;
                    }
                    finish(r);
                }
        }
        // A written move takes the copies away, so those are written as well.
        const auto with = [&](Special Record::* member, Special value) {
            Record* r = start(tag);
            if (member == &Record::move_ctor || member == &Record::move_assign)
                r->copy_ctor = r->copy_assign = Special::Defaulted;
            r->*member = value;
            add_field(*r, integer);
            finish(r);
        };
        for (Special value : {Special::Defaulted, Special::UserProvided, Special::Deleted})
            for (Special Record::* member : {&Record::default_ctor, &Record::copy_ctor, &Record::move_ctor,
                                             &Record::copy_assign, &Record::move_assign, &Record::dtor})
                with(member, value);
        for (Record* r : every_other_ctor(tag)) finish(r);
    }
}

void Generator::every_small_hierarchy() {
    // One class twice, each time overriding the same function of a virtual base that is there once.
    Record* shared = start(Tag::Struct);
    add_virtual(*shared, 0);
    finish(shared);
    Record* overrider = start(Tag::Struct);
    add_base(*overrider, shared, true);
    add_virtual(*overrider, 0);
    finish(overrider);
    Record* sides[2];
    for (Record*& side : sides) {
        side = start(Tag::Struct);
        add_base(*side, overrider, false);
        add_field(*side, context_.scalar(TypeKind::Int));
        finish(side);
    }
    for (bool structor : {false, true}) {
        Record* both = start(Tag::Struct);
        for (const Record* side : sides) add_base(*both, side, false);
        if (structor) both->default_ctor = Special::UserProvided;
        finish(both);
    }
    // The same with a class on one side that overrides it again, itself or in a base, or with a pure function.
    std::vector<const Record*> again(1, sides[0]);
    for (bool pure : {false, true}) {
        Record* r = start(Tag::Struct);
        add_base(*r, overrider, false);
        add_virtual(*r, 0)->is_pure = pure;
        add_field(*r, context_.scalar(TypeKind::Int));
        if (finish(r)) again.push_back(r);
    }
    Record* below = start(Tag::Struct);
    add_base(*below, again[1], false);
    add_field(*below, context_.scalar(TypeKind::Int));
    if (finish(below)) again.push_back(below);
    for (const Record* first : again)
        for (const Record* second : again)
            for (bool is_virtual : {false, true}) {
                if (first == second || (first == below && second == again[1]) || (first == again[1] && second == below)) continue;
                Record* both = start(Tag::Struct);
                add_base(*both, first, is_virtual);
                add_base(*both, second, false);
                finish(both);
            }

    std::vector<const Record*> leaves;
    for (int shape = 0; shape < 5; ++shape) {
        Record* r = start(Tag::Struct);
        if (shape >= 3) add_virtual(*r, 0);
        if (shape == 1 || shape == 4) add_field(*r, context_.scalar(TypeKind::Int));
        if (shape == 2) { // not plain data, and with tail padding that a derived class may reuse
            add_field(*r, context_.scalar(TypeKind::LongLong));
            add_field(*r, context_.scalar(TypeKind::Char));
            r->default_ctor = Special::UserProvided;
        }
        if (finish(r)) leaves.push_back(r);
    }
    // Two nearly empty virtual bases, one of them already the primary base of a class that is not nearly empty.
    Record* nearly_empty[2];
    for (unsigned i = 0; i < 2; ++i) {
        nearly_empty[i] = start(Tag::Struct);
        add_virtual(*nearly_empty[i], i);
        finish(nearly_empty[i]);
    }
    Record* taker = start(Tag::Struct);
    add_base(*taker, nearly_empty[0], true);
    add_field(*taker, context_.scalar(TypeKind::Int));
    finish(taker);
    for (const Record* first : {taker, nearly_empty[1]}) {
        Record* r = start(Tag::Struct);
        add_base(*r, first, true);
        add_base(*r, first == taker ? nearly_empty[1] : taker, true);
        finish(r);
    }
    // What the derived class adds: nothing, a field, a new virtual function, or an override.
    const auto derive = [&](const Record* a, bool a_virtual, const Record* b, bool b_virtual, int adds) -> const Record* {
        Record* r = start(Tag::Struct);
        add_base(*r, a, a_virtual);
        if (b) add_base(*r, b, b_virtual);
        if (adds == 1) add_field(*r, context_.scalar(TypeKind::Char));
        if (adds == 2) add_virtual(*r, 1);
        if (adds == 3) {
            add_virtual(*r, 0);
            r->default_ctor = Special::UserProvided; // makes room for a vtordisp
        }
        return finish(r) ? r : nullptr;
    };
    std::vector<const Record*> middles;
    for (const Record* a : leaves)
        for (bool a_virtual : {false, true})
            for (int adds = 0; adds < 4; ++adds) {
                const Record* r = derive(a, a_virtual, nullptr, false, adds);
                if (r && adds < 2) middles.push_back(r);
                for (const Record* b : leaves)
                    for (bool b_virtual : {false, true})
                        if (a != b) derive(a, a_virtual, b, b_virtual, adds);
            }
    for (const Record* a : middles)
        for (const Record* b : middles)
            for (bool b_virtual : {false, true})
                if (a != b) derive(a, false, b, b_virtual, b_virtual ? 1 : 3);
    // What each special member does over a virtual base: Microsoft's vtordisp depends on it, and in an abstract class the
    // virtual base may not count.
    const Record* polymorphic = nullptr;
    for (const Record* leaf : leaves)
        if (!leaf->methods.empty()) polymorphic = leaf;
    for (Special Record::*special : kSpecials)
        for (Special written : kWritten) {
            Record* r = start(Tag::Struct);
            add_base(*r, polymorphic, true);
            add_virtual(*r, 0);
            r->*special = written;
            finish(r);
            Record* base = start(Tag::Struct);
            add_field(*base, context_.scalar(TypeKind::Int));
            base->*special = written;
            if (!finish(base)) continue;
            const Record* abstract = nullptr;
            for (bool pure : {true, false}) { // the second overrides what the first declares
                Record* d = start(Tag::Struct);
                add_base(*d, pure ? base : abstract, pure);
                add_virtual(*d, 0)->is_pure = pure;
                if (!finish(d)) break;
                abstract = d;
            }
        }
}

void Generator::every_moved_part() {
    const bool msvc = abi_.target.compiler == Compiler::Msvc; // has no packed
    const auto make = [&](std::initializer_list<const Record*> bases, std::initializer_list<QualType> fields) {
        Record* r = start(Tag::Struct);
        for (const Record* b : bases) add_base(*r, b, false);
        for (QualType type : fields) add_field(*r, type);
        finish(r);
        return static_cast<const Record*>(r);
    };
    const QualType character = context_.scalar(TypeKind::Char);
    const Record *empty = make({}, {}), *other = make({empty}, {}), *third = make({empty}, {});
    const Record *front = make({other}, {character}), *numbers = make({}, {character, character, character});
    const Record* const parts[] = {make({empty}, {character}), make({empty}, {context_.scalar(TypeKind::Short), character}),
                                   make({empty}, {context_.scalar(TypeKind::Int)}), make({empty}, {context_.scalar(TypeKind::Double)}),
                                   third};
    // What is in front: the empty class at 0, that and a byte, three bytes and the empty class behind them.
    const std::vector<std::vector<const Record*>> fronts = {{other}, {front}, {numbers, other}};
    for (const Record* part : parts)
        for (const std::vector<const Record*>& bases : fronts)
            for (unsigned pack = 0; pack < 5; ++pack) // #pragma pack(1), (2), (4) and packed
                for (int shape = 0; shape < 6; ++shape) { // a field, one with alignas, an array, behind a byte, a base, a virtual one
                    if (msvc && pack == 4) continue;
                    Record* r = start(Tag::Struct);
                    r->packed = pack == 4;
                    r->pack = pack && pack < 4 ? 1u << (pack - 1) : 0;
                    for (const Record* b : bases) add_base(*r, b, false);
                    if (shape >= 4) add_base(*r, part, shape == 5);
                    if (shape == 3) add_field(*r, character);
                    if (shape < 4) add_field(*r, shape == 2 ? context_.array(context_.record(part), 2) : context_.record(part));
                    if (shape == 1) r->fields.back().align = 8;
                    add_field(*r, character);
                    finish(r);
                }
}

void Generator::every_small_packing() {
    const bool msvc = abi_.target.compiler == Compiler::Msvc; // has no packed
    const bool wide = abi_.facts.cxx_abi == CxxAbi::Itanium && abi_.facts.bitfields != BitFields::MicrosoftByClang;
    const auto holder = [&](bool plain, bool packed) {
        Record* r = start(Tag::Struct);
        if (!plain) r->default_ctor = Special::UserProvided;
        r->packed = packed && !msvc;
        add_field(*r, context_.scalar(TypeKind::Int));
        add_field(*r, context_.scalar(TypeKind::Char));
        finish(r);
        return r;
    };
    const Record* plain = holder(true, false);
    const Record* ours = holder(false, false);
    const Record* ours_packed = holder(false, true);
    Record* empty = start(Tag::Struct);
    empty->align = 4;
    finish(empty);
    struct Shape {
        QualType type;
        int width; // -1: not a bit-field
    };
    std::vector<Shape> shapes = {{context_.scalar(TypeKind::Char), -1}, {context_.scalar(TypeKind::Int), -1},
                                 {context_.record(plain), -1}, {context_.record(ours), -1},
                                 {context_.record(ours_packed), -1}, {context_.array(context_.record(ours), 2), -1},
                                 {context_.scalar(TypeKind::Int), 5}, {context_.scalar(TypeKind::LongLong), 33}};
    if (wide)
        for (int width : {40, 70, 130}) shapes.push_back({context_.scalar(TypeKind::Int), width});
    const Record* const bases[] = {nullptr, ours, empty};
    const bool by_gcc_there = abi_.target.compiler == Compiler::Gcc && abi_.target.os == OS::Windows; // see every_small_bitfield
    for (unsigned pack = 0; pack < 4; ++pack) // packed or not, with and without #pragma pack(2)
        for (const Record* base : bases)
            for (const Shape& a : shapes)
                for (const Shape& b : shapes) {
                    if ((msvc && pack % 2) || (base && &b != &shapes[0])) continue; // a base with the first of them only
                    if (by_gcc_there && pack % 2 && std::max(a.width, b.width) > 33) continue; // wider than their type
                    Record* r = start(Tag::Struct);
                    r->packed = pack % 2 != 0;
                    r->pack = pack / 2 * 2;
                    if (base) add_base(*r, base, false);
                    for (const Shape* s : {&a, &b}) {
                        add_field(*r, s->type);
                        r->fields.back().is_bitfield = s->width >= 0;
                        if (s->width >= 0) r->fields.back().bit_width = static_cast<unsigned>(s->width);
                    }
                    finish(r);
                }
    // The unit of the last bit-field reaches over the virtual base.
    Record* data = start(Tag::Struct);
    add_field(*data, context_.scalar(TypeKind::Char));
    finish(data);
    Record* reaches = start(Tag::Struct);
    reaches->pack = 1;
    add_base(*reaches, data, true);
    add_field(*reaches, context_.scalar(TypeKind::Char));
    for (unsigned width : {6, 0}) {
        add_field(*reaches, context_.scalar(TypeKind::Int));
        reaches->fields.back().is_bitfield = true;
        reaches->fields.back().bit_width = width;
        if (!width) reaches->fields.back().name.clear();
    }
    finish(reaches);
    if (!msvc) { // packed with a field that GCC cannot pack, in a packed class
        Record* inner = start(Tag::Struct);
        inner->packed = true;
        add_field(*inner, context_.record(ours));
        finish(inner);
        Record* outer = start(Tag::Struct);
        outer->packed = true;
        add_field(*outer, context_.scalar(TypeKind::Char));
        add_field(*outer, context_.record(inner));
        finish(outer);
    }
    Record* initialized = start(Tag::Struct);
    add_field(*initialized, context_.scalar(TypeKind::Int));
    initialized->fields[0].has_initializer = true;
    add_field(*initialized, context_.scalar(TypeKind::Char));
    if (!finish(initialized)) return;
    Record* above = start(Tag::Struct);
    add_base(*above, initialized, false);
    add_field(*above, context_.scalar(TypeKind::Char));
    finish(above);
}

void Generator::every_small_overlap() {
    Record* empty = start(Tag::Struct);
    finish(empty);
    Record* aligned = start(Tag::Struct);
    aligned->align = 4;
    finish(aligned);
    Record* data = start(Tag::Struct); // not plain data, and with tail padding
    data->default_ctor = Special::UserProvided;
    add_field(*data, context_.scalar(TypeKind::Int));
    add_field(*data, context_.scalar(TypeKind::Char));
    finish(data);
    const auto add = [&](Record& r, unsigned shape) {
        const QualType types[] = {context_.record(empty), context_.scalar(TypeKind::Char), context_.scalar(TypeKind::Int),
                                  context_.scalar(TypeKind::Int), context_.record(aligned),
                                  context_.scalar(TypeKind::Int), context_.scalar(TypeKind::Int)};
        add_field(r, types[shape]);
        Field& f = r.fields.back();
        f.no_unique_address = shape == 0 || shape == 4;
        f.is_bitfield = shape == 3 || shape > 4;
        if (shape == 3 || shape == 6) f.bit_width = 3;
        if (shape > 4) f.name.clear();
    };
    // One that is not empty but has tail padding, where #pragma pack leaves the class without its own.
    Record* wide = start(Tag::Struct);
    wide->default_ctor = Special::UserProvided;
    add_field(*wide, context_.scalar(TypeKind::LongLong));
    add_field(*wide, context_.scalar(TypeKind::Char));
    finish(wide);
    for (unsigned pack : {0u, 1u, 2u, 4u})
        for (bool more : {false, true}) {
            Record* r = start(Tag::Struct);
            r->pack = pack;
            add_field(*r, context_.scalar(TypeKind::Char));
            add_field(*r, context_.record(wide));
            r->fields.back().no_unique_address = true;
            if (more) add_field(*r, context_.scalar(TypeKind::Char));
            finish(r);
        }
    Record* holder = start(Tag::Struct); // empty, and still a class with a field
    add(*holder, 0);
    finish(holder);
    Record* above = start(Tag::Struct);
    add_base(*above, holder, false);
    finish(above);
    const Record* const bases[] = {nullptr, empty, data, holder, above};
    // An empty field that is made of others, before, after and without a field with data.
    Record* both = start(Tag::Struct);
    add_base(*both, empty, false);
    add_base(*both, aligned, false);
    finish(both);
    // One whose empty virtual base cannot be at the start, so that it lies behind the data.
    Record* outside = start(Tag::Struct);
    add_base(*outside, both, false);
    add_base(*outside, empty, true);
    finish(outside);
    Record* follows = start(Tag::Struct);
    add_field(*follows, context_.record(outside));
    follows->fields[0].no_unique_address = true;
    add_field(*follows, context_.scalar(TypeKind::Char));
    finish(follows);
    // An empty field at the start, on top of a base with data. Clang moves it, too, when the vbtable pointer goes in.
    Record* other = start(Tag::Struct);
    add_field(*other, context_.scalar(TypeKind::Int));
    finish(other);
    Record* on_top = start(Tag::Struct);
    add_base(*on_top, data, false);
    add_base(*on_top, other, true);
    add_field(*on_top, context_.record(empty));
    on_top->fields[0].no_unique_address = true;
    add_field(*on_top, context_.scalar(TypeKind::Int));
    finish(on_top);
    // Classes with a vtable pointer and otherwise only empty objects, some of them not at the start of theirs.
    Record* one = start(Tag::Struct);
    add_field(*one, context_.record(empty));
    one->fields[0].no_unique_address = true;
    finish(one);
    Record* two = start(Tag::Struct);
    add_base(*two, one, false);
    add_field(*two, context_.record(one));
    two->fields[0].no_unique_address = true;
    finish(two);
    Record* pointer = start(Tag::Struct);
    add_virtual(*pointer, 1);
    finish(pointer);
    for (int shape = 0; shape < 4; ++shape) {
        Record* nearly = start(Tag::Struct);
        if (shape < 2) add_base(*nearly, two, false);
        if (shape == 1) add_base(*nearly, pointer, false);
        else add_virtual(*nearly, 0);
        for (int i = 0; shape >= 2 && i < shape - 1; ++i) {
            add_field(*nearly, context_.record(shape == 2 ? two : empty));
            nearly->fields.back().no_unique_address = true;
        }
        if (!finish(nearly)) continue;
        Record* r = start(Tag::Struct);
        add_base(*r, nearly, true);
        add_field(*r, context_.scalar(TypeKind::LongLong));
        finish(r);
    }
    for (const Record* base : {static_cast<const Record*>(nullptr), static_cast<const Record*>(empty)})
        for (unsigned shape = 0; shape < 3; ++shape) { // an array of empty objects takes room
            Record* r = start(Tag::Struct);
            if (base) add_base(*r, base, false);
            if (shape == 1) add_field(*r, context_.scalar(TypeKind::Int));
            add_field(*r, context_.array(context_.record(empty), 2));
            r->fields.back().no_unique_address = true;
            if (shape == 2) add_field(*r, context_.scalar(TypeKind::Int));
            if (!finish(r) || shape) continue;
            for (int as = 0; as < 5; ++as) { // a base alone, after another, virtual; a field like it, last and first
                Record* below = start(Tag::Struct);
                if (as == 1) add_base(*below, empty, false);
                if (as < 3) add_base(*below, r, as == 2);
                if (as < 4) add_field(*below, context_.scalar(TypeKind::Char));
                if (as >= 3) {
                    add_field(*below, context_.record(r));
                    below->fields.back().no_unique_address = true;
                }
                if (as == 4) add_field(*below, context_.scalar(TypeKind::Char));
                finish(below);
            }
        }
    Record* nothing = start(Tag::Union);
    finish(nothing);
    Record* little = start(Tag::Union);
    add(*little, 0);
    finish(little);
    for (const Record* base : bases)
        for (const Record* inner : {holder, above, both, nothing, little})
            for (unsigned shape = 0; shape < 3; ++shape) {
                Record* r = start(Tag::Struct);
                if (base) add_base(*r, base, false);
                if (shape == 1) add_field(*r, context_.scalar(TypeKind::Int));
                add_field(*r, context_.record(inner));
                r->fields.back().no_unique_address = true;
                if (shape == 2) add_field(*r, context_.scalar(TypeKind::Int));
                finish(r);
            }
    for (const Record* base : bases)
        for (unsigned length = 1; length <= (base ? 2u : 4u); ++length) {
            const unsigned shapes = length < 4 ? 7 : 4; // the last three only in shorter classes
            unsigned all = 1;
            for (unsigned i = 0; i < length; ++i) all *= shapes;
            for (unsigned n = 0; n < all; ++n) {
                Record* r = start(Tag::Struct);
                if (base) add_base(*r, base, false);
                for (unsigned i = 0, rest = n; i < length; ++i, rest /= shapes) add(*r, rest % shapes);
                if (!finish(r) || length > 2) continue;
                Record* derived = start(Tag::Struct); // in the tail padding, unless the class is plain data
                add_base(*derived, r, false);
                add_field(*derived, context_.scalar(TypeKind::Char));
                finish(derived);
            }
        }
}

void Generator::every_overlapping_type(bool few) {
    const bool gcc = abi_.target.compiler == Compiler::Gcc;
    const QualType letter = context_.scalar(TypeKind::Char), integer = context_.scalar(TypeKind::Int);
    Record* empty = start(Tag::Struct);
    finish(empty);
    Record* data = start(Tag::Struct); // not plain data, and with tail padding
    data->default_ctor = Special::UserProvided;
    add_field(*data, integer);
    add_field(*data, letter);
    finish(data);
    FunctionType method;
    method.result = integer;
    const QualType vector = context_.vector(context_.scalar(TypeKind::Float), 4);
    std::vector<QualType> types = {integer, letter, context_.scalar(TypeKind::Float), context_.scalar(TypeKind::Double),
                                   context_.pointer(integer), context_.member_pointer(data, integer),
                                   context_.member_pointer(data, context_.function(method)), vector,
                                   context_.array(integer, 2), context_.array(context_.scalar(TypeKind::Float), 2),
                                   context_.array(context_.record(empty), 2), context_.array(context_.record(data), 2)};
    for (const Enum* e : enums_) types.push_back(context_.enumeration(e));
    if (!few) {
        types.push_back(context_.array(vector, 2));
        types.push_back(context_.array(context_.array(context_.record(empty), 1), 1));
        types.push_back(context_.lvalue_ref(integer));
        Record* nameless = start(Tag::Struct);
        add_field(*nameless, integer);
        nameless->fields[0].is_bitfield = true;
        nameless->fields[0].bit_width = 5;
        nameless->fields[0].name.clear();
        Record* holder = start(Tag::Struct); // empty because of the attribute
        add_field(*holder, context_.record(empty));
        holder->fields[0].no_unique_address = true;
        for (Record* r : {nameless, holder}) {
            if (!finish(r)) continue;
            types.push_back(context_.record(r));
            types.push_back(context_.array(context_.record(r), 2));
        }
    }
    const auto add = [&](Record& r, QualType type, unsigned bits = 0) {
        add_field(r, type);
        r.fields.back().no_unique_address = true;
        r.fields.back().is_bitfield = bits != 0;
        r.fields.back().bit_width = bits;
    };
    const auto surround = [&](const Record* part) { // a class below it and one with such a field
        if (few || !part) return;
        for (bool below : {true, false}) {
            if (below && part->tag == Tag::Union) continue;
            Record* r = start(Tag::Struct);
            if (below) add_base(*r, part, false);
            else add(*r, context_.record(part));
            add_field(*r, letter);
            finish(r);
        }
    };
    for (const QualType& type : types)
        for (unsigned shape = 0; shape < (few ? 3u : 11u); ++shape) {
            if (shape == 10 && is_reference(type)) continue; // no field of a union
            Record* r = start(shape == 10 ? Tag::Union : Tag::Struct);
            if (shape == 4) add_base(*r, empty, false);
            if (shape == 5) add_base(*r, data, false);
            if (shape == 6) r->pack = 2;
            if (shape == 7) add_virtual(*r, 0);
            if (shape == 8) add(*r, context_.record(empty));
            if (shape == 9) add_field(*r, integer), r->fields.back().is_bitfield = true, r->fields.back().bit_width = 3;
            if (shape == 2 || shape == 3 || shape == 6 || shape == 10) add_field(*r, few ? integer : letter);
            add(*r, type);
            if (shape == 1) add(*r, type);
            if (shape == 4) add_field(*r, context_.record(empty));
            if (shape == 8) add(*r, context_.record(empty));
            if (shape && shape != 10 && !few) add_field(*r, letter);
            surround(finish(r) ? r : nullptr);
        }
    if (!gcc || few) return; // the others take none on a bit-field
    for (unsigned bits : {3u, 17u}) {
        Record* r = start(Tag::Struct);
        add_field(*r, letter);
        add(*r, integer, bits);
        surround(finish(r) ? r : nullptr);
    }
}

void Generator::every_base_in_field() {
    Record* empty = start(Tag::Struct);
    finish(empty);
    Record* above = start(Tag::Struct);
    add_base(*above, empty, false);
    finish(above);
    const auto holder = [&](const Record* type, bool after_int, bool overlapping, Tag tag) {
        Record* r = start(tag);
        if (after_int) add_field(*r, context_.scalar(TypeKind::Int));
        add_field(*r, context_.record(type));
        r->fields.back().no_unique_address = overlapping;
        return finish(r) ? r : empty;
    };
    std::vector<QualType> types = {context_.record(empty), context_.record(above), context_.array(context_.record(empty), 2),
                                   context_.record(holder(above, false, false, Tag::Struct))};
    for (unsigned shape = 0; shape < 5; ++shape) {
        const Record* inner = holder(empty, (shape & 1) != 0, (shape & 2) != 0, shape == 4 ? Tag::Union : Tag::Struct);
        types.push_back(context_.record(inner));
        types.push_back(context_.record(holder(inner, false, (shape & 2) != 0, Tag::Struct)));
        if (shape == 4) continue;
        Record* derived = start(Tag::Struct);
        add_base(*derived, inner, false);
        finish(derived);
        types.push_back(context_.record(derived));
    }
    every_row_of_empties(empty, above, types[4].type->record);
    for (const Record* base : {empty, above})
        for (const QualType& type : types) {
            for (unsigned shape = 0; shape < 6; ++shape) { // alone, after a field, after an unnamed bit-field
                Record* r = start(Tag::Struct);
                add_base(*r, base, false);
                if (shape > 1) add_field(*r, context_.scalar(TypeKind::Int));
                if (shape > 3) {
                    r->fields[0].is_bitfield = true;
                    r->fields[0].bit_width = 3;
                    r->fields[0].name.clear();
                }
                add_field(*r, type);
                r->fields.back().no_unique_address = (shape & 1) && type.type->kind == TypeKind::Record;
                finish(r);
            }
            const Record* other = type.type->kind == TypeKind::Record ? type.type->record : nullptr;
            if (!other || other == base || other->tag == Tag::Union) continue;
            Record* r = start(Tag::Struct); // in another base
            add_base(*r, base, false);
            add_base(*r, other, false);
            finish(r);
        }
}

void Generator::every_row_of_empties(const Record* empty, const Record* above, const Record* holder) {
    const QualType types[] = {context_.record(empty),  context_.record(above), context_.record(empty),
                              context_.record(above),  context_.record(holder), context_.record(holder),
                              context_.array(context_.record(empty), 2), context_.scalar(TypeKind::Int)};
    const Record* const bases[] = {nullptr, empty, above};
    for (const Record* base : bases)
        for (unsigned length = 2; length <= (base ? 2u : 3u); ++length)
            for (unsigned n = 0; n < (1u << (3 * length)); ++n) {
                Record* r = start(Tag::Struct);
                if (base) add_base(*r, base, false);
                bool overlapping = false;
                for (unsigned i = 0; i < length; ++i) {
                    const unsigned shape = n >> (3 * i) & 7;
                    add_field(*r, types[shape]);
                    r->fields.back().no_unique_address = shape < 2 || shape == 4;
                    overlapping |= shape < 2 || shape == 4;
                }
                if (overlapping) finish(r);
            }
}

void Generator::every_pair_of_empties() {
    std::vector<const Record*> firsts, seconds;
    Record* last = start(Tag::Struct); // does not end with something empty where a vector is a class
    Record* inside = start(Tag::Struct);
    finish(inside);
    add_field(*last, context_.record(inside));
    add_field(*last, context_.vector(context_.scalar(TypeKind::Float), 4));
    finish(last);
    firsts.push_back(last);
    for (unsigned overlapping = 0; overlapping < 2; ++overlapping) {
        const Record* inner[2];
        for (const Record*& part : inner) {
            Record* empty = start(Tag::Struct);
            if (overlapping) {
                Record* type = start(Tag::Struct);
                finish(type);
                add_field(*empty, context_.record(type));
                empty->fields[0].no_unique_address = true;
            }
            finish(empty);
            part = empty;
        }
        // One that is empty, one above it, and one that ends or starts with something empty.
        for (unsigned side = 0; side < 2; ++side) {
            std::vector<const Record*>& out = side ? seconds : firsts;
            out.push_back(inner[side]);
            Record* above = start(Tag::Struct);
            add_base(*above, inner[side], false);
            finish(above);
            out.push_back(above);
            Record* more = start(Tag::Struct);
            if (side) add_base(*more, inner[side], false);
            add_field(*more, context_.scalar(TypeKind::Int));
            if (!side) add_field(*more, context_.record(inner[side]));
            finish(more);
            out.push_back(more);
        }
    }
    for (const Record* first : firsts)
        for (const Record* second : seconds)
            for (unsigned shape = 0; shape < 16; ++shape) {
                Record* r = start(Tag::Struct);
                add_base(*r, first, (shape & 1) != 0);
                add_base(*r, second, (shape & 2) != 0);
                if (shape & 4) add_field(*r, context_.scalar(TypeKind::Char));
                if (shape & 8) add_virtual(*r, 0);
                finish(r);
            }
}

void Generator::every_small_bitfield() {
    struct Shape {
        TypeKind kind;
        int width; // -1: not a bit-field
    };
    const Shape shapes[] = {{TypeKind::Char, -1}, {TypeKind::Int, -1},    {TypeKind::Char, 3}, {TypeKind::Short, 9},
                            {TypeKind::Int, 5},   {TypeKind::Int, 30},    {TypeKind::Int, 0},  {TypeKind::LongLong, 33},
                            {TypeKind::Bool, 1},  {TypeKind::LongLong, 0}};
    const auto add = [&](Record& r, const Shape& shape) {
        add_field(r, context_.scalar(shape.kind));
        Field& f = r.fields.back();
        f.is_bitfield = shape.width >= 0;
        if (f.is_bitfield) f.bit_width = static_cast<unsigned>(shape.width);
        if (!shape.width) f.name.clear();
    };
    for (Tag tag : {Tag::Struct, Tag::Union})
        for (const Shape& a : shapes)
            for (const Shape& b : shapes) {
                Record* two = start(tag);
                add(*two, a);
                add(*two, b);
                finish(two);
                if (tag == Tag::Union) continue;
                Record* ours = start(tag); // not plain data: what follows may start in its last unit
                ours->default_ctor = Special::UserProvided;
                add(*ours, a);
                add(*ours, b);
                if (finish(ours))
                    for (int as = 0; as < 3; ++as) {
                        Record* r = start(tag);
                        if (as == 0) add_base(*r, ours, false);
                        else add_field(*r, context_.record(ours));
                        if (as) r->fields.back().no_unique_address = true;
                        add(*r, shapes[as == 2 ? 2 : 0]);
                        finish(r);
                    }
                for (const Shape& c : shapes) {
                    Record* three = start(tag);
                    add(*three, a);
                    add(*three, b);
                    add(*three, c);
                    finish(three);
                }
            }
    const bool can_be_wide = abi_.facts.cxx_abi == CxxAbi::Itanium && abi_.facts.bitfields != BitFields::MicrosoftByClang;
    // GCC for Windows: in a packed class, bit-fields wider than their type and fields with alignas after any are declined.
    const bool by_gcc_there = abi_.target.compiler == Compiler::Gcc && abi_.target.os == OS::Windows;
    if (abi_.facts.cxx_abi == CxxAbi::Itanium)
        for (bool packed : {true, false})
            for (const Shape& bits : {Shape{TypeKind::LongLong, 24}, Shape{TypeKind::UInt, 24}, Shape{TypeKind::Int, 5}})
                for (int before : {3, 4})
                    for (unsigned align : {0, 2, 4}) {
                        Record* r = start(Tag::Struct);
                        r->packed = packed;
                        add_field(*r, context_.array(context_.scalar(TypeKind::Char), before));
                        add(*r, bits);
                        add_field(*r, context_.scalar(align == 2 ? TypeKind::Short : TypeKind::Int));
                        r->fields.back().align = align;
                        finish(r, !packed || !align || !by_gcc_there);
                    }
    if (can_be_wide)
        for (bool packed : {true, false}) {
            Record* r = start(Tag::Struct);
            r->packed = packed;
            for (const Shape& s : {Shape{TypeKind::ULongLong, 67}, Shape{TypeKind::UChar, 107}, Shape{TypeKind::UChar, 2}}) add(*r, s);
            add_field(*r, context_.array(context_.scalar(TypeKind::Long), 3));
            add(*r, Shape{TypeKind::ULong, 6});
            finish(r, !packed || !by_gcc_there);
        }
    // Wider than its type, before a field with alignment of its own, at every distance from a multiple of that.
    if (can_be_wide) {
        Record* pair = start(Tag::Struct);
        pair->align = 2;
        add_field(*pair, context_.scalar(TypeKind::Char));
        finish(pair);
        for (const Shape& wide : {Shape{TypeKind::Char, 12}, Shape{TypeKind::Char, 20}, Shape{TypeKind::Char, 37},
                                  Shape{TypeKind::Char, 40}, Shape{TypeKind::Int, 37}})
            for (QualType type : {context_.scalar(TypeKind::Char), context_.scalar(TypeKind::Short), context_.record(pair)})
                for (int before = 0; before < 4; ++before)
                    for (int kind = 0; kind < 6; ++kind) { // alignment none, 2, 4; packed
                        if (kind % 2 && by_gcc_there) continue;
                        Record* r = start(Tag::Struct);
                        r->packed = kind % 2;
                        if (before) add_field(*r, context_.array(context_.scalar(TypeKind::Char), before));
                        add(*r, wide);
                        add_field(*r, type);
                        r->fields.back().align = kind / 2 * 2;
                        add(*r, shapes[0]);
                        finish(r);
                    }
    }
    // Wider than its type, at the end of a class that is not plain data: what follows may start in its padding.
    if (can_be_wide)
        for (const Shape& a : shapes)
            for (const Shape& wide : {Shape{TypeKind::Char, 20}, Shape{TypeKind::Short, 80}, Shape{TypeKind::Int, 40},
                                      Shape{TypeKind::LongLong, 130}})
                for (int kind = 0; kind < 4; ++kind) { // plain, packed, #pragma pack(2), a union
                    if (kind == 1 && by_gcc_there) continue;
                    Record* ours = start(kind == 3 ? Tag::Union : Tag::Struct);
                    ours->default_ctor = Special::UserProvided;
                    ours->packed = kind == 1;
                    ours->pack = kind == 2 ? 2 : 0;
                    add(*ours, a);
                    add(*ours, wide);
                    if (!finish(ours)) continue;
                    for (bool as_field : {false, true}) {
                        if (kind == 3 && !as_field) continue; // a union is no base
                        Record* r = start(Tag::Struct);
                        if (as_field) add_field(*r, context_.record(ours));
                        else add_base(*r, ours, false);
                        if (as_field) r->fields.back().no_unique_address = true;
                        add(*r, shapes[0]);
                        finish(r);
                    }
                }
    // Empty classes with alignment from alignas, their own or a base's, and from a bit-field.
    Record* four = start(Tag::Struct);
    four->align = 4;
    finish(four);
    for (bool inherited : {false, true}) {
        Record* aligned = start(Tag::Struct);
        if (inherited) add_base(*aligned, four, false);
        else aligned->align = 8;
        add(*aligned, shapes[inherited ? 9 : 6]);
        if (!finish(aligned)) continue;
        for (bool as_field : {false, true}) {
            Record* r = start(Tag::Struct);
            if (as_field) add_field(*r, context_.record(aligned));
            else add_base(*r, aligned, false);
            if (as_field) r->fields.back().no_unique_address = true;
            add(*r, shapes[0]);
            finish(r);
        }
    }
    // Whether the access of an unnamed one counts, and whether it is the first field.
    for (int width : {0, 3})
        for (bool first : {false, true}) {
            Record* r = start(Tag::Struct);
            for (bool nameless : {first, !first}) {
                add(*r, Shape{TypeKind::Int, nameless ? width : -1});
                if (!nameless) continue;
                r->fields.back().name.clear();
                r->fields.back().access = Access::Private;
            }
            finish(r);
        }
    // The same for plain data: only there is the room at the end not used by the class below.
    for (bool first : {false, true}) {
        Record* r = start(Tag::Struct);
        for (int part = 0; part < 3; ++part) {
            const bool nameless = part == (first ? 0 : 2);
            add(*r, nameless ? Shape{TypeKind::Int, 3} : Shape{part == (first ? 1 : 0) ? TypeKind::Int : TypeKind::Char, -1});
            if (!nameless) continue;
            r->fields.back().name.clear();
            r->fields.back().access = Access::Private;
        }
        if (!finish(r)) continue;
        Record* below = start(Tag::Struct);
        add_base(*below, r, false);
        add_field(*below, context_.scalar(TypeKind::Char));
        finish(below);
    }
    // Which of them make a class one with fields, for a class above it.
    std::vector<const Record*> bases;
    const Shape unnamed = {TypeKind::Int, 3};
    const auto add_unnamed = [&](Record& r) {
        add(r, unnamed);
        r.fields.back().name.clear();
    };
    for (int i = 0; i < 4; ++i) {
        Record* r = start(Tag::Struct);
        if (i == 0) add(*r, shapes[6]);
        if (i == 1) add_unnamed(*r);
        if (i == 2) add(*r, shapes[2]);
        if (finish(r)) bases.push_back(r);
    }
    for (const Record* a : bases)
        for (const Record* b : bases)
            for (int own = 0; own < 4; ++own) {
                Record* r = start(Tag::Struct);
                add_base(*r, a, false);
                if (a != b) add_base(*r, b, false);
                if (own == 1) add(*r, shapes[6]);
                if (own == 2) add_unnamed(*r);
                if (own == 3) add(*r, shapes[1]);
                finish(r);
            }
}

void Generator::every_unnamed() {
    const TypeKind Float = TypeKind::Float, Double = TypeKind::Double, Int = TypeKind::Int, Long = TypeKind::LongLong;
    struct Member {
        TypeKind kind;
        int width; // -1: not a bit-field, but a member with a name
    };
    const auto make = [&](Tag tag, const Record* inner, const std::vector<Member>& members) {
        Record* r = start(tag);
        for (const Member& m : members) {
            add_field(*r, context_.scalar(m.kind));
            if (m.width < 0) continue;
            Field& f = r->fields.back();
            f.is_bitfield = true;
            f.bit_width = static_cast<unsigned>(m.width);
            f.name.clear();
        }
        if (inner) add_field(*r, context_.record(inner));
        finish(r);
        return r;
    };
    const Record* alone = make(Tag::Struct, nullptr, {{Int, 3}});
    make(Tag::Struct, nullptr, {{Int, 0}});
    make(Tag::Struct, nullptr, {{Long, 40}, {Long, 40}});
    make(Tag::Struct, nullptr, {{Long, 64}, {Long, 64}, {Long, 64}});
    make(Tag::Union, nullptr, {{Int, 0}});
    make(Tag::Struct, nullptr, {{Float, -1}, {Int, 32}});
    make(Tag::Struct, nullptr, {{Int, 32}, {Float, -1}});
    make(Tag::Struct, nullptr, {{Float, -1}, {Int, 32}, {Float, -1}});
    make(Tag::Struct, nullptr, {{Float, -1}, {Int, 0}, {Float, -1}});
    make(Tag::Struct, nullptr, {{Double, -1}, {Long, 64}});
    make(Tag::Union, nullptr, {{Float, -1}, {Int, 3}});
    make(Tag::Union, nullptr, {{Int, 0}, {Double, -1}});
    make(Tag::Struct, alone, {});
    make(Tag::Union, alone, {{Float, -1}});
    Record* derived = start(Tag::Struct);
    add_base(*derived, alone, false);
    add_field(*derived, context_.scalar(Float));
    finish(derived);
}

void Generator::every_null() {
    for (TypeKind k : {TypeKind::Int, TypeKind::Double}) {
        Record* r = start(Tag::Struct);
        add_field(*r, context_.scalar(TypeKind::NullPtr));
        add_field(*r, context_.scalar(k));
        finish(r);
    }
}

void Generator::every_long_double() {
    const QualType wide = context_.scalar(TypeKind::LongDouble);
    const auto pair = [&](QualType a, QualType b) {
        Record* r = start(Tag::Union);
        add_field(*r, a);
        add_field(*r, b);
        finish(r);
        return context_.record(r);
    };
    const QualType doubles = context_.array(context_.scalar(TypeKind::Double), 2);
    const QualType longs = context_.array(context_.scalar(TypeKind::LongLong), 2);
    const QualType inner = pair(wide, context_.scalar(TypeKind::Char));
    for (QualType other : {wide, doubles, longs}) {
        const QualType middle = pair(inner, other);
        pair(other, inner);
        pair(middle, wide);
        pair(wide, middle);
    }
}

void Generator::every_odd_size() {
    for (bool behind : {false, true})
        for (unsigned size : {3, 5, 6, 7}) {
            Record* r = start(Tag::Struct);
            if (behind) add_field(*r, context_.scalar(TypeKind::LongLong));
            add_field(*r, context_.array(context_.scalar(TypeKind::UChar), size));
            finish(r);
        }
}

void Generator::every_aligned() {
    for (unsigned align : {16, 32, 64})
        for (TypeKind k : {TypeKind::Int, TypeKind::Double})
            for (bool full : {false, true}) {
                Record* r = start(Tag::Struct);
                r->align = align;
                const QualType type = context_.scalar(k);
                add_field(*r, full ? context_.array(type, align / (k == TypeKind::Int ? 4 : 8)) : type);
                finish(r);
                Record* derived = start(Tag::Struct);
                add_base(*derived, r, false);
                finish(derived);
            }
    // Two doubles of which the first is aligned, and one long double: both homogeneous, and both also as a base.
    for (TypeKind k : {TypeKind::Double, TypeKind::LongDouble}) {
        Record* r = start(Tag::Struct);
        add_field(*r, context_.scalar(k));
        if (k == TypeKind::Double) {
            r->fields[0].align = 16;
            add_field(*r, context_.scalar(k));
        }
        finish(r);
        Record* derived = start(Tag::Struct);
        add_base(*derived, r, false);
        finish(derived);
    }
    Record* empty = start(Tag::Struct);
    empty->align = 16;
    finish(empty);
    const auto wrap = [&](const Record* inner, bool as_base) {
        Record* r = start(Tag::Struct);
        if (as_base) add_base(*r, inner, false);
        else add_field(*r, context_.record(inner));
        if (inner == empty) {
            if (!as_base) r->fields[0].no_unique_address = true;
            for (int i = 0; i < 2; ++i) add_field(*r, context_.scalar(TypeKind::LongLong));
        }
        finish(r);
        return r;
    };
    for (bool as_base : {false, true}) {
        const Record* aligned = wrap(empty, as_base);
        for (bool again : {false, true}) wrap(aligned, again);
    }
}

void Generator::every_trivial_abi() {
    const QualType pointer = context_.pointer(context_.scalar(TypeKind::Int));
    const auto holder = [&](const Record* inner, Special dtor) {
        Record* r = start(Tag::Struct);
        r->dtor = dtor;
        r->default_ctor = Special::UserProvided;
        r->has_other_ctors = true;
        add_field(*r, context_.record(inner));
        finish(r);
    };
    Record* parts[3] = {}; // members: none, one that can be passed in registers, and one that cannot
    for (int i = 1; i < 3; ++i) {
        parts[i] = start(Tag::Struct);
        parts[i]->trivial_abi = i == 1;
        parts[i]->default_ctor = parts[i]->copy_ctor = parts[i]->dtor = Special::UserProvided;
        add_field(*parts[i], pointer);
        finish(parts[i]);
    }
    for (const Record* part : parts)
        for (int form = 0; form < 9; ++form)
            for (bool early : {false, true})
                for (Special dtor : {Special::Implicit, Special::UserProvided}) {
                    const Special kinds[] = {Special::Implicit, Special::UserProvided, Special::Deleted};
                    const Special copy = kinds[form / 3], move = kinds[form % 3];
                    if (early && (part || (copy != Special::UserProvided && move != Special::UserProvided))) continue;
                    Record* r = start(Tag::Struct);
                    r->trivial_abi = true;
                    r->default_ctor = Special::UserProvided;
                    r->copy_ctor = copy;
                    r->move_ctor = move;
                    r->dtor = dtor;
                    r->has_other_ctors = true; // all there is to make one that can neither be copied nor moved
                    add_field(*r, part ? context_.record(part) : pointer);
                    r->copies_defined_early = early;
                    if (!finish(r)) continue;
                    holder(r, Special::Implicit);
                    if (copy == move) holder(r, Special::UserProvided);
                }
}

void Generator::every_empty() {
    Record* nothing = start(Tag::Struct);
    finish(nothing);
    for (unsigned count : {3, 8, 9, 16, 17, 40}) {
        Record* r = start(Tag::Struct);
        add_field(*r, context_.array(context_.record(nothing), count));
        finish(r);
    }
    for (unsigned align : {16, 32}) {
        Record* r = start(Tag::Struct);
        r->align = align;
        finish(r);
    }
}

void Generator::every_empty_base_at_end() {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    const auto holding = [&](const Record* base, const Record* field, TypeKind data = TypeKind::Void) {
        Record* r = start(Tag::Struct);
        if (base) add_base(*r, base, false);
        if (field) add_field(*r, context_.record(field));
        if (data != TypeKind::Void) add_field(*r, context_.scalar(data));
        finish(r);
        return r;
    };
    const Record* empty = holding(nullptr, nullptr);
    const Record* above = holding(empty, nullptr);
    Record* overlapping = start(Tag::Struct);
    add_field(*overlapping, context_.record(empty));
    overlapping->fields[0].no_unique_address = true;
    finish(overlapping);
    Record* aligned = start(Tag::Struct);
    aligned->align = 4;
    add_base(*aligned, empty, false);
    finish(aligned);
    Record* row = start(Tag::Struct);
    add_field(*row, context_.array(context_.record(empty), 2));
    finish(row);
    const Record* lasts[] = {empty, above, holding(above, nullptr), overlapping, holding(overlapping, nullptr), aligned};
    const Record* firsts[] = {holding(nullptr, nullptr), above, holding(nullptr, empty), holding(empty, nullptr, TypeKind::Int),
                              holding(nullptr, empty, TypeKind::Int), holding(nullptr, nullptr, TypeKind::Char), row};
    for (const Record* first : firsts)
        for (const Record* last : lasts)
            for (int own = 0; first != last && own < 4; ++own) { // nothing, the empty class, the same as [[no_unique_address]], a char
                Record* r = start(Tag::Struct);
                add_base(*r, first, false);
                add_base(*r, last, false);
                if (own) add_field(*r, own == 3 ? context_.scalar(TypeKind::Char) : context_.record(empty));
                if (own == 2) r->fields[0].no_unique_address = true;
                finish(r);
            }
    // The same empty class in a virtual base of another base, or none of them there.
    const Record* data_only = holding(nullptr, nullptr, TypeKind::Int); // as a field it ends its class, so no gap follows
    for (const Record* deep : {holding(empty, data_only), holding(holding(nullptr, nullptr), data_only)}) {
        Record* middle = start(Tag::Struct);
        add_base(*middle, deep, true);
        add_field(*middle, context_.scalar(TypeKind::LongLong)); // so that the last base starts where the class ends
        finish(middle);
        for (const Record* last : lasts)
            for (int kind = 0; kind < 4; ++kind) { // the middle one virtual or not, with a vtable pointer or not
                Record* r = start(Tag::Struct);
                add_base(*r, middle, kind % 2 != 0);
                add_base(*r, last, false);
                if (kind / 2) add_virtual(*r, 0);
                finish(r);
            }
    }
    // An empty class that takes room has all of it as its data size, with what its alignment adds.
    Record* twice = start(Tag::Struct);
    for (int i = 0; i < 2; ++i) {
        add_field(*twice, context_.record(empty));
        twice->fields[i].no_unique_address = true;
    }
    finish(twice);
    for (const Record* base : {static_cast<const Record*>(overlapping), static_cast<const Record*>(twice)})
        for (unsigned align : {2, 4})
            for (bool field : {false, true}) {
                Record* r = start(Tag::Struct);
                r->align = align;
                add_base(*r, base, false);
                if (field) add_field(*r, context_.record(empty));
                if (field) r->fields[0].no_unique_address = true;
                finish(r);
            }
    // Where the vbtable pointer goes when a base with a vtable pointer is moved to the front.
    Record* dynamic = start(Tag::Struct);
    add_virtual(*dynamic, 0);
    add_field(*dynamic, context_.scalar(TypeKind::Int));
    finish(dynamic);
    const Record *shared = holding(nullptr, nullptr, TypeKind::Int), *longer = holding(nullptr, nullptr, TypeKind::LongLong);
    for (const Record* data : {above, longer})
        for (int order = 0; order < 3; ++order)
            for (int kind = 0; kind < 4; ++kind) { // __declspec(empty_bases), a field
                Record* r = start(Tag::Struct);
                r->empty_bases = kind & 1;
                if (order == 1) add_base(*r, shared, true);
                add_base(*r, data, false);
                if (order == 0) add_base(*r, shared, true);
                add_base(*r, dynamic, false);
                if (order == 2) add_base(*r, shared, true);
                if (kind & 2) add_field(*r, context_.scalar(TypeKind::Char));
                finish(r);
            }
}

// What Microsoft's compiler lets a base say about the empty overlapping fields of a class: its bit-fields and the empty
// classes in it, wherever they are.
void Generator::every_overlap_above_two_bases() {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    const auto overlap = [&](Record& r, const Record* type) {
        add_field(r, context_.record(type));
        r.fields.back().no_unique_address = true;
    };
    Record *a = start(Tag::Struct), *b = start(Tag::Struct), *fresh = start(Tag::Struct);
    for (Record* r : {a, b, fresh}) finish(r);
    Record* above_a = start(Tag::Struct);
    add_base(*above_a, a, false);
    finish(above_a);
    Record* holds_a = start(Tag::Struct);
    overlap(*holds_a, a);
    finish(holds_a);
    Record* data = start(Tag::Struct);
    add_field(*data, context_.scalar(TypeKind::Int));
    finish(data);
    Record* table = start(Tag::Struct);
    add_virtual(*table, 0);
    finish(table);
    Record* table_and_b = start(Tag::Struct);
    add_base(*table_and_b, table, false);
    overlap(*table_and_b, b);
    finish(table_and_b);
    Record* table_then_a = start(Tag::Struct);
    add_base(*table_then_a, table, false);
    add_base(*table_then_a, a, false);
    finish(table_then_a);
    struct Choice {
        const Record* record;
        bool with_a, with_b, has_room, has_table;
    };
    const Choice choices[] = {{nullptr, false, false, false, false}, {a, true, false, false, false},
                              {b, false, true, false, false},       {above_a, true, false, false, false},
                              {holds_a, true, false, false, false}, {data, false, false, true, false},
                              {table, false, false, true, true},    {table_and_b, false, true, true, true},
                              {table_then_a, true, false, true, true}};
    enum Part { Over, Int, Empty };
    const std::vector<Part> lists[] = {{Over}, {Over, Over}, {Over, Int}, {Int, Over, Int}, {Over, Int, Empty}};
    const Target& target = abi_.target;
    const unsigned cl = target.compiler == Compiler::Msvc ? target.compiler_major * 100 + target.compiler_minor : 0;
    for (const Choice& x : choices)
        for (const Choice& y : choices)
            for (int kinds = 0; kinds < 4; ++kinds) {
                const bool x_virtual = kinds % 2, y_virtual = kinds / 2;
                if (!x.record && (y.record || kinds)) continue;
                if (y.record ? x.record == y.record : y_virtual) continue; // C++ forbids the same base twice
                // Microsoft's compiler refuses a direct virtual base before one that inherits it the other way (C2584).
                if (x_virtual && y.record && inherits(*y.record, x.record, false)) continue;
                for (const Record* type : {fresh, a, b}) {
                    if ((type == a && !x.with_a && !y.with_a) || (type == b && !x.with_b && !y.with_b)) continue;
                    for (const std::vector<Part>& parts : lists) {
                        Record* r = start(Tag::Struct);
                        if (x.record) add_base(*r, x.record, x_virtual);
                        if (y.record) add_base(*r, y.record, y_virtual);
                        for (Part p : parts) {
                            if (p == Over) overlap(*r, type);
                            else add_field(*r, p == Int ? context_.scalar(TypeKind::Int) : context_.record(type));
                        }
                        // Where the library stops for cl: an ordinary field after such ones, above bases that take room. And from
                        // 19.50 on, with holds_a in a class with a table or virtual base, or such a field in a base: above a
                        // virtual one with a table, or from the third field on. One base with nothing after such fields is how
                        // libraries use them: that is answered.
                        const bool follows = parts.back() != Over, holds = x.record == holds_a || y.record == holds_a;
                        const bool dynamic = kinds || x.has_table || y.has_table;
                        const bool room = (y.record && !kinds) || (!x_virtual && x.has_room) || (!y_virtual && y.has_room);
                        const bool shared = (x.record == table_and_b && x_virtual) || (y.record == table_and_b && y_virtual);
                        const bool below = holds || x.record == table_and_b || y.record == table_and_b;
                        const bool newer = (holds && dynamic) || (follows && (shared || (below && parts.size() > 2)));
                        if (cl >= 1943 && ((room && follows) || (cl >= 1950 && newer))) finish(r, false);
                        else if (!y.record && !follows && (!cl || cl >= 1943)) finish(r, true);
                        else finish(r);
                    }
                }
            }
}

void Generator::every_overlap_above_a_base() {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    enum Part { Empty, Other, Int, Char, Bits, NoBits, OverEmpty, OverOther };
    const auto make = [&]() {
        Record* r = start(Tag::Struct);
        finish(r);
        return r;
    };
    const Record *empty = make(), *other = make();
    const auto fill = [&](Record& r, const std::vector<Part>& parts) {
        for (Part p : parts) {
            const bool over = p == OverEmpty || p == OverOther;
            if (p == Empty || p == Other || over) add_field(r, context_.record(p == Empty || p == OverEmpty ? empty : other));
            else add_field(r, context_.scalar(p == Char ? TypeKind::Char : TypeKind::Int));
            Field& f = r.fields.back();
            f.no_unique_address = over;
            f.is_bitfield = p == Bits || p == NoBits;
            if (p == Bits) f.bit_width = 3;
            if (p == NoBits) f.name.clear();
        }
    };
    const std::vector<Part> contents[] = {{Bits}, {NoBits}, {Char, Empty}, {Empty, Empty}, {OverEmpty}, {OverEmpty, OverEmpty}, {OverEmpty, NoBits}};
    std::vector<const Record*> bases;
    for (const std::vector<Part>& parts : contents) {
        Record* r = start(Tag::Struct);
        fill(*r, parts);
        if (!finish(r)) continue;
        bases.push_back(r);
        if (parts.size() == 1 || parts[0] == Char)
            for (bool is_virtual : {false, true}) {
                Record* above = start(Tag::Struct);
                add_base(*above, r, is_virtual);
                if (finish(above)) bases.push_back(above);
            }
    }
    const std::vector<Part> fields[] = {{}, {OverOther, Int}, {OverEmpty, Int}, {Int, OverEmpty}, {OverOther, Empty}, {OverOther, Int, Char}};
    for (const Record* base : bases)
        for (const std::vector<Part>& parts : fields)
            for (bool is_virtual : {false, true}) {
                Record* r = start(Tag::Struct);
                add_base(*r, base, is_virtual);
                fill(*r, parts);
                if (parts.empty()) add_virtual(*r, 0); // the base may move inside the end
                finish(r);
            }
    const Target& target = abi_.target;
    const unsigned cl = target.compiler == Compiler::Msvc ? target.compiler_major * 100 + target.compiler_minor : 0;
    // Above a base with data or a vtable pointer cl puts what follows such a field on top of the base. The rest is answered.
    const std::vector<Part> above_data[] = {{OverEmpty}, {OverEmpty, OverOther}, {Int, OverEmpty}, {Int, OverEmpty, OverOther},
                                            {OverEmpty, Int}, {Int, OverEmpty, Int}};
    for (bool polymorphic : {false, true}) {
        Record* base = start(Tag::Struct);
        if (polymorphic) add_virtual(*base, 0);
        else fill(*base, {Int});
        finish(base);
        for (const std::vector<Part>& parts : above_data) {
            Record* r = start(Tag::Struct);
            add_base(*r, base, false);
            fill(*r, parts);
            if (polymorphic) add_virtual(*r, 0);
            if (cl >= 1943) finish(r, parts.size() < 2 || parts.back() != Int);
            else finish(r);
        }
    }
    // A bit-field after one that lies over an empty field and asks for more alignment: declined for cl before 19.50.
    for (unsigned align : {0, 16}) {
        Record* r = start(Tag::Struct);
        fill(*r, {OverEmpty, Int, Bits});
        r->fields[1].align = align;
        if (cl >= 1943) finish(r, !align || cl >= 1950);
        else finish(r);
    }
    // Where the library stops: an empty class with such fields, or in C++20 one above an int : 0, is answered in a plain class,
    // and declined for cl from 19.50 on in one with virtual functions, a virtual base or #pragma pack, its own or a base's.
    Record* overlapping = start(Tag::Struct);
    fill(*overlapping, {OverEmpty});
    finish(overlapping);
    Record* zero = start(Tag::Struct);
    add_field(*zero, context_.scalar(TypeKind::Int));
    zero->fields[0].is_bitfield = true;
    zero->fields[0].name.clear();
    finish(zero);
    Record* above_zero = start(Tag::Struct);
    add_base(*above_zero, zero, false);
    finish(above_zero);
    for (const Record* holder : {overlapping, above_zero})
        for (int shape = 0; shape < 6; ++shape) // plain, virtual function, virtual base, that and a base, pack, a packed base
            for (int as = 0; as < 2; ++as) {    // a base, a field
                Record* packed = nullptr;
                if (shape == 5) {
                    packed = start(Tag::Struct);
                    packed->pack = 1;
                    fill(*packed, {Int});
                    finish(packed);
                }
                Record* r = start(Tag::Struct);
                r->pack = shape == 4 ? 1 : 0;
                if (shape == 2 || shape == 3) add_base(*r, shape == 2 && !as ? holder : other, true);
                if (as == 0 && shape != 2) add_base(*r, holder, false);
                if (packed) add_base(*r, packed, false);
                if (as) add_field(*r, context_.record(holder));
                fill(*r, {Int});
                if (shape == 1) add_virtual(*r, 0);
                const bool counts = holder == overlapping || abi_.facts.overlapping_fields_see_inside;
                if (cl >= 1943) finish(r, !shape || cl < 1950 || !counts);
                else finish(r);
            }
}

void Generator::every_declared_empty_base() {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    const auto simple = [&](int shape) { // empty, with data, empty and aligned, only a bit-field without a width
        Record* r = start(Tag::Struct);
        if (shape == 1) add_field(*r, context_.scalar(TypeKind::Int));
        if (shape == 2) r->align = 4;
        if (shape == 3) {
            add_field(*r, context_.scalar(TypeKind::Int));
            r->fields[0].is_bitfield = true;
            r->fields[0].name.clear();
        }
        finish(r);
        return r;
    };
    const Record* one = simple(0);
    const Record* others[] = {simple(0), simple(1), simple(2), simple(3)};
    Record* above = start(Tag::Struct);
    add_base(*above, simple(0), false);
    finish(above);
    Record* two = start(Tag::Struct);
    add_base(*two, simple(0), false);
    add_base(*two, simple(0), false);
    finish(two);
    Record* tail = start(Tag::Struct); // ends with something empty
    add_field(*tail, context_.scalar(TypeKind::Int));
    add_field(*tail, context_.record(simple(0)));
    finish(tail);
    Record* overlapping = start(Tag::Struct);
    add_field(*overlapping, context_.record(simple(0)));
    overlapping->fields[0].no_unique_address = true;
    finish(overlapping);
    const Record* field = simple(0);
    const Record* const parts[] = {one, others[0], others[1], others[2], others[3], above, two, tail, overlapping};
    std::vector<const Record*> declared;
    declared.push_back(overlapping);
    declared.push_back(above);
    for (const Record* a : parts)
        for (const Record* b : parts)
            for (int own = 0; own < 3; ++own) {
                Record* r = start(Tag::Struct);
                r->empty_bases = true;
                add_base(*r, a, false);
                if (a != b) add_base(*r, b, false);
                if (own) add_field(*r, own == 1 ? context_.scalar(TypeKind::Char) : context_.record(field));
                if (finish(r)) declared.push_back(r);
            }
    // One that is made of several empty ones: first, in the middle and last, with a vtable pointer, below others.
    Record* three = start(Tag::Struct);
    for (int i = 0; i < 3; ++i) add_base(*three, simple(0), false);
    finish(three);
    Record* again = start(Tag::Struct);
    add_base(*again, two, false);
    finish(again);
    Record* table = start(Tag::Struct);
    add_virtual(*table, 0);
    finish(table);
    for (const Record* several : {two, three, again})
        for (const Record* side : {others[1], const_cast<const Record*>(table), one})
            for (int place = 0; place < 3; ++place)
                for (int own = 0; own < 3; ++own) {
                    Record* r = start(Tag::Struct);
                    r->empty_bases = true;
                    const Record* const sides[] = {side, others[0]};
                    for (int i = 0; i < 3; ++i) add_base(*r, i == place ? several : sides[i - (i > place)], false);
                    if (own == 1) add_field(*r, context_.scalar(TypeKind::Char));
                    if (own == 2) add_virtual(*r, 1);
                    if (!finish(r)) continue;
                    Record* below = start(Tag::Struct);
                    add_base(*below, r, false);
                    add_field(*below, context_.scalar(TypeKind::Char));
                    finish(below);
                }
    const Record* last = simple(0);
    const Record* data = simple(1);
    for (const Record* d : declared) {
        for (int shape = 0; shape < 12; ++shape) {
            const Record* other = shape & 1 ? data : last;
            Record* r = start(Tag::Struct);
            r->empty_bases = shape >= 6;
            if (shape == 2 || shape == 3) add_base(*r, other, false);
            add_base(*r, d, shape == 4 || shape >= 10);
            if (shape != 2 && shape != 3) add_base(*r, other, shape == 5 || shape == 4 || shape >= 8);
            if (shape != 6) add_field(*r, context_.scalar(TypeKind::Char));
            finish(r);
        }
    }
    // What Clang can crash at (has_new_function_in_moved_table): `table` is behind the vbtable pointer, and gets a destructor. Last what holds it.
    Record *moved = start(Tag::Struct), *adds = start(Tag::Struct), *made = start(Tag::Struct);
    moved->empty_bases = true;
    add_base(*moved, simple(0), true), add_base(*moved, table, false), add_base(*moved, simple(0), false);
    finish(moved);
    add_base(*adds, moved, false);
    add_virtual(*adds, 3);
    finish(adds);
    made->default_ctor = Special::UserProvided;
    finish(made);
    for (bool as_base : {true, false}) {
        Record* holds = start(Tag::Struct);
        if (as_base) add_base(*holds, adds, false), add_field(*holds, context_.record(made));
        else add_field(*holds, context_.record(adds)), add_virtual(*holds, 0);
        finish(holds);
    }
}

void Generator::every_virtual_base_in_field() {
    const auto derived = [&](const Record* base, bool is_virtual, bool data) {
        Record* r = start(Tag::Struct);
        add_base(*r, base, is_virtual);
        if (data) add_field(*r, context_.scalar(TypeKind::Int));
        finish(r);
        return r;
    };
    Record* empty = start(Tag::Struct);
    finish(empty);
    Record* other = start(Tag::Struct);
    finish(other);
    const Record* above = derived(empty, false, false);
    const Record* data = derived(empty, false, true);
    Record* holder = start(Tag::Struct);
    add_field(*holder, context_.record(empty));
    finish(holder);
    Record* first = start(Tag::Struct); // puts the fields elsewhere
    add_field(*first, context_.scalar(TypeKind::Short));
    finish(first);
    const Record* below = derived(empty, true, false); // a virtual base at second hand
    const Record* below_data = derived(empty, true, true);
    for (const Record* base : {static_cast<const Record*>(empty), above, data, static_cast<const Record*>(holder), below, below_data})
        for (const Record* type : {static_cast<const Record*>(empty), above, static_cast<const Record*>(other)})
            for (unsigned shape = 0; shape < 32; ++shape) {
                Record* r = start(Tag::Struct);
                if (shape & 16) add_base(*r, first, false);
                add_base(*r, base, base != below && base != below_data);
                if (shape & 1) add_field(*r, context_.scalar(TypeKind::Char));
                add_field(*r, context_.record(type));
                r->fields.back().no_unique_address = !(shape & 8);
                if (shape & 2) {
                    add_field(*r, context_.record(other));
                    r->fields.back().no_unique_address = true;
                }
                if (shape & 4) add_field(*r, context_.scalar(shape & 1 ? TypeKind::Char : TypeKind::Int));
                finish(r);
            }
    // An empty virtual base that has to go to the end, which alignment or the unit of a bit-field moves.
    Record* aligned = start(Tag::Struct);
    aligned->align = 4;
    finish(aligned);
    Record* written = start(Tag::Struct); // no plain data
    written->default_ctor = Special::UserProvided;
    finish(written);
    for (const Record* base : {static_cast<const Record*>(empty), static_cast<const Record*>(aligned), static_cast<const Record*>(written)})
        for (int tail = 0; tail < 4; ++tail) { // nothing, a char, bit-fields, some that fill their unit
            Record* r = start(Tag::Struct);
            add_base(*r, base, true);
            add_field(*r, context_.record(base));
            r->fields.back().no_unique_address = true;
            if (tail == 1) add_field(*r, context_.scalar(TypeKind::Char));
            if (tail < 2) {
                finish(r);
                continue;
            }
            for (TypeKind kind : {TypeKind::Short, TypeKind::Int}) {
                add_field(*r, context_.scalar(kind));
                r->fields.back().is_bitfield = true;
                r->fields.back().bit_width = kind == TypeKind::Int ? 2 : tail == 2 ? 11 : 16;
            }
            finish(r);
        }
}

void Generator::every_large_alignment() {
    for (unsigned align : {128u, 256u})
        for (int kind = 0; kind < 4; ++kind) { // a class, one that is empty, a field, one that has more alignment by its type
            Record* r = start(Tag::Struct);
            if (kind < 2) r->align = align;
            if (kind != 1) add_field(*r, context_.scalar(TypeKind::Char));
            if (kind > 1) {
                add_field(*r, context_.scalar(kind == 2 ? TypeKind::Char : TypeKind::Int));
                r->fields.back().align = align;
                add_field(*r, context_.scalar(TypeKind::Char));
            }
            finish(r);
            Record* below = start(Tag::Struct);
            add_field(*below, context_.scalar(TypeKind::Char));
            add_field(*below, context_.record(r));
            finish(below);
        }
}

void Generator::every_aligned_field_after_empty() {
    Record* empty = start(Tag::Struct);
    finish(empty);
    Record* other = start(Tag::Struct);
    finish(other);
    Record* aligned = start(Tag::Struct);
    aligned->align = 16;
    add_field(*aligned, context_.scalar(TypeKind::Char));
    finish(aligned);
    Record* wide = start(Tag::Struct); // empty, and as large as an int
    wide->align = 4;
    finish(wide);
    const QualType types[] = {context_.scalar(TypeKind::Char), context_.scalar(TypeKind::Int),
                              context_.scalar(TypeKind::LongLong), context_.record(aligned)};
    for (const Record* base : {static_cast<const Record*>(nullptr), static_cast<const Record*>(other), static_cast<const Record*>(aligned)})
        for (const QualType& type : types)
            for (unsigned align : {0u, 8u, 64u}) {
                if (align == 8 && type.type->kind == TypeKind::Record) continue; // less than it has anyway
                for (unsigned before = 0; before < 5; ++before)
                    for (unsigned after = 0; after < 4; ++after) {
                        Record* r = start(Tag::Struct);
                        if (base) add_base(*r, base, false);
                        if (before == 2) add_field(*r, context_.scalar(TypeKind::Char));
                        if (before) {
                            add_field(*r, context_.record(before == 3 ? wide : empty));
                            r->fields.back().no_unique_address = true;
                        }
                        if (before == 4) {
                            add_field(*r, context_.record(wide));
                            r->fields.back().no_unique_address = true;
                        }
                        add_field(*r, type);
                        r->fields.back().align = align;
                        if (after & 1) {
                            add_field(*r, context_.record(other));
                            r->fields.back().no_unique_address = true;
                        }
                        if (after & 2) add_field(*r, context_.scalar(TypeKind::Int));
                        if (!finish(r) || after) continue;
                        Record* below = start(Tag::Struct);
                        add_base(*below, r, false);
                        add_field(*below, context_.scalar(TypeKind::Char));
                        finish(below);
                    }
            }
}

// Whether `T x[]` may be the only field, or be in a union. Every compiler takes `T x[0]` there.
bool Generator::may_be_unsized(QualType element) const {
    const Target& t = abi_.target;
    if (const Record* r = record_of(element)) {
        const Result<RecordTraits> traits = record_traits(abi_, *r);
        if (t.compiler == Compiler::Clang && !(traits && traits->dtor.trivial)) return false;
    }
    return abi_.facts.cxx_abi == CxxAbi::Microsoft || (t.compiler == Compiler::Clang && t.compiler_major >= 19) ||
           (t.compiler == Compiler::Gcc && t.compiler_major >= 15);
}

void Generator::every_empty_array() {
    const QualType letter = context_.scalar(TypeKind::Char), integer = context_.scalar(TypeKind::Int);
    std::vector<QualType> elements = {letter, context_.scalar(TypeKind::Short), integer, context_.scalar(TypeKind::Double),
                                      context_.pointer(integer), context_.array(integer, 3)};
    for (int kind = 0; kind < 5; ++kind) { // empty, four integers, with a constructor, with a destructor, aligned
        Record* r = start(Tag::Struct);
        if (kind) add_field(*r, kind == 1 ? QualType(context_.array(integer, 4)) : integer);
        if (kind == 2) r->default_ctor = Special::UserProvided;
        if (kind == 3) r->dtor = Special::UserProvided;
        if (kind == 4) r->align = 32;
        if (finish(r)) elements.push_back(context_.record(r));
    }
    for (Tag tag : {Tag::Union, Tag::Struct})
        for (QualType element : elements)
            for (bool unsized : {false, true}) {
                if (unsized && !may_be_unsized(element)) continue;
                const QualType empty = unsized ? context_.unsized_array(element) : context_.array(element, 0);
                // Alone, after a letter, before one, after a bit-field, packed, aligned, as an array of arrays, twice.
                for (int shape = 0; shape < 8; ++shape) {
                    if (tag == Tag::Struct && (shape == 2 || shape == 7)) continue; // there it has to be the last
                    Record* r = start(tag);
                    if (shape != 0 && shape != 2) add_field(*r, shape == 3 ? integer : letter);
                    if (shape == 3) r->fields[0].is_bitfield = true, r->fields[0].bit_width = 3;
                    if (shape == 4) r->pack = 2;
                    add_field(*r, shape != 6 ? empty : unsized ? context_.unsized_array(context_.array(element, 2)) : context_.array(context_.array(element, 2), 0));
                    if (shape == 5) r->fields.back().align = 32;
                    if (shape == 2) add_field(*r, letter);
                    if (shape == 7) add_field(*r, context_.array(context_.scalar(TypeKind::LongLong), 0));
                    if (!finish(r)) continue;
                    for (Tag outer : {Tag::Struct, Tag::Union}) {
                        Record* holder = start(outer);
                        add_field(*holder, integer);
                        add_field(*holder, context_.record(r));
                        finish(holder);
                    }
                }
            }
}

void Generator::every_own_empty_array() {
    const QualType letter = context_.scalar(TypeKind::Char), integer = context_.scalar(TypeKind::Int), wide = context_.scalar(TypeKind::ULongLong);
    const bool last_only = abi_.target.compiler == Compiler::Msvc; // cl lets no field follow one
    const auto own = [](Record& r, int kind) { // copy, copy and destructor, destructor, move, deleted copy
        if (kind < 2) r.copy_ctor = Special::UserProvided;
        if (kind == 1 || kind == 2) r.dtor = Special::UserProvided;
        if (kind == 3) r.move_ctor = Special::UserProvided;
        if (kind == 4) r.copy_ctor = Special::Deleted, r.default_ctor = Special::Defaulted, r.has_other_ctors = true;
    };
    Record* small = start(Tag::Struct); // text of up to 22 letters in the object itself
    Record* large = start(Tag::Struct);
    const auto bits = [&](Record& r, QualType type, unsigned width) {
        add_field(r, type);
        r.fields.back().is_bitfield = true;
        r.fields.back().bit_width = width;
    };
    const QualType byte = context_.scalar(TypeKind::UChar), text = context_.array(letter, 23), pad = context_.array(letter, 0);
    bits(*small, byte, 1), bits(*small, byte, 7);
    add_field(*small, last_only ? text : pad);
    add_field(*small, last_only ? pad : text);
    bits(*large, wide, 1), bits(*large, wide, 63);
    add_field(*large, wide);
    add_field(*large, context_.pointer(letter));
    if (!finish(small) || !finish(large)) return;
    Record* both = start(Tag::Union);
    add_field(*both, context_.record(large));
    add_field(*both, context_.record(small));
    if (!finish(both)) return;
    for (int kind = 0; kind < 5; ++kind) {
        for (int shape = 0; shape < 4; ++shape) // of 4 bytes, of 24, before another field, and of a class of which there is then none
            for (bool unsized : {false, true}) {
                if ((shape == 2 && (unsized || last_only)) || (shape == 3 && (kind || unsized))) continue; // GCC 15 cannot destroy a `T x[]`
                QualType element = shape == 1 ? letter : integer;
                if (shape == 3) {
                    Record* part = start(Tag::Struct);
                    own(*part, 1);
                    add_field(*part, integer);
                    if (!finish(part)) continue;
                    element = context_.record(part);
                }
                if (unsized && !may_be_unsized(element)) continue;
                Record* r = start(Tag::Struct);
                if (shape != 3) own(*r, kind);
                add_field(*r, shape == 1 ? QualType(context_.array(wide, 3)) : integer);
                add_field(*r, unsized ? context_.unsized_array(element) : context_.array(element, 0));
                if (shape == 2) add_field(*r, integer);
                finish(r);
            }
        Record* string = start(Tag::Struct);
        own(*string, kind);
        add_field(*string, context_.record(both));
        finish(string);
    }
}

void Generator::every_earlier_name() {
    with_tables_ = true;
    const QualType integer = context_.scalar(TypeKind::Int);
    // Template, static template, class, class only declared, enum, enum class, using a function, operator template, a field that
    // mentions a class, using a type.
    for (char kind : {'t', 's', 'n', 'i', 'e', 'c', 'u', '+', 'm', 'y'}) {
        const bool used = kind == 'u' || kind == 'y';
        for (unsigned shape = 0; shape < 8; ++shape) {
            if ((shape > 5 && used) || (shape > 4 && kind == 'm')) continue;
            const std::string id = std::to_string(names_);
            const auto named = [&](Record& r, const char* more, bool overload) { // a virtual function that something has the name of
                Function* f = add_virtual(r, overload ? 4 : 0);
                f->name = kind + id + more;
                if (kind != '+') return f;
                f->name.clear(), f->op = *more ? Operator::Minus : Operator::Plus;
                return f;
            };
            const auto earlier = [&](Record& r, const Function* f, size_t before) {
                EarlierName e;
                e.function = f, e.before = before;
                e.what = kind == 'm' ? EarlierName::Mentioned : kind == 'y' ? EarlierName::Used : EarlierName::Declared;
                r.earlier_names.push_back(e);
            };
            Record* const base = used ? start(Tag::Struct) : nullptr;
            Record* const r = start(Tag::Struct);
            if (base) add_base(*r, base, false);
            if (kind == 'm') {
                Record* const only_named = context_.new_record();
                only_named->name = kind + id;
                add_field(*r, context_.pointer(context_.record(only_named)));
            }
            add_field(*r, integer);
            // 0: name, v1, f, v2. 1: v1, name, v2, f. 2: two overloads. 3: one overload in front of the name. 4: v1, f, name, v2,
            // which changes nothing. 5: only below. 6: two names, turned. 7: in both classes.
            add_virtual(*r, 1);
            Function* f = nullptr;
            if (shape == 1 || shape == 5) add_virtual(*r, 2);
            if (shape != 5) f = named(*r, "", false);
            if (shape == 2 || shape == 3) named(*r, "", true);
            Function* const second = shape == 6 ? named(*r, "b", false) : nullptr;
            if (shape != 1 && shape != 5) add_virtual(*r, 2);
            if (shape == 6) earlier(*r, second, 0), earlier(*r, f, 0);
            else if (f) earlier(*r, f, shape == 0 || shape == 2 || shape == 7 ? 0 : shape == 1 ? 1 : 2);
            if (base) {
                if (!f) f = named(*r, "", false), earlier(*r, f, 0);
                if (kind == 'u') { // void f(int*), or the name of a class
                    Function* hidden = context_.new_function();
                    *hidden = *f;
                    FunctionType type = *f->type;
                    type.params.push_back(context_.pointer(integer));
                    hidden->type = context_.function(type)->function;
                    hidden->scope = context_.scope_of(base);
                    hidden->is_virtual = false;
                    base->methods.push_back(hidden);
                } else {
                    EarlierName type;
                    type.function = f;
                    base->earlier_names.push_back(type);
                }
                if (!finish(base)) continue;
            }
            if (!finish(r)) continue;
            Record* const below = start(Tag::Struct);
            add_base(*below, r, false);
            add_virtual(*below, 0);
            add_virtual(*below, 2);
            if (!used && kind != 'm') {
                if (shape == 7 || shape == 5) {
                    Function* const again = named(*below, shape == 7 ? "" : "b", true);
                    earlier(*below, again, 0);
                }
                if (f) named(*below, "", false);
            }
            finish(below);
        }
    }
}

void Generator::every_early_conversion() {
    with_tables_ = true;
    const auto conversion = [&](Record& r, TypeKind to) {
        Function* const f = add_virtual(r, 0);
        FunctionType type;
        type.result = context_.scalar(to);
        f->type = context_.function(type)->function;
        f->kind = FunctionKind::Conversion;
        f->name.clear();
        return f;
    };
    // name, v1, f, v2; v1, name, v2, f; v1, f, name, v2, which changes nothing; two names, turned.
    for (unsigned shape = 0; shape < 4; ++shape) {
        Record* const r = start(Tag::Struct);
        add_virtual(*r, 1);
        if (shape == 1) add_virtual(*r, 2);
        const Function* const f = conversion(*r, TypeKind::Int);
        const Function* const second = shape == 3 ? conversion(*r, TypeKind::Double) : nullptr;
        if (shape != 1) add_virtual(*r, 2);
        for (const Function* named : {second, f}) {
            if (!named) continue;
            EarlierName e;
            e.function = named, e.before = shape == 1 ? 1 : shape == 2 ? 2 : 0;
            r->earlier_names.push_back(e);
        }
        add_field(*r, context_.scalar(TypeKind::Int));
        if (!finish(r)) continue;
        Record* const below = start(Tag::Struct);
        add_base(*below, r, false);
        add_virtual(*below, 0);
        conversion(*below, TypeKind::Int);
        finish(below);
    }
}

void Generator::every_implicit_equality() {
    if (abi_.target.cxx_std < 20) return;
    with_tables_ = true;
    Scope* const space = context_.new_scope();
    space->name = "std";
    Record* const ordering = context_.new_record();
    ordering->name = "strong_ordering";
    ordering->scope = space;
    const auto compared = [&](Record& r, unsigned before, unsigned behind, bool destructor) {
        for (unsigned name = 0; name < before; ++name) add_virtual(r, name);
        const auto add = [&](Operator op, QualType result) {
            Function* const f = add_virtual(r, 0);
            f->name.clear();
            f->op = op;
            FunctionType type;
            type.result = result;
            type.this_quals = QualConst;
            type.params.push_back(context_.lvalue_ref(QualType(context_.record(&r), QualConst)));
            f->type = context_.function(type)->function;
            return f;
        };
        add(Operator::Spaceship, context_.record(ordering));
        if (destructor) add_virtual(r, 3);
        for (unsigned name = before; name < before + behind; ++name) add_virtual(r, name);
        add(Operator::EqualEqual, context_.scalar(TypeKind::Bool))->is_implicit = true;
        add_field(r, context_.scalar(TypeKind::Int));
    };
    for (unsigned before = 0; before < 3; ++before)
        for (unsigned behind = 0; behind + before < 3; ++behind)
            for (bool destructor : {false, true}) {
                Record* const r = start(Tag::Struct);
                compared(*r, before, behind, destructor);
                if (!finish(r)) continue;
                Record* const below = start(Tag::Struct);
                add_base(*below, r, false);
                add_virtual(*below, 0);
                add_virtual(*below, 2);
                finish(below);
            }
}

// `__restrict` behind a function says nothing about what it overrides: one with it and one without it, both ways round.
void Generator::every_restricted_override() {
    with_tables_ = true;
    const auto restricted = [&](Record& r, unsigned name) {
        Function* const f = add_virtual(r, name);
        FunctionType type = *f->type;
        type.this_quals |= QualRestrict;
        f->type = context_.function(type)->function;
    };
    Record *const r = start(Tag::Struct), *const below = start(Tag::Struct);
    restricted(*r, 0);
    add_virtual(*r, 2);
    add_field(*r, context_.scalar(TypeKind::Int));
    if (!finish(r)) return;
    add_base(*below, r, false);
    restricted(*below, 2);
    add_virtual(*below, 0);
    if (!finish(below)) return;
    // As virtual bases, whose tables hold an offset for each function.
    Record* const other = start(Tag::Struct);
    add_virtual(*other, 0);
    add_field(*other, context_.scalar(TypeKind::Int));
    if (!finish(other)) return;
    for (unsigned way = 0; way < 6; ++way) {
        Record* const top = start(Tag::Struct);
        add_base(*top, way % 3 ? below : r, true);
        if (way % 3 == 2) add_base(*top, other, true);
        if (way < 3) add_virtual(*top, 0);
        else restricted(*top, 0);
        finish(top);
    }
    // An override can differ in more than that: in noexcept, in const on a parameter and in its result. None of them counts there.
    Record *const near = start(Tag::Struct), *const far = start(Tag::Struct);
    add_field(*near, context_.scalar(TypeKind::Int));
    if (!finish(near)) return;
    add_base(*far, near, false);
    if (!finish(far)) return;
    for (unsigned what = 0; what < 3; ++what) {
        const auto add = [&](Record& r, bool overrides) {
            Function* const f = what == 2 ? add_converting(r, overrides ? far : near) : add_virtual(r, what ? 4 : 0);
            FunctionType type = *f->type;
            if (what == 0) type.is_noexcept = overrides;
            if (what == 1 && !overrides) type.params[0].quals = QualConst;
            f->type = context_.function(type)->function;
        };
        Record *const first = start(Tag::Struct), *const second = start(Tag::Struct), *const third = start(Tag::Struct);
        add(*first, false);
        add_virtual(*first, 2);
        add_field(*first, context_.scalar(TypeKind::Int));
        if (!finish(first)) continue;
        add_base(*second, first, false);
        add(*second, true);
        if (!finish(second)) continue;
        add_base(*third, second, true);
        add(*third, true);
        finish(third);
    }
}

// `__unaligned` does: one with it and one without it are two functions, in one class and below it.
void Generator::every_unaligned_override() {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    with_tables_ = true;
    const auto unaligned = [&](Record& r, unsigned name) {
        Function* const f = add_virtual(r, name);
        FunctionType type = *f->type;
        type.this_quals |= QualUnaligned;
        f->type = context_.function(type)->function;
    };
    Record *const r = start(Tag::Struct), *const below = start(Tag::Struct);
    unaligned(*r, 0);
    add_virtual(*r, 2);
    unaligned(*r, 4);
    add_field(*r, context_.scalar(TypeKind::Int));
    if (!finish(r)) return;
    add_base(*below, r, false);
    unaligned(*below, 2);
    add_virtual(*below, 0);
    unaligned(*below, 4);
    for (unsigned name : {1, 3}) add_virtual(*below, name); // or a slot too few would lead behind the table, which only crashes
    finish(below);
}

void Generator::every_small_table() {
    with_tables_ = true;
    // The order in one class, with a name that a function that is not virtual had first, and below it.
    const unsigned rows[][5] = {{0, 1, 4, 2, 3}, {4, 3, 0, 1, 2}, {1, 0, 2, 4, 3}, {3, 2, 1, 4, 0}};
    std::vector<const Record*> plain;
    for (const auto& row : rows)
        for (unsigned first = 0; first < 3; ++first) {
            Record* r = start(Tag::Struct);
            if (first) { // v2(int*), virtual or not
                Function* f = add_virtual(*r, 2);
                FunctionType type = *f->type;
                type.params.push_back(context_.pointer(context_.scalar(TypeKind::Int)));
                f->type = context_.function(type)->function;
                f->is_virtual = first == 2;
            }
            for (unsigned name : row) add_virtual(*r, name)->is_pure = name == 1 && first == 2;
            add_field(*r, context_.scalar(TypeKind::Int));
            finish(r);
            Record* below = start(Tag::Struct);
            add_base(*below, r, false);
            add_virtual(*below, 1);
            add_converting(*below, results_for(*below)[0]);
            add_virtual(*below, 0);
            finish(below);
            if (&row == &rows[0]) plain.push_back(r);
        }
    // Destructors that nobody wrote: where they come from the first base, from the second, from a virtual one.
    Record *without = start(Tag::Struct), *with = start(Tag::Struct);
    add_virtual(*without, 1);
    add_virtual(*with, 3);
    add_virtual(*with, 2);
    for (Record* r : {without, with}) {
        add_field(*r, context_.scalar(TypeKind::Int));
        finish(r);
    }
    for (unsigned shape = 0; shape < 32; ++shape) {
        Record* r = start(Tag::Struct);
        add_base(*r, shape & 1 ? with : without, (shape & 2) != 0);
        add_base(*r, shape & 1 ? without : with, (shape & 4) != 0);
        add_virtual(*r, 0)->is_pure = (shape & 8) != 0;
        if (shape & 16) {
            add_virtual(*r, 3)->is_pure = (shape & 8) != 0;
            add_virtual(*r, 1);
        }
        finish(r);
        Record* below = start(Tag::Struct);
        add_base(*below, r, false);
        add_virtual(*below, 0);
        finish(below);
    }
    // Deleted functions, which only deleted ones override.
    for (bool is_virtual : {false, true}) {
        Record* above = nullptr;
        for (unsigned i = 0; i < 3; ++i) {
            Record* r = start(Tag::Struct);
            if (above) add_base(*r, above, is_virtual);
            add_virtual(*r, 1);
            if (i != 1) {
                Function* f = add_virtual(*r, 2);
                f->name = "deleted";
                f->is_deleted = true;
            }
            finish(r);
            above = r;
        }
    }
    Record* kept = start(Tag::Struct); // nobody can destroy it
    add_virtual(*kept, 0);
    add_virtual(*kept, 3)->is_deleted = true;
    kept->dtor = Special::Deleted;
    finish(kept);
    // Results: every one over every other, in one or two bases, virtual or not, behind another vtable pointer or not.
    std::vector<const Record*> firsts;
    const std::vector<const Record*> results = results_for(*start(Tag::Struct));
    for (const Record* result : results) {
        Record* r = start(Tag::Struct);
        add_converting(*r, result);
        add_virtual(*r, 1);
        if (finish(r)) firsts.push_back(r);
    }
    for (bool is_virtual : {false, true}) { // over a pure one
        Record* pure = start(Tag::Struct);
        add_converting(*pure, results[0])->is_pure = true;
        add_virtual(*pure, 1);
        finish(pure);
        Record* below = start(Tag::Struct);
        add_base(*below, pure, is_virtual);
        add_converting(*below, results[1]);
        finish(below);
    }
    for (const Record* first : firsts)
        for (unsigned shape = 0; shape < 4; ++shape)
            for (const Record* result : results) {
                const auto derive = [&](const Record* base, bool is_virtual, bool behind, const Record* second) -> Record* {
                    Record* r = start(Tag::Struct);
                    if (behind) add_base(*r, plain[0], false);
                    add_base(*r, base, is_virtual);
                    if (second) add_base(*r, second, false);
                    const std::vector<const Record*> possible = results_for(*r);
                    if (std::find(possible.begin(), possible.end(), result) == possible.end()) return nullptr;
                    add_converting(*r, result);
                    add_virtual(*r, 2);
                    return finish(r) ? r : nullptr;
                };
                const Record* middle = derive(first, shape & 1, shape & 2, nullptr);
                derive(first, shape & 1, shape & 2, first == firsts[0] ? firsts[1] : firsts[0]);
                if (!middle) continue;
                for (unsigned last = 0; last < 4; ++last) {
                    Record* r = start(Tag::Struct);
                    if (last & 2) add_base(*r, without, false);
                    add_base(*r, middle, last & 1);
                    finish(r);
                }
                derive(middle, false, false, nullptr);
                derive(middle, true, false, nullptr);
            }
    // Two classes with one virtual base: only one of them can share its vtable pointer.
    for (const Record* first : {firsts[0], firsts[1]})
        for (const Record* result : results) {
            const Record* sides[2];
            for (const Record*& side : sides) {
                Record* r = start(Tag::Struct);
                add_base(*r, first, true);
                const std::vector<const Record*> possible = results_for(*r);
                add_converting(*r, std::find(possible.begin(), possible.end(), result) == possible.end() ? possible[0] : result);
                side = finish(r) ? r : nullptr;
            }
            for (const Record* last : results) {
                Record* r = start(Tag::Struct);
                for (const Record* side : sides)
                    if (side) add_base(*r, side, false);
                const std::vector<const Record*> possible = results_for(*r);
                if (r->bases.size() < 2 || std::find(possible.begin(), possible.end(), last) == possible.end()) continue;
                add_converting(*r, last);
                finish(r);
            }
        }
    // Microsoft's vtordisps: an override with a constructor, in a virtual base, for functions of bases of each kind.
    Record *one = start(Tag::Struct), *other = start(Tag::Struct), *through = start(Tag::Struct);
    for (Record* r : {one, other}) {
        add_virtual(*r, 0);
        add_converting(*r, results[0]);
        add_field(*r, context_.scalar(TypeKind::Int));
        finish(r);
    }
    add_base(*through, one, true);
    finish(through);
    for (const Record* first : {one, through})
        for (unsigned shape = 0; shape < 16; ++shape) {
            Record* r = start(Tag::Struct);
            add_base(*r, first, (shape & 1) != 0);
            add_base(*r, other, (shape & 2) != 0);
            r->default_ctor = Special::UserProvided;
            add_virtual(*r, 0);
            add_converting(*r, results[shape & 4 ? 1 : 0]);
            if (!finish(r)) continue;
            Record* below = start(Tag::Struct);
            add_base(*below, r, true);
            if (shape & 8) add_base(*below, one, true);
            below->default_ctor = Special::UserProvided;
            add_virtual(*below, 3);
            finish(below);
        }
    // A diamond in which only the last class converts the result, and one below it.
    for (bool sides_override : {false, true}) {
        const Record* sides[2];
        for (const Record*& side : sides) {
            Record* r = start(Tag::Struct);
            add_base(*r, one, true);
            if (sides_override) add_converting(*r, results[0]);
            add_field(*r, context_.scalar(TypeKind::Int));
            finish(r);
            side = r;
        }
        Record *last = start(Tag::Struct), *below = start(Tag::Struct);
        for (const Record* side : sides) add_base(*last, side, false);
        add_virtual(*last, 0);
        add_virtual(*last, 3);
        add_converting(*last, results[1]);
        finish(last);
        add_base(*below, last, false);
        add_converting(*below, results[3]);
        finish(below);
    }
    // cl calls the wrong slot in x, also for an x in y, and in twice one behind the end of the table (docs/verification.md).
    Record *a = start(Tag::Struct), *b = start(Tag::Struct), *m = start(Tag::Struct), *x = start(Tag::Struct);
    Record *y = start(Tag::Struct), *one_way = start(Tag::Struct), *way = start(Tag::Struct), *twice = start(Tag::Struct);
    add_converting(*a, results[2]);
    add_virtual(*a, 1);
    finish(a);
    add_converting(*b, results[0]);
    add_virtual(*b, 2);
    finish(b);
    add_base(*m, a, true);
    add_base(*m, b, false);
    add_converting(*m, results[2]);
    finish(m);
    add_base(*x, m, true);
    add_converting(*x, results[4]);
    finish(x);
    add_base(*y, x, true);
    add_converting(*y, results[4]);
    finish(y);
    add_converting(*one_way, results[2]);
    finish(one_way);
    add_base(*way, one_way, false);
    add_virtual(*way, 1);
    add_converting(*way, results[4]);
    finish(way);
    add_base(*twice, way, false);
    add_base(*twice, one_way, false);
    add_converting(*twice, results[4]);
    finish(twice);
    // The wrong slot holds a destructor in x, and that of a field runs after it; in y the right result is another class, which has to be
    // converted for x.
    Record* field = start(Tag::Struct);
    add_virtual(*field, 3);
    finish(field);
    for (const bool destroys : {true, false}) {
        a = start(Tag::Struct), b = start(Tag::Struct), m = start(Tag::Struct), x = start(Tag::Struct), y = start(Tag::Struct);
        add_converting(*a, results[0]);
        add_virtual(*a, 1);
        finish(a);
        add_converting(*b, results[0]);
        add_virtual(*b, 2);
        add_virtual(*b, destroys ? 3 : 0);
        if (destroys) add_field(*b, context_.record(field));
        finish(b);
        add_base(*m, a, true);
        add_base(*m, b, false);
        add_converting(*m, results[0]);
        finish(m);
        add_base(*x, m, true);
        add_converting(*x, results[2]);
        finish(x);
        add_base(*y, x, true);
        add_converting(*y, results[4]);
        finish(y);
        Record* z = start(Tag::Struct); // as y, for pointers to members, which do not go through a virtual base
        add_base(*z, x, false);
        add_converting(*z, results[4]);
        finish(z);
    }
    // The vbtable of a base that the class shares has its virtual bases first, whatever the class lists before.
    Record *shares = start(Tag::Struct), *shared = start(Tag::Struct);
    add_base(*shared, one, true);
    finish(shared);
    add_base(*shares, other, true);
    add_base(*shares, shared, false);
    add_virtual(*shares, 0);
    add_converting(*shares, results[0]);
    finish(shares);
    // The virtual destructor is in the second base of a virtual base.
    Record *destroyed = start(Tag::Struct), *inside = start(Tag::Struct), *outside = start(Tag::Struct);
    add_virtual(*destroyed, 3);
    finish(destroyed);
    add_base(*inside, one, false);
    add_base(*inside, destroyed, false);
    finish(inside);
    add_base(*outside, inside, true);
    add_virtual(*outside, 3);
    finish(outside);
    // A class by value goes through a thunk untouched: behind another base, in a virtual base, with a vtordisp.
    Record* value = start(Tag::Struct);
    for (int i = 0; i < 9; ++i) add_field(*value, context_.scalar(TypeKind::Int));
    finish(value);
    const auto add_by_value = [&](Record& r) {
        Function* f = add_virtual(r, 0);
        f->name = "value";
        FunctionType type = *f->type;
        type.result = context_.record(value);
        type.params.push_back(type.result);
        f->type = context_.function(type)->function;
    };
    Record* by_value = start(Tag::Struct);
    add_by_value(*by_value);
    add_field(*by_value, context_.scalar(TypeKind::Int));
    finish(by_value);
    for (unsigned shape = 0; shape < 4; ++shape) {
        Record *r = start(Tag::Struct), *below = start(Tag::Struct);
        add_base(*r, one, false);
        add_base(*r, by_value, shape & 1);
        if (shape & 2) r->default_ctor = Special::UserProvided;
        add_by_value(*r);
        finish(r);
        add_base(*below, other, false);
        add_base(*below, r, true);
        finish(below);
    }
    // An array of a class with a large alignment has its length further in front, where this one has a 0.
    for (unsigned align : {16u, 32u}) {
        Record *zeros = start(Tag::Struct), *aligned = start(Tag::Struct), *both = start(Tag::Struct);
        add_virtual(*zeros, 1);
        for (int i = 0; i < 4; ++i) {
            add_field(*zeros, context_.scalar(TypeKind::LongLong));
            zeros->fields.back().has_initializer = true;
        }
        finish(zeros);
        aligned->align = align;
        add_virtual(*aligned, 3);
        finish(aligned);
        add_base(*both, zeros, false);
        add_base(*both, aligned, false);
        finish(both);
    }
    every_vtordisp();
    every_vector();
}

// What cl does in a thunk to a function in one virtual base when it is called through another that has a vtordisp.
void Generator::every_vtordisp_pragma() {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    const auto make = [&](std::initializer_list<const Record*> bases, bool is_virtual, bool constructor, int function, Vtordisps pragma) {
        Record* r = start(Tag::Struct);
        for (const Record* b : bases) add_base(*r, b, is_virtual);
        if (constructor) r->default_ctor = Special::UserProvided;
        if (function >= 0) add_virtual(*r, static_cast<unsigned>(function));
        r->vtordisps = pragma;
        add_field(*r, context_.scalar(TypeKind::Int));
        return finish(r) ? static_cast<const Record*>(r) : nullptr;
    };
    const Vtordisps usual = Vtordisps::Default;
    Record* empty = start(Tag::Struct);
    finish(empty);
    const Record *data = make({}, false, false, -1, usual), *own = make({}, false, false, 0, usual);
    // The table of its own, of a base in front or behind, only in its own virtual base, beside one; none; and only a destructor.
    const Record* const shared[] = {own, make({own}, true, false, -1, usual), make({data}, true, false, 0, usual), make({own}, false, false, -1, usual),
                                    make({data, own}, false, false, -1, usual), data, empty, make({}, false, false, 3, usual)};
    const Vtordisps all[] = {usual, Vtordisps::None, Vtordisps::Needed, Vtordisps::All};
    for (const Record* const& base : shared)
        for (bool constructor : {false, true})
            for (int function : {-1, 0, 1})
                for (Vtordisps pragma : all) {
                    const Record* const middle = make({base}, true, constructor, function, pragma);
                    if (!middle || &base - shared > 2 || function == 1 || pragma == Vtordisps::Needed) continue;
                    for (bool is_virtual : {false, true})
                        for (Vtordisps above : {usual, Vtordisps::None, Vtordisps::All}) {
                            make({middle}, is_virtual, false, -1, above);
                            make({middle}, is_virtual, true, 0, above);
                        }
                }
}

void Generator::every_vtordisp() {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    struct Above {
        const Record* record;
        bool is_virtual;
    };
    const std::vector<const Record*> results = results_for(*start(Tag::Struct));
    // `functions` are numbers for add_virtual(); 5 is w(), whose result is `result`.
    const auto derive = [&](std::initializer_list<Above> bases, bool constructor, std::initializer_list<unsigned> functions, unsigned result = 0) {
        Record* r = start(Tag::Struct);
        for (const Above& b : bases) add_base(*r, b.record, b.is_virtual);
        if (constructor) r->default_ctor = Special::UserProvided;
        for (unsigned f : functions) {
            if (f == 5) add_converting(*r, results[result]);
            else add_virtual(*r, f);
        }
        add_field(*r, context_.scalar(TypeKind::Int));
        finish(r);
        return static_cast<const Record*>(r);
    };
    const Record *one = derive({}, false, {0, 1, 5}), *other = derive({}, false, {0, 1, 5});
    // Declared in a virtual base and in another one, and overridden once or twice on the way to the last class.
    for (bool overrides : {false, true})
        for (unsigned result : {0u, 1u}) {
            const Record* middle = overrides ? derive({{one, true}, {other, false}}, true, {0, 5}) : derive({{one, true}, {other, false}}, true, {0, 1, 5});
            const Record* last = overrides ? derive({{middle, true}}, false, {0, 1, 5}, result) : derive({{middle, true}, {one, true}}, false, {5}, result);
            derive({{last, true}}, true, {3});
            derive({{derive({{middle, true}, {one, true}}, true, {}), true}}, true, {0});
        }
    // The first class with the vtordisp, which has the table from another base than the overrider, or from one with it; and below it.
    for (bool is_virtual : {false, true})
        for (bool constructor : {false, true}) {
            const Record* overrides = derive({{one, true}}, constructor, {0});
            for (const Record* first : {derive({{one, true}, {overrides, is_virtual}}, true, {1}), derive({{overrides, is_virtual}, {one, true}}, true, {1}),
                                        derive({{derive({{one, true}}, true, {1}), false}, {overrides, is_virtual}}, true, {}),
                                        derive({{derive({{one, true}}, false, {0}), true}, {derive({{overrides, true}}, true, {0}), true}}, true, {0, 1})})
                derive({{first, true}}, true, {3});
        }
    // The class of the overrider twice, in a virtual base and in one that is not. C++ says that this is ambiguous, cl
    // takes it, and the library declines it where the thunk has to find one of the two.
    if (abi_.facts.overriders_compare_classes) {
        const Record* overrides = derive({{one, true}}, false, {5});
        const Record *a = derive({{overrides, false}}, true, {0, 1}), *b = derive({{overrides, true}}, true, {0, 1});
        for (bool is_virtual : {false, true}) derive({{a, is_virtual}, {b, true}}, false, {0, 1});
    }
    // A diamond in which one side converts the result, as clone() does, and the last class converts it again or not; and the
    // same base reached directly and through the side.
    const Record* shape = derive({{derive({}, false, {3, 0}), false}}, false, {5});
    for (bool constructor : {false, true}) {
        const Record *circle = derive({{shape, true}}, constructor, {5}, 1), *named = derive({{shape, true}}, constructor, {1});
        for (unsigned result : {1u, 3u})
            for (const Record* second : {named, shape}) {
                derive({{circle, false}, {second, second == shape}}, constructor, {5}, result);
                derive({{second, second == shape}, {circle, false}}, constructor, {5}, result);
            }
    }
    // Which overridden v0() cl goes on from is decided by all that it overrides, but the origin is another one of those.
    const Record *plain = derive({}, false, {0}), *in_front = derive({}, false, {0});
    for (bool constructor : {false, true}) {
        const Record* first = derive({{plain, false}, {in_front, true}}, constructor, {0});
        const Record* second = derive({{in_front, true}}, constructor, {0});
        for (const Record* both : {derive({{first, true}, {second, true}}, constructor, {0}), derive({{second, true}, {first, true}}, constructor, {0}),
                                   derive({{first, false}, {second, true}}, constructor, {0}), derive({{second, false}, {first, false}}, constructor, {0})})
            derive({{both, true}}, true, {1});
    }
    for (bool constructor : {false, true}) {
        const Record* two = derive({{in_front, true}, {plain, false}}, constructor, {0});
        const Record* passes = derive({{two, false}, {derive({}, false, {0}), true}}, constructor, {});
        derive({{derive({{passes, true}}, constructor, {0}), true}}, true, {1});
    }
    // cl keeps the vtordisp in the thunk of the first, as a base has it with an older override, and forgets it in the second.
    const Record *base = derive({}, false, {0, 1}), *older = derive({{base, true}}, false, {0}), *has = derive({{older, true}}, true, {1});
    derive({{base, true}, {derive({{older, true}}, false, {0}), false}, {has, false}}, false, {});
    derive({{base, true}, {older, true}, {has, false}}, false, {});
    // cl calls w() of the last one by the wrong slot: one of the table of `other`, where a function was added.
    const Record* added = derive({{derive({{one, true}, {other, false}}, true, {0, 5}), false}}, false, {2});
    derive({{added, true}}, false, {5}, 3);
    // The wrong slot of w() is behind the end of a table, and the next one has a thunk to the right function there, with another `this`.
    // Result 2 is not at the start of 4, so that the slot in front of the right one gives another pointer (the mistake `lost_slot`).
    const Record *four = derive({}, false, {0, 1, 5, 3}), *two_slots = derive({}, false, {5, 1}), *third = derive({}, false, {5}, 4);
    derive({{derive({{four, true}, {two_slots, false}}, false, {5}, 2), true}, {third, true}}, false, {5}, 4);
    // A base with a table that cl moves because of an empty one, and a new function in that table.
    Record* empty = start(Tag::Struct);
    finish(empty);
    for (bool is_virtual : {false, true}) {
        Record* r = start(Tag::Struct);
        r->empty_bases = true;
        add_base(*r, plain, false);
        add_base(*r, empty, false);
        if (is_virtual) add_base(*r, in_front, true);
        add_virtual(*r, 0);
        add_virtual(*r, 1);
        finish(r);
    }
    // A function of a class between the one with the pointer and the last, whose result only one of two ways converts.
    const Record* between = derive({{derive({}, false, {0}), false}}, false, {5});
    const Record* converts = derive({{between, true}}, true, {1, 5}, 1);
    for (bool overrides : {false, true}) {
        Record* r = start(Tag::Struct);
        add_base(*r, between, true);
        add_base(*r, converts, true);
        r->default_ctor = Special::UserProvided;
        add_virtual(*r, 0);
        if (overrides) add_converting(*r, results[1]);
        finish(r);
    }
}

// For Microsoft's ABI: what a vector's own alignment does to #pragma pack and to the gap of a vtordisp, alone, in arrays and
// in a class. The second virtual base moves with that gap, so a table shows it, too.
void Generator::every_vector() {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    const QualType vector = context_.vector(context_.scalar(TypeKind::Float), 4);
    const Record* sides[2];
    for (const Record*& side : sides) {
        Record* r = start(Tag::Struct);
        add_virtual(*r, 0);
        add_field(*r, context_.scalar(TypeKind::Int));
        finish(r);
        side = r;
    }
    std::vector<QualType> types = {vector, context_.array(vector, 2), context_.array(context_.array(vector, 1), 2)};
    for (size_t i = 0; i < 2; ++i) {
        Record* holder = start(Tag::Struct);
        add_field(*holder, types[i]);
        if (finish(holder)) types.push_back(context_.record(holder));
    }
    for (QualType type : types)
        for (unsigned pack : {0u, 1u, 8u})
            for (unsigned bases = 0; bases < 2; ++bases) {
                Record* r = start(Tag::Struct);
                r->pack = pack;
                for (const Record* side : sides)
                    if (bases) add_base(*r, side, true);
                if (bases) r->default_ctor = Special::UserProvided;
                if (bases) add_virtual(*r, 0);
                add_field(*r, context_.scalar(TypeKind::Char));
                add_field(*r, type);
                add_field(*r, context_.scalar(TypeKind::Char));
                finish(r);
            }
}

void Generator::every_unaligned_field() {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    const QualType byte = context_.scalar(TypeKind::Char), integer = context_.scalar(TypeKind::Int);
    Record* const small = start(Tag::Struct);
    add_field(*small, context_.scalar(TypeKind::Short));
    add_field(*small, integer);
    finish(small);
    const std::vector<QualType> types = {integer, context_.scalar(TypeKind::Double), context_.record(small), integer}; // the last a bit-field
    for (unsigned pack : {0u, 2u})
        for (size_t only = 0; only <= types.size(); ++only) { // each alone, then all of them
            Record* const r = start(Tag::Struct);
            r->pack = pack;
            add_field(*r, byte);
            for (size_t i = 0; i < types.size(); ++i) {
                if (only != i && only != types.size()) continue;
                add_field(*r, QualType(types[i].type, QualUnaligned));
                r->fields.back().is_bitfield = i == 3;
                r->fields.back().bit_width = i == 3 ? 3 : 0;
            }
            if (!finish(r)) continue;
            Record* const below = start(Tag::Struct);
            add_base(*below, r, false);
            add_field(*below, byte);
            finish(below);
        }
}

void Generator::every_atomic(bool for_calls) {
    if (!abi_.facts.max_padded_atomic) return;
    const QualType byte = context_.scalar(TypeKind::Char), real = context_.scalar(TypeKind::Float), wide = context_.scalar(TypeKind::LongLong);
    std::vector<QualType> values = {byte, context_.scalar(TypeKind::Bool), context_.scalar(TypeKind::UShort), context_.scalar(TypeKind::Int), real, wide, context_.scalar(TypeKind::LongDouble),
                                    context_.pointer(byte), context_.enumeration(enums_[0]), context_.complex(real), context_.vector(real, 4)};
    const std::vector<std::pair<QualType, unsigned>> parts = {{byte, 0}, {byte, 3}, {byte, 5}, {context_.scalar(TypeKind::Int), 3}, {wide, 2}, {byte, 17}, {wide, 3}};
    for (const auto& part : parts) { // 1 (empty), 3, 5, 12, 16, 17 and 24 bytes
        if (for_calls) break;
        Record* r = start(Tag::Struct);
        if (part.second) add_field(*r, context_.array(part.first, part.second));
        if (finish(r)) values.push_back(context_.record(r));
    }
    for (QualType value : values) {
        if (for_calls && layout_of(abi_, value)->size > 8) continue; // reading one can take a library, libatomic
        const QualType atomic = context_.atomic(value);
        const std::vector<std::vector<QualType>> shapes = {{atomic}, {atomic, atomic}, {atomic, value}, {byte, atomic, byte}, {real, atomic}, {context_.array(atomic, 2)}};
        for (const std::vector<QualType>& shape : shapes)
            for (unsigned pack : {0u, 1u, 4u}) {
                if (pack && for_calls) continue;
                Record* r = start(Tag::Struct);
                r->pack = pack;
                for (QualType t : shape) add_field(*r, t);
                if (!finish(r) || pack) continue;
                Record* below = start(Tag::Struct); // in the padding at its end, or not
                add_base(*below, r, false);
                add_field(*below, byte);
                finish(below);
            }
        Record* either = start(Tag::Union);
        add_field(*either, atomic);
        add_field(*either, byte);
        finish(either);
    }
}

QualType Generator::random_type(unsigned depth) {
    if (depth < 2 && random_.chance(15)) {
        // Two draws in one call would come in the order the host's compiler likes, and one seed mean two programs.
        const QualType element = random_type(depth + 1);
        return context_.array(element, 1 + random_.below(4));
    }
    if (!records_.empty() && random_.chance(30)) {
        const Record* r = random_.pick(records_);
        const Result<RecordTraits> t = record_traits(abi_, *r);
        const Result<RecordLayout> l = record_layout(abi_, *r);
        const bool gcc = abi_.target.compiler == Compiler::Gcc;
        // Mostly classes that leave the outer one usable, and never ones that grow without end.
        const bool easy = t && t->dtor.state == RecordTraits::Member::Usable &&
                          t->default_ctor.state == RecordTraits::Member::Usable;
        if (t && !t->abstract && l && l->size < 256 && !holds_empty_array(*r) && !(gcc && holds_const_class(*r)) &&
            (easy || random_.chance(10)))
            return context_.record(r);
    }
    return random_.pick(scalars_);
}

void Generator::random_record(const Features& features) {
    Record* r = start(random_.chance(15) ? Tag::Union : random_.chance(50) ? Tag::Struct : Tag::Class);
    const bool is_union = r->tag == Tag::Union;
    if (features.bases && !is_union && random_.chance(70)) {
        const unsigned bases = 1 + random_.below(3);
        for (unsigned i = 0; i < bases; ++i) {
            // Often a recent class, so that hierarchies get deep.
            const size_t recent = std::min<size_t>(records_.size(), 60);
            const Record* base = random_.chance(60) ? records_[records_.size() - 1 - random_.below(static_cast<unsigned>(recent))]
                                                    : random_.pick(records_);
            const Result<RecordTraits> t = record_traits(abi_, *base);
            const Result<RecordLayout> l = record_layout(abi_, *base);
            bool fits = base->tag != Tag::Union && !base->is_final && t && t->dtor.state == RecordTraits::Member::Usable &&
                        (t->default_ctor.state == RecordTraits::Member::Usable || random_.chance(5)) && l && l->size < 512;
            fits &= abi_.target.compiler != Compiler::Gcc || !holds_const_class(*base);
            for (const Base& b : r->bases) fits &= b.record != base;
            fits &= !holds_empty_array(*base);
            if (!fits) continue;
            add_base(*r, base, random_.chance(35));
            r->bases.back().access = random_.chance(80)   ? Access::Public
                                     : random_.chance(50) ? Access::Protected
                                                          : Access::Private;
            if (abi_.target.compiler == Compiler::Msvc && mixes_virtual(*r)) r->bases.pop_back();
            else if (features.overriding && results_for(*r).empty()) r->bases.pop_back();
        }
    }
    if (features.bases && !is_union && abi_.facts.cxx_abi == CxxAbi::Microsoft) {
        r->empty_bases = random_.chance(10);
        if (random_.chance(20)) r->vtordisps = static_cast<Vtordisps>(1 + random_.below(3));
    }
    if (features.alignment) {
        if (random_.chance(25)) r->pack = 1u << random_.below(5);
        if (random_.chance(15) && abi_.target.compiler != Compiler::Msvc) r->packed = true;
    }
    // Wider than their type. Clang refuses them where it follows Microsoft.
    const bool wide = abi_.facts.cxx_abi == CxxAbi::Itanium && abi_.facts.bitfields != BitFields::MicrosoftByClang;
    const unsigned fields = random_.below(6);
    for (unsigned i = 0; i < fields; ++i) {
        if (features.bitfields && random_.chance(40)) {
            const QualType type = random_.pick(integers_);
            const unsigned bits = static_cast<unsigned>(layout_of(abi_, type)->size * 8);
            add_field(*r, type);
            Field& f = r->fields.back();
            f.is_bitfield = true;
            f.bit_width = random_.chance(10) ? 0 : 1 + random_.below(type.type->kind == TypeKind::Bool ? 1 : bits);
            if (wide && random_.chance(5)) f.bit_width = bits + random_.below(100);
            if (!f.bit_width || random_.chance(8)) f.name.clear();
            if (features.no_unique_address && abi_.target.compiler == Compiler::Gcc) f.no_unique_address = random_.chance(10);
        } else {
            QualType type = random_type(0);
            if (features.atomics && random_.chance(40) && layout_of(abi_, context_.atomic(type))) type = context_.atomic(type);
            add_field(*r, type);
            Field& f = r->fields.back();
            const Record* record = record_of(f.type);
            // Not where the alignment is above 8: compilers write such a field with aligned stores, even in a base that
            // #pragma pack of the class around it has misaligned.
            if (features.specials && !is_union && !record && f.type.type->kind != TypeKind::Atomic && random_.chance(5)) // Clang takes no {} for one
                f.has_initializer = layout_of(abi_, f.type)->align <= 8;
            if (features.no_unique_address) f.no_unique_address = random_.chance(f.type.type->kind == TypeKind::Record ? 60 : 15);
            if (features.alignment && random_.chance(12))
                f.align = static_cast<unsigned>(layout_of(abi_, f.type)->align) << random_.below(3);
        }
        if (features.access && !is_union && random_.chance(15))
            r->fields.back().access = random_.chance(50) ? Access::Private : Access::Protected;
    }
    // Virtual bases come behind the fields, and an array without elements has to be the last.
    if (random_.chance(is_union ? 20 : 3) && !has_virtual_bases(*r)) {
        const QualType element = random_type(1);
        if (element.type->kind != TypeKind::Array) {
            bool unsized = may_be_unsized(element) && random_.chance(50);
            if (unsized && abi_.target.compiler == Compiler::Gcc)
                if (const Record* of = record_of(element)) { // GCC stops at a destructor that would have to destroy them: "unknown array size in delete"
                    const Result<RecordTraits> traits = record_traits(abi_, *of);
                    unsized = traits && traits->dtor.trivial;
                }
            add_field(*r, unsized ? context_.unsized_array(element) : context_.array(element, 0));
        }
    }
    if (features.bases && !is_union)
        for (unsigned name = 0; name < 4; ++name)
            if (random_.chance(15)) {
                Function* f = add_virtual(*r, name);
                f->is_pure = random_.chance(10);
            }
    if (features.overriding && !is_union && r->methods.size() > 1 && random_.chance(20)) { // a function template
        const Function* const of = random_.pick(r->methods);
        const size_t before = random_.below(static_cast<unsigned>(r->methods.size()));
        if (of->kind == FunctionKind::Method) {
            EarlierName earlier;
            earlier.function = of, earlier.before = before;
            r->earlier_names.push_back(earlier);
        }
    }
    if (features.overriding && !is_union) {
        if (random_.chance(15)) add_virtual(*r, 4);
        if (random_.chance(25)) {
            const std::vector<const Record*> results = results_for(*r);
            const bool pure = random_.chance(5); // the order of two draws in one expression is the compiler's, and a seed has to give the same everywhere
            const Record* const result = random_.pick(results);
            add_converting(*r, result)->is_pure = pure;
        }
    }
    if (features.specials) {
        for (Special Record::*s : kSpecials)
            if (random_.chance(10)) r->*s = kWritten[random_.below(s == &Record::dtor ? 2 : 3)];
        for (std::vector<CopyFunction>* more : {&r->more_copy_ctors, &r->more_assigns})
            if (random_.chance(5)) {
                CopyFunction f;
                f.is_template = random_.chance(50);
                f.takes = static_cast<CopyFunction::Takes>(random_.below(7));
                if (f.takes == CopyFunction::Value && more == &r->more_copy_ctors) f.takes = CopyFunction::Ref;
                f.written = random_.chance(50) ? Special::Deleted : Special::UserProvided;
                f.before_usual = random_.chance(50);
                if (f.is_template || (f.takes != CopyFunction::ConstRef && f.takes != CopyFunction::MovedRef)) more->push_back(f);
            }
        r->has_other_ctors = random_.chance(5);
        if (r->has_other_ctors) r->other_ctors = static_cast<OtherCtors>(random_.below(3));
        // C++20 makes an aggregate from its first base in parentheses, which looks like a copy where the base has a template for it.
        if (!r->bases.empty() && r->default_ctor == Special::Implicit) r->default_ctor = Special::Defaulted;
        if (r->has_other_ctors || r->default_ctor != Special::Implicit) r->has_explicit_ctor = random_.chance(50);
        // `= default` may not take `const T&` where a part is only copied from `T&`; cl takes it.
        Records inside(abi_);
        const auto from_const = [&](const Record* part, bool assigns) {
            if (!part || !inside.traits(*part)) return true;
            const Records::Copies& copies = inside.copies(*part);
            return (assigns ? copies.assigns : copies.ctors).takes_const();
        };
        for (bool assigns : {false, true}) {
            Special& copy = assigns ? r->copy_assign : r->copy_ctor;
            for (const Base& b : r->bases)
                if (copy == Special::Defaulted && !from_const(b.record, assigns)) copy = Special::Implicit;
            for (const Field& f : r->fields)
                if (copy == Special::Defaulted && !from_const(record_of(f.type), assigns)) copy = Special::Implicit;
        }
        // An abstract class cannot be a parameter.
        const Result<RecordTraits> now = record_traits(abi_, *r);
        if (now && now->abstract)
            for (size_t i = r->more_assigns.size(); i-- > 0;)
                if (r->more_assigns[i].takes == CopyFunction::Value) r->more_assigns.erase(r->more_assigns.begin() + i);
    }
    for (const Function* m : r->methods)
        if (m->kind == FunctionKind::Destructor && m->is_pure) r->dtor = Special::UserProvided;
    if (features.alignment && random_.chance(12)) {
        const Result<RecordLayout> natural = record_layout(abi_, *r);
        if (natural && natural->align <= 32) r->align = static_cast<unsigned>(natural->align) << random_.below(3);
    }
    finish(r);
}

void Generator::random_records(unsigned count, const Features& features) {
    const size_t goal = records_.size() + count;
    random_now_ = true;
    while (records_.size() < goal) random_record(features);
    random_now_ = false;
}

void Generator::every_small_inheritance() {
    with_tables_ = true;
    struct How {
        bool is_virtual;
        Access access;
    };
    std::vector<How> all;
    for (bool is_virtual : {false, true})
        for (Access access : {Access::Public, Access::Protected, Access::Private}) all.push_back(How{is_virtual, access});
    Record* shared = start(Tag::Struct);
    add_virtual(*shared, 0);
    finish(shared);
    std::vector<const Record*> sides = {shared};
    for (const How& how : all) {
        Record* r = start(Tag::Struct);
        add_base(*r, shared, how.is_virtual, how.access);
        add_virtual(*r, 1);
        if (finish(r)) sides.push_back(r);
    }
    const std::vector<const Record*> below = sides;
    // A virtual base that is there once and has a base itself: is that one seen again on the second way?
    Record* twice[3];
    for (int i = 0; i < 3; ++i) {
        twice[i] = start(Tag::Struct);
        if (i < 2) add_base(*twice[i], sides[1], true);
        else add_base(*twice[i], twice[0], false), add_base(*twice[i], twice[1], false);
        finish(twice[i]);
    }
    for (const Record* a : below)
        for (const How& how : all) {
            Record* r = start(Tag::Struct);
            add_base(*r, a, how.is_virtual, how.access);
            if (a != shared) finish(r);
        }
    for (const Record* a : below)
        for (const Record* b : below)
            for (const How& of_a : {How{false, Access::Public}, How{true, Access::Public}, How{false, Access::Private}})
                for (const How& of_b : {How{false, Access::Public}, How{true, Access::Private}}) {
                    if (a == b) continue;
                    Record* r = start(Tag::Struct);
                    add_base(*r, a, of_a.is_virtual, of_a.access);
                    add_base(*r, b, of_b.is_virtual, of_b.access);
                    if (abi_.target.compiler != Compiler::Msvc || !mixes_virtual(*r)) finish(r);
                }
}

void Generator::every_moved_base() {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    with_tables_ = true;
    struct Above {
        const Record* record;
        bool is_virtual;
    };
    const auto derive = [&](std::initializer_list<Above> bases, bool field = false) -> const Record* {
        Record* r = start(Tag::Struct);
        for (const Above& b : bases) add_base(*r, b.record, b.is_virtual);
        if (field) add_field(*r, context_.scalar(TypeKind::Int));
        return finish(r) ? r : nullptr;
    };
    const Record* fronts[3];
    for (unsigned i = 0; i < 3; ++i) {
        Record* r = start(Tag::Struct);
        add_virtual(*r, i);
        add_field(*r, context_.scalar(TypeKind::Int));
        finish(r);
        fronts[i] = r;
    }
    const Record *empty = derive({}), *other = derive({}), *third = derive({});
    const Record *above = derive({{empty, false}}), *two = derive({{empty, false}, {other, false}});
    for (const Record* last : {empty, above, two}) {
        const Record* second = derive({{fronts[1], false}, {last, false}}); // the same one a second time
        for (const Record* middle : {derive({{fronts[0], false}, {last, false}}), derive({{last, false}, {fronts[0], true}}),
                                     derive({{fronts[0], false}, {last, false}}, true)}) { // the last one does not move
            const Record* below[] = {middle, derive({{fronts[1], false}, {middle, false}}), derive({{fronts[1], false}, {middle, true}}),
                                     derive({{middle, false}, {fronts[1], false}}), derive({{middle, false}, {third, false}}),
                                     derive({{middle, false}, {second, false}})};
            for (const Record* one : below) {
                if (!one) continue;
                if (one != middle) derive({{fronts[2], false}, {one, false}}), derive({{fronts[2], false}, {one, true}});
                if (one == below[5]) continue; // no conversion: it has the empty one twice
                std::set<const Record*> bases;
                collect_bases(*one, bases);
                for (const Record* result : {empty, above, two, third}) {
                    if (!bases.count(result)) continue;
                    Record *first = start(Tag::Struct), *converts = start(Tag::Struct);
                    add_converting(*first, result);
                    if (!finish(first)) continue;
                    add_base(*converts, first, false);
                    add_converting(*converts, one);
                    finish(converts);
                }
            }
        }
    }
    // The second base is at offset zero and has its virtual base from another table then. cl does not see that this changes a
    // pointer to member (docs/verification.md), in the form that a class has by itself and in the largest one.
    for (MemberPointersNeeded needed : {MemberPointersNeeded::AfterClass, MemberPointersNeeded::BeforeClass}) {
        const auto with = [&](std::initializer_list<Above> bases, std::initializer_list<unsigned> functions) -> const Record* {
            Record* r = start(Tag::Struct);
            for (const Above& b : bases) add_base(*r, b.record, b.is_virtual);
            for (unsigned f : functions) add_virtual(*r, f);
            add_field(*r, context_.scalar(TypeKind::Int));
            r->member_pointers_needed = needed;
            finish(r);
            return r;
        };
        const Record* const shares = with({{with({}, {3}), true}}, {});
        with({{shares, false}, {with({{with({}, {0, 1}), true}}, {0, 2}), false}}, {3});
        // On the way back to a base behind another one it keeps the place of the vbtable pointer of the derived class.
        with({{with({}, {3}), false}, {with({{with({}, {0, 1}), true}}, {0}), false}}, {});
    }
}

void Generator::random_vtordisps(unsigned count) {
    if (abi_.facts.cxx_abi != CxxAbi::Microsoft) return;
    with_tables_ = true;
    random_now_ = true;
    while (count) {
        std::vector<const Record*> family;
        const bool deep = random_.chance(50); // more classes, and nearly all bases virtual
        for (unsigned size = (deep ? 6 : 3) + random_.below(deep ? 6 : 5); size && count; --size, --count) {
            Record* r = start(Tag::Struct);
            std::vector<const Record*> left = family;
            for (unsigned bases = family.empty() ? 0 : random_.below(deep ? 5 : 4); bases && !left.empty(); --bases) {
                const size_t which = random_.chance(40) ? left.size() - 1 : random_.below(static_cast<unsigned>(left.size()));
                add_base(*r, left[which], random_.chance(deep ? 85 : 60));
                left.erase(left.begin() + static_cast<std::ptrdiff_t>(which));
                if (mixes_virtual(*r) || results_for(*r).empty()) r->bases.pop_back();
            }
            if (random_.chance(60)) r->default_ctor = Special::UserProvided;
            if (random_.chance(30)) r->vtordisps = static_cast<Vtordisps>(1 + random_.below(3));
            for (unsigned name : {0u, 1u, 3u})
                if (random_.chance(name == 3 ? 20 : 40)) add_virtual(*r, name);
            if (random_.chance(40)) add_converting(*r, random_.pick(results_for(*r)));
            if (random_.chance(60)) add_field(*r, context_.scalar(TypeKind::Int));
            if (finish(r)) family.push_back(r);
        }
    }
    random_now_ = false;
}

void Generator::random_families(unsigned count) {
    with_tables_ = true;
    random_now_ = true;
    while (count) {
        std::vector<const Record*> family;
        for (unsigned size = 3 + random_.below(5); size && count; --size, --count) {
            Record* r = start(random_.chance(50) ? Tag::Struct : Tag::Class);
            std::vector<const Record*> left = family;
            for (unsigned bases = family.empty() ? 0 : random_.below(4); bases && !left.empty(); --bases) {
                const size_t which = random_.below(static_cast<unsigned>(left.size()));
                const bool is_virtual = random_.chance(40);
                const unsigned access = random_.below(100);
                add_base(*r, left[which], is_virtual, access < 60 ? Access::Public : access < 85 ? Access::Protected : Access::Private);
                left.erase(left.begin() + static_cast<std::ptrdiff_t>(which));
                if (abi_.target.compiler == Compiler::Msvc && mixes_virtual(*r)) r->bases.pop_back();
            }
            if (random_.chance(70)) add_virtual(*r, random_.below(3));
            if (random_.chance(40)) add_field(*r, context_.scalar(random_.chance(50) ? TypeKind::Int : TypeKind::Char));
            if (finish(r)) family.push_back(r);
        }
    }
    random_now_ = false;
}

const char* Declarations::keyword(Tag tag) {
    return tag == Tag::Struct ? "struct " : tag == Tag::Class ? "class " : "union ";
}
TemplateArg Declarations::type_arg(QualType t) {
    TemplateArg a;
    a.type = t;
    return a;
}
const Scope* Declarations::add_scope(const Scope* parent, const std::string& name, bool is_inline, const std::string& tag) {
    Scope* s = c_.new_scope();
    s->kind = is_inline ? ScopeKind::InlineNamespace : ScopeKind::Namespace;
    s->parent = parent;
    s->name = name;
    if (!tag.empty()) s->abi_tags.push_back(tag);
    const std::string mark = tag.empty() ? "" : " LR_ABI_TAG(\"" + tag + "\")";
    world_ += in_namespaces(parent, (is_inline ? "inline namespace " : "namespace ") + name + mark + " {}");
    return s;
}
Record* Declarations::new_record(const Scope* scope, Tag tag, const std::string& name, const std::vector<std::string>& tags) {
    Record* r = c_.new_record();
    r->name = name;
    r->scope = scope;
    r->tag = tag;
    r->complete = true;
    r->abi_tags = tags;
    return r;
}
Function* Declarations::new_function(const Scope* scope, FunctionKind kind, const std::string& name, const FunctionType& type) {
    Function* f = c_.new_function();
    f->scope = scope;
    f->kind = kind;
    f->name = name;
    f->type = c_.function(type)->function;
    return f;
}
const Scope* Declarations::inside(const Function& f) {
    Scope* s = c_.new_scope();
    s->kind = ScopeKind::Function;
    s->parent = f.scope;
    s->function = &f;
    return s;
}

} // namespace verify
