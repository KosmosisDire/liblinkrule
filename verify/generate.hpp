// Makes classes to test with: every small one, and random larger ones. Shared by every check that needs classes.
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "verify/check.hpp"

namespace verify {

class Random {
public:
    explicit Random(uint64_t seed) : state_(seed) {}
    uint64_t next() { // splitmix64
        uint64_t z = (state_ += 0x9E3779B97F4A7C15u);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9u;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBu;
        return z ^ (z >> 31);
    }
    // Two choices never go into the arguments of one call: compilers evaluate those in different orders, and a seed must
    // give the same program whatever built the generator.
    unsigned below(unsigned n) { return static_cast<unsigned>(next() % n); }
    bool chance(unsigned percent) { return below(100) < percent; }
    template <class T> const T& pick(const std::vector<T>& from) { return from[below(static_cast<unsigned>(from.size()))]; }

private:
    uint64_t state_;
};

linkrule::Field& add_field(linkrule::Record& r, const std::string& name, linkrule::QualType type);
linkrule::Base& add_base(linkrule::Record& r, const linkrule::Record* base, bool is_virtual = false, linkrule::Access access = linkrule::Access::Public);

// Which parts of the language the generated classes use.
struct Features {
    bool specials = true;  // constructors, assignments and destructors, written, defaulted or deleted
    bool access = true;    // private and protected fields
    bool bases = false;    // single, multiple and virtual inheritance, and virtual functions
    bool bitfields = false;
    bool alignment = false; // alignas, #pragma pack and packed
    bool no_unique_address = false;
    bool atomics = false; // fields of _Atomic(T), where the compiler has it
    bool overriding = false; // with `bases`: overloads and results that differ from the overridden function's
};

// Classes in an order in which each only uses earlier ones, with names that are unique in one Generator.
class Generator {
public:
    Generator(linkrule::Context& context, const linkrule::Abi& abi, uint64_t seed);

