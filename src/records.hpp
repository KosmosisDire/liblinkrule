// Internal: everything the rules work out about classes. One Records object lives as long as a Session and works out each
// class once, however often and by whichever question it is asked for. It knows a class by its address: never give it one that is made
// for a question and gone afterwards (member_pointer_form() has Records of its own for that). Layouts are in layout*.cpp, traits in traits.cpp.
#pragma once
#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <tuple>

#include "linkrule/abi.hpp"

namespace linkrule {

// What a class inherits, which decides how Microsoft represents and names pointers to its members: the value is also the
// number of extra 4-byte offsets in a pointer to a member function. Unknown is a class that is not complete.
enum class Inheritance { Single, Multiple, Virtual, Unknown };
Inheritance inheritance_of(const Record& record);
// Record::member_pointers_needed, or what the fields and bases show if that is earlier.
MemberPointersNeeded first_needed(const Record& record);
bool has_virtual_bases(const Record& record);     // also those of its bases
bool has_virtual_functions(const Record& record); // the same
// Adds the class and all its bases; false when one was there already.
bool collect_bases(const Record& record, std::set<const Record*>& out);

// The class behind a type, through any arrays; null for everything else.
const Record* record_of(QualType type);
QualType element_of(QualType type); // what an array of arrays consists of in the end, with the qualifiers of all; any other type itself
// Whether an array without elements is anywhere inside: `T x[0]` or `T x[]`, or with `unsized` only the second. Compilers let
// such a class be few things but the last field of another.
bool holds_empty_array(const Record& r, bool unsized = false);
// Whether this is so for a class or any of its bases.
template <class Is> bool any_in_hierarchy(const Record& r, const Is& is) {
    return is(r) || std::any_of(r.bases.begin(), r.bases.end(), [&is](const Base& b) { return any_in_hierarchy(*b.record, is); });
}
inline bool is_or_has_base(const Record& r, const Record& base) {
    return any_in_hierarchy(r, [&base](const Record& one) { return &one == &base; });
}
inline bool meet(const std::set<const Record*>& a, const std::set<const Record*>& b) {
    return std::any_of(a.begin(), a.end(), [&b](const Record* r) { return b.count(r) != 0; });
}
bool is_std(const Scope* scope);    // the namespace std
inline bool is_reference(QualType type) {
    return type.type->kind == TypeKind::LValueRef || type.type->kind == TypeKind::RValueRef;
}
// Whether a class with only this bit-field is empty.
inline bool is_no_data(const Field& f, const AbiFacts& facts) {
    return !f.bit_width || (f.name.empty() && facts.unnamed_bitfields_leave_empty);
}

// The virtual bases, direct and inherited, each after its own virtual bases.
void collect_virtual_bases(const Record& r, std::vector<const Record*>& out);

// A destructor is virtual, written or not, when that of any base is.
bool has_virtual_dtor(const Record& r);

// Two member functions with one signature: in a base and a derived class, the second overrides the first.
bool same_function(const Function& a, const Function& b);

// The bases of a class as the binary interface needs them, beside what callers see.
struct ClassLayout : RecordLayout {
    uint64_t nv_size = 0; // without virtual bases: what a derived class reserves for this base
    uint64_t nv_align = 1;
    const Record* primary_base = nullptr; // the base whose vtable pointer this class shares
    bool primary_base_is_virtual = false; // Itanium only
    bool no_data = false; // empty in the sense of the binary interface: unlike std::is_empty, a union can be
    bool packed = false;
    bool nearly_empty = false; // Itanium 2.4: nothing but a vtable pointer
    bool spreads_empties = false; // GCC, of an empty class: another empty one is inside and not at its start
    uint64_t empty_align = 1; // what it asks for as an empty base or [[no_unique_address]] field
    uint64_t largest_empty = 0; // the size of the largest empty class anywhere inside
    bool of_size_zero = false; // Itanium only: before the rule that every object takes a byte
    // Microsoft
    std::set<const Record*> vtordisps; // the virtual bases with four bytes before them that adjust `this` during construction
    uint64_t required_align = 1; // from alignas, which #pragma pack cannot lower
    bool leads_with_empty = false;
    bool ends_with_empty = false;
    // Without bases, and one byte of empty [[msvc::no_unique_address]] fields: as the first base it takes no room.
    bool one_overlapping_byte = false;
    // The base offsets before an empty base was moved inside the class by one byte. Nothing in it if none was.
    std::vector<uint64_t> unmoved_base_offsets;

