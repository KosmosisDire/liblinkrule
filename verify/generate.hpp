// Makes classes to test with: every small one, and random larger ones. Shared by every check that needs classes.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "linkrule/abi.hpp"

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

// Which parts of the language the generated classes use.
struct Features {
    bool specials = true; // constructors, assignments and destructors, written, defaulted or deleted
    bool access = true;   // private and protected fields
};

// Classes in an order in which each only uses earlier ones, with names that are unique in one Generator.
class Generator {
public:
    Generator(linkrule::Context& context, const linkrule::Abi& abi, uint64_t seed);

    // Every struct and union of up to three fields taken from a short list of types that differ in size and alignment.
    void every_small_record();
    // Every state of one special member and of each pair of them, and what each does to a class that contains it.
    void every_special_member();
    void random_records(unsigned count, const Features& features);

    const std::vector<const linkrule::Enum*>& enums() const { return enums_; }
    const std::vector<const linkrule::Record*>& records() const { return records_; }
    // The scalar types that this compiler accepts as fields.
    const std::vector<linkrule::QualType>& scalars() const { return scalars_; }

private:
    linkrule::Record* start(linkrule::Tag tag);
    void add_field(linkrule::Record& r, linkrule::QualType type);
    bool finish(linkrule::Record* r); // keeps the class if C++ allows it
    linkrule::QualType random_type(unsigned depth);
    void random_record(const Features& features);

    linkrule::Context& context_;
    const linkrule::Abi& abi_;
    Random random_;
    std::vector<linkrule::QualType> scalars_;
    std::vector<const linkrule::Enum*> enums_;
    std::vector<const linkrule::Record*> records_;
    unsigned names_ = 0;
};

// What the checks of symbols make their declarations with.
class Declarations {
protected:
    linkrule::Context c_;
    std::string world_; // declared before everything else in the program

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
    // The scope of what is declared in a function.
    const linkrule::Scope* inside(const linkrule::Function& f);
};

} // namespace verify