    // Every struct and union of up to three fields taken from a short list of types that differ in size and alignment.
    void every_small_record();
    // Every state of one special member and of each pair of them, and what each does to a class that contains it.
    void every_special_member();
    // Every way to take an object of the class itself, as a constructor or an assignment, written, defaulted, deleted or from a
    // template, and with `pairs` every two of them; and classes that hold such a one, derive from it, and hold one that holds it.
    void every_copy_function(bool pairs);
    // Fields of class type that are volatile: only a copy from a volatile object copies them, and no assignment reaches them.
    void every_volatile_field();
    // Anonymous unions and structs, in each other, too, around numbers, bit-fields and classes with every kind of copy.
    void every_anonymous();
    // Special members that are private or protected, with and without friends, and classes that hold or derive from those.
    void every_unreachable();
    // Private functions and a class inside the one that has them, or inside a friend, one or two levels deep.
    void every_class_inside();
    // C++20: two templates that take the same, of which the more constrained one is chosen.
    void every_beaten_template();
    // `T& operator=(T)` alone and beside others, with every kind of constructor that has to make the argument, and classes around it.
    void every_assigned_value();
    // One to five floating-point, complex or vector members of one type, alone, nested, in arrays and unions, and with one
    // that differs.
    void every_homogeneous();
    // One or two numbers or vectors of a type that have a base, empty, virtual or neither, or an empty [[no_unique_address]]
    // member, and classes and unions that hold such a class. Two bases with data, also with an empty one between them, and
    // what derives from those.
    void every_with_base();
    // Classes whose member pointers are larger than others in Microsoft's ABI: with two bases, a virtual base, and none yet,
    // and classes that hold such pointers.
    std::vector<const linkrule::Record*> every_inheritance();
    // Classes that hold a pointer to a member of themselves, as a field and inside others, with every kind of base. With `in_bases`
    // also those whose base holds it.
    void every_own_pointer(bool in_bases);
    // Classes with one virtual function in several tables, of which a pointer to it names one.
    void every_table_choice();
    // Classes with a destructor of their own, alone and with a copy or a move, of 4 to 24 bytes.
    void every_destroyed();
    // Classes of one or two numbers or vectors whose copy constructor or destructor is their own, and classes that hold
    // those that only have the copy.
    void every_copied();
    // Unnamed bit-fields alone and next to floating-point members, in structs and unions, and in members and bases.
    void every_unnamed();
    // Structs and unions of one integer that differ from plain data in one way each: the access of a field or of an unnamed
    // bit-field before or after it, one special member, or another constructor.
    void every_almost_plain();
    // A nullptr_t next to an integer or a double: the class that some compilers then send to memory.
    void every_null();
    // Unions of a long double and something else, inside unions of one more long double, two doubles or two integers.
    void every_long_double();
    // Three, five, six and seven bytes, alone and behind an integer of 8.
    void every_odd_size();
    // alignas(16) to alignas(64) on classes of one integer, one double, or enough of them to fill it, and on their bases.
    // alignas(16) on an empty class that is a base or a [[no_unique_address]] member of two integers of 8 bytes.
    void every_aligned();
    // [[clang::trivial_abi]] on classes that write, delete or leave out each of copy, move and destructor, also where a
    // member keeps Clang from applying it, and classes that hold these.
    void every_trivial_abi();
    // Classes without data that are larger than one byte: arrays of an empty class, and empty classes with an alignas.
    void every_empty();
    // Every class with up to two bases from a short list, virtual or not, every diamond made of the simplest
    // of those, and every special member over a virtual base.
    void every_small_hierarchy();
    // Every struct and union of up to three bit-fields and other fields from a short list, and what they do in a base.
    void every_small_bitfield();
    // Every pair of fields from a short list under packed and #pragma pack, and every one of them above a base; bit-fields wider
    // than their type, and field initializers, above which a class is plain data only for some compilers.
    void every_small_packing();
    // Fields and bases, packed or not, that cannot be where they should: an empty class there would meet another of its type.
    void every_moved_part();
    // Every order of up to four fields of which some are empty and [[no_unique_address]]; shorter ones with a base, too.
    void every_small_overlap();
    // [[no_unique_address]] on every kind of type, most of them no classes: alone, between others, twice, beside empty classes and
    // bases, and in unions; classes below those and with a field of them, which show whether the tail padding is free. With `few`
    // only what a call can take apart: alone, twice and after another field.
    void every_overlapping_type(bool few);
    // Every pair of bases of which the first may end and the second may start with something empty.
    void every_pair_of_empties();
    // Every base from a short list with every way to have a field of its type, at the start and further in,
    // and every short row of fields that have the types of each other and of a base.
    void every_base_in_field();
    // Every class with up to two bases from a short list and __declspec(empty_bases), and what it does as a base.
    void every_declared_empty_base();
    // Microsoft: empty bases that would start where the class ends, with the same empty class elsewhere in it or not.
    void every_empty_base_at_end();
    // Microsoft: bases with bit-fields and empty classes below a class with empty [[msvc::no_unique_address]] fields.
    void every_overlap_above_a_base();
    // Microsoft: every list of up to two bases from a short list, virtual or not, below every short list of fields with empty
    // [[msvc::no_unique_address]] ones, of a new class or of one in the bases.
    void every_overlap_above_two_bases();
    // Every way from a short list to have a field of a type that is in a virtual base, too.
    void every_virtual_base_in_field();
    // Every field from a short list with an alignas, after an empty [[no_unique_address]] one and before others.
    void every_aligned_field_after_empty();
    // An alignas(128) or alignas(256) on a class, an empty class or a field, and a class that holds it.
    void every_large_alignment();
    // Arrays without a size and of size 0, of every kind of element, in unions with and without other fields and at the end of
    // structs, under #pragma pack and alignas, and classes that hold those.
    void every_empty_array();
    // Such classes with a copy, a move or a destructor of their own, or a deleted copy, so that mostly their address is passed. One
    // is made like the std::string of libc++.
    void every_own_empty_array();
    // Virtual tables: the order of overloads, results that have to be converted on the way back, through one or more bases,
    // and functions that are pure, deleted or that nobody wrote.
    void every_small_table();
    // The same order where something that is no function has the name first (Record::earlier_names): each kind, before one or
    // two names and overloads, in a class, in one below and in both. The first letter of a name says what the kind is, see emit.cpp.
    void every_earlier_name();
    // The operator== that a virtual defaulted <=> brings, among other functions, below a base and beside a virtual destructor.
    void every_implicit_equality();
    // The same order where a template of a conversion to a type that does not depend on it stands first.
    void every_early_conversion();
    // A virtual function with `__restrict` behind it, overridden by one without, and the other way round; and overrides that differ in
    // noexcept, in const on a parameter or in the result.
    void every_restricted_override();
    void every_unaligned_override(); // Microsoft's
    // Type info: what tells classes apart is how they inherit. Every class over up to two bases that share one, with every
    // kind of inheritance; and random families where bases are private, repeated and virtual more often than elsewhere.
    void every_small_inheritance();
    void random_families(unsigned count);
    // Microsoft: small families in which most classes have constructors and virtual bases and override what is in them.
    void random_vtordisps(unsigned count);
    // Microsoft since 19.51: an empty base that moved inside its class by a byte, alone and with bases of its own, with that
    // class as a base at another offset, virtual, twice and two levels up; and functions whose results are converted to it.
    void every_moved_base();
    // #pragma vtordisp with each value: over virtual bases with and without functions, and on top of a class that has another value.
    void every_vtordisp_pragma();
    void every_vtordisp(); // and the thunks to functions in another virtual base, for Microsoft's ABI
    // Fields of _Atomic(T), which only Clang has. For calls without #pragma pack, and without classes in them: Clang 20 says that a class
    // with such a field can be copied, and then does not compile the copy.
    void every_atomic(bool for_calls);
    void every_unaligned_field(); // __unaligned on a field, for Microsoft's ABI: it changes nothing
    void every_vector(); // with an alignment of its own, for Microsoft's ABI
    void random_records(unsigned count, const Features& features);