    uint64_t virtual_offset(const Record& base) const {
        for (const VirtualBase& v : virtual_bases)
            if (v.record == &base) return v.offset;
        return 0;
    }
};

// Whether copying, moving and destroying a class needs code of its own when it is passed or returned by value. Differs from
// RecordTraits only through [[clang::trivial_abi]], on the class or on something inside it.
struct CallTraits {
    bool copy = false, move = false, dtor = false; // true: needs no code
    bool by_value = false;                         // RecordTraits::trivial_for_calls
};

// What a copy or a move starts from.
// What a T is copied from: const T&, T&, const T&&, T&&, and the same with volatile.
enum class CopySource { Const, Object, MovedConst, Moved, ConstVolatile, Volatile, MovedConstVolatile, MovedVolatile };

// Every constructor, or every assignment, of a class that takes an object of the class itself: written, given by a template or
// made by the compiler.
struct CopyFunctions {
    struct Candidate {
        CopyFunction::Takes takes;
        bool is_template;
        RecordTraits::Member member;
        Access access;
        bool is_explicit; // it passes nothing by value
    };
    std::vector<Candidate> candidates;
    // Of assignments that take a value, for each CopySource: whether a constructor of the class takes that at all, as far as the
    // compiler asks, and whether the value can be made and destroyed by everybody. Only the class itself is asked for the second: one
    // around it goes by the assignment that is chosen.
    struct Argument { bool taken = true, made = true; } arguments[8];
    // Whether none of those that C++ calls a copy, or a move, would need code: compilers look at all of them, not at the one that
    // is chosen. Which ones count is theirs to say.
    bool quiet_copies = true, quiet_moves = true;
    bool can_copy = false, can_move = false; // one of those is not deleted
    bool lost_move = false; // its own move cannot exist, so C++ copies instead ([over.match.funcs], CWG1402)
    // One of those takes `T&` or another reference that is not `const T&`, which older Clangs never pass an object without, whatever its
    // parts and trivial_abi say. Deleted ones only count where a deleted copy does (calls_ignore_moves).
    bool others_run_code = false;
    bool has_quiet_copy = false;             // one copy is not deleted and needs no code, whatever the others do

    // How cl looks at it: whatever a part is copied from, it asks the part's copy from a const object; and passing the class asks the
    // copy that is declared last.
    bool part_is_quiet = true, last_is_quiet = true;
    Access part_access = Access::Public; // of the first of the two

    // The one that C++ chooses, null if there is none or no best one. Nothing else may decide which function copies a class.
    // With `passes` among those that can make an argument ([over.match.copy]).
    const Candidate* chosen(CopySource from, bool passes = false) const;
    Access access(CopySource from, bool passes = false) const; // of that one
    // What it is. Absent if none takes that, and Deleted if there is no best one.
    RecordTraits::Member used(CopySource from, bool passes = false) const;
    bool accepts(const Candidate& c, CopySource from, bool passes = false) const;
    bool takes_const() const; // whether one that is no move and no template takes an object that is const
    // Whether one that needs code can be chosen for something.
    bool may_run_code() const;
};

class Records {
public:
    explicit Records(const Abi& abi) : abi_(abi), facts_(abi_.facts) {}
    Records(const Records&) = delete;
    Records& operator=(const Records&) = delete;
    const Abi& abi() const { return abi_; }

    const AbiFacts& facts() const { return facts_; }

    // Whether a field has [[no_unique_address]]. A compiler that does not know the attribute ignores it, and so does GCC on a
    // bit-field, where the others refuse it. What it does to the room of a field is overlapping_class().
    bool overlaps(const Field& f) const { return f.no_unique_address && !f.is_bitfield && facts_.has_overlapping_fields; }
    // The class of a field that may share its room with others. Null for every other field: a number, an enumeration, a pointer,
    // a vector or an array, also one of classes, takes the same room with the attribute as without. What the attribute still does
    // there asks overlaps(): Empties::find_place() for empty classes in an array, and plain data for GCC.
    const Record* overlapping_class(const Field& f) const {
        return overlaps(f) && f.type.type->kind == TypeKind::Record ? f.type.type->record : nullptr;
    }