    const std::vector<const linkrule::Enum*>& enums() const { return enums_; }
    const std::vector<const linkrule::Record*>& records() const { return records_; }
    // Whether a random_...() made it: one that only the seed's count adds. See Program::of_seed.
    bool of_seed(const linkrule::Record& r) const { return seeds_.count(&r) != 0; }
    // Tells the program what is missing there: what the library declines, the traits of a class or, after every_small_table(), its
    // tables, once for all parts; and what it called invalid. All of them are meant to be valid, so one of the two is wrong.
    void tell(const Request& request, Program& program) const;
    // Classes that are not C++ if the library is right. The compiler has to refuse each of them.
    const std::vector<const linkrule::Record*>& forbidden() const { return forbidden_; }
    // Classes that the library has to answer, or to decline. Declining is otherwise only noticed by how much it is.
    const std::vector<std::pair<const linkrule::Record*, bool>>& expected() const { return expected_; }

private:
    linkrule::Record* start(linkrule::Tag tag);
    linkrule::Field& add_field(linkrule::Record& r, linkrule::QualType type);
    linkrule::Field& add_bits(linkrule::Record& r, linkrule::QualType type, unsigned width, bool named = true);
    bool finish(linkrule::Record* r); // keeps the class if C++ allows it
    // A struct with these bases and fields and nothing else, finished.
    linkrule::Record* make_record(const std::vector<const linkrule::Record*>& bases, const std::vector<linkrule::QualType>& fields = {}, bool is_virtual = false);
    void finish(linkrule::Record* r, bool answered); // the same for a class of expected()
    void forbid(const linkrule::Record& r);
    bool leave_out(const std::string& why); // a class that only some compilers take; counted like one that is declined. False
    bool decline(const linkrule::Error& error);
    std::vector<linkrule::Record*> every_other_ctor(linkrule::Tag tag);
    void every_row_of_empties(const linkrule::Record* empty, const linkrule::Record* above, const linkrule::Record* holder);
    linkrule::QualType random_type(unsigned depth);
    bool may_be_unsized(linkrule::QualType element) const;
    void random_record(const Features& features);
    linkrule::Function* add_virtual(linkrule::Record& r, unsigned name, unsigned quals = 0); // on `this`
    linkrule::Function* add_converting(linkrule::Record& r, const linkrule::Record* result);
    void override_rest(linkrule::Record& r, const linkrule::Record& from);
    std::vector<const linkrule::Record*> results_for(const linkrule::Record& r);

    linkrule::Context& context_;
    const linkrule::Abi& abi_;
    Random random_;
    bool with_tables_ = false; // from every_small_table() on: only classes whose virtual tables the library knows
    std::vector<linkrule::QualType> scalars_;
    std::vector<linkrule::QualType> integers_; // what a bit-field can be declared with
    std::vector<const linkrule::Enum*> enums_;
    std::vector<const linkrule::Record*> records_;
    std::vector<const linkrule::Record*> results_; // each can be returned where the first one was
    unsigned names_ = 0;
    bool random_now_ = false;                  // in a random_...()
    std::set<const linkrule::Record*> seeds_;  // see of_seed()
    std::map<std::string, unsigned> declined_[2]; // how many for which reason; those of the seed apart
    std::vector<const linkrule::Record*> forbidden_;
    std::vector<std::pair<const linkrule::Record*, bool>> expected_;
    std::string wrong_;
};

// What the checks of symbols make their declarations with.
class Declarations {
protected:
    linkrule::Context c_;
    std::string world_; // declared before everything else in the program

    // How the functions start whose code initializes the variables of a file, for Program::other_symbols.
    static std::vector<std::string> itanium_initializers() {
        return {"_GLOBAL__", "__GLOBAL__", "__cxx_global_", "___cxx_global_", "_Z41__static_init"};
    }

    const linkrule::Type* scalar(linkrule::TypeKind k) { return c_.scalar(k); }
    static const char* keyword(linkrule::Tag tag);
    static linkrule::TemplateArg type_arg(linkrule::QualType t);
    // Also written to the program, empty, so that it can be named.
    const linkrule::Scope* add_scope(const linkrule::Scope* parent, const std::string& name, bool is_inline = false,
                                     const std::string& tag = "");
    linkrule::Record* new_record(const linkrule::Scope* scope, linkrule::Tag tag, const std::string& name,
                                 const std::vector<std::string>& tags);
    linkrule::Function* new_function(const linkrule::Scope* scope, linkrule::FunctionKind kind, const std::string& name,
                                     const linkrule::FunctionType& type);
    linkrule::Variable* new_variable(const linkrule::Scope* scope, const std::string& name, linkrule::QualType type);
    linkrule::FunctionType signature(const std::vector<linkrule::QualType>& params = {}, linkrule::QualType result = linkrule::QualType()); // or void
    // The scope of what is declared in a function.
    const linkrule::Scope* inside(const linkrule::Function& f);
};

} // namespace verify