    // What an alignas asks for, 0 if nothing.
    unsigned asked_align(unsigned written) const {
        return facts_.max_alignas && written > facts_.max_alignas ? 0 : written;
    }

    Result<SizeAlign> size_of(QualType type);
    const Result<ClassLayout>& layout(const Record& record);
    // Without trivial_for_calls, which can depend on the size: record_traits() adds it.
    const Result<RecordTraits>& traits(const Record& record);
    const Result<CallTraits>& calls(const Record& record);
    struct Copies {
        CopyFunctions ctors, assigns;
    };
    const Copies& copies(const Record& record) const { return copies_.at(&record); } // of a class whose traits are known

    // What is worth keeping of the answers about virtual tables, because each needs whole tables. They are filled where they are worked
    // out: `virtual_calls` in call_of(), only with answers, by class, function (null: a destructor that nobody wrote), variant and
    // `for_pointer`; `virtual_tables` in virtual_tables().
    typedef std::tuple<const Record*, const Function*, StructorVariant, bool> CallKey;
    std::map<CallKey, VirtualCall> virtual_calls;
    std::map<const Record*, std::unique_ptr<Result<VirtualTables>>> virtual_tables;

private:
    Result<ClassLayout> work_out_layout(const Record& record);
    Result<RecordTraits> work_out_traits(const Record& record);
    Result<CallTraits> work_out_calls(const Record& record);

    const Abi abi_;
    const AbiFacts& facts_;
    // What a class consists of comes before it, from the innermost out and by a list of our own: std::variant of cl's library is two classes
    // deep for each alternative, and each on top of the other would take more stack than some threads have.
    template <class T> const Result<T>& once(std::map<const Record*, std::unique_ptr<Result<T>>>& known, const Record& r, Result<T> (Records::*work_out)(const Record&)) {
        struct Waiting {
            const Record* record;
            Result<T>* to;
            size_t next; // of its bases and fields
        };
        const auto enter = [&known](const Record& one) {
            std::unique_ptr<Result<T>>& slot = known[&one];
            // Replaced below; a class that contains itself finds this error.
            slot.reset(new Result<T>(invalid("class '" + one.name + "' contains itself")));
            return Waiting{&one, slot.get(), 0};
        };
        const auto found = known.find(&r);
        if (found != known.end()) return *found->second;
        std::vector<Waiting> open(1, enter(r));
        Result<T>* const asked = open[0].to;
        while (!open.empty()) {
            Waiting& last = open.back();
            const std::vector<Base>& bases = last.record->bases;
            const std::vector<Field>& fields = last.record->fields;
            if (last.next < bases.size() + fields.size()) {
                const size_t at = last.next++;
                const Record* part = at < bases.size() ? bases[at].record : fields[at - bases.size()].type.type ? record_of(fields[at - bases.size()].type) : nullptr;
                if (part && !known.count(part)) open.push_back(enter(*part));
                continue;
            }
            const Result<T> done = (this->*work_out)(*last.record);
            *last.to = done;
            open.pop_back();
        }
        return *asked;
    }

    std::map<const Record*, std::unique_ptr<Result<ClassLayout>>> layouts_;
    std::map<const Record*, std::unique_ptr<Result<RecordTraits>>> traits_;
    std::map<const Record*, std::unique_ptr<Result<CallTraits>>> calls_;
    std::map<const Record*, Copies> copies_;
};

// What record_traits() answers, for rules that need it themselves.
Result<RecordTraits> traits_of(Records& all, const Record& record);

// The two sets of rules. Every base and field is known to have a layout and traits already.
Result<ClassLayout> itanium_layout(Records& all, const Record& record);
Result<ClassLayout> microsoft_layout(Records& all, const Record& record);

// The form of a pointer to members of a class. Microsoft's compiler does not count the bases: several that are all at
// offset zero are as good as one.
Result<Inheritance> member_pointer_form(Records& all, const Record& of);

inline uint64_t round_up(uint64_t n, uint64_t align) { return (n + align - 1) / align * align; }

// The class that a function returns a pointer or reference to: only then can one override another with a different result.
inline const Record* covariant_class(QualType t) {
    if (!t.type || (t.type->kind != TypeKind::Pointer && !is_reference(t))) return nullptr;
    return t.type->element.type && t.type->element.type->kind == TypeKind::Record ? t.type->element.type->record : nullptr;
}

} // namespace linkrule
