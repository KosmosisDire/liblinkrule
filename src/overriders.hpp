// Internal: the base subobjects of a class, and which function overrides which in them. For everything that asks what a call
// of a virtual function reaches: whether a class is abstract, what is in its virtual tables, where Microsoft puts a vtordisp.
#pragma once
#include <map>
#include <set>
#include <vector>

#include "records.hpp"

namespace linkrule {

// The base subobjects of a class: a virtual base appears once, any other base once per path. A node comes after the one that
// it was first found in; the class itself is node 0.
struct Subobjects {
    struct Node {
        const Record* record;
        std::vector<size_t> bases; // one per Record::bases
        bool is_virtual;
        size_t in;    // of a base that is not virtual: the node around it
        size_t index; // and which of its bases it is
    };
    std::vector<Node> nodes;
    std::map<const Record*, size_t> virtuals;

    explicit Subobjects(const Record& r) { add(r, false, 0, 0); }

    std::map<const Record*, unsigned> copies() const;      // how often each class is there, itself included
    bool contains(size_t outer, size_t inner) const;       // not itself
    bool contains_class(size_t outer, size_t inner) const; // the same, with any copy of the class of `inner`
    bool overrides(size_t node, const Function& f) const;  // whether a base inside `node` has this virtual function, too

private:
    size_t add(const Record& r, bool is_virtual, size_t in, size_t index);
};

struct Overrider {
    size_t node;
    const Function* function;
};
// [class.virtual]: the last classes to override this function of the class at `node`, no destructor. C++ wants exactly one.
// MSVC compares classes instead of subobjects: with two copies of a class, what overrides one overrides the other.
std::vector<Overrider> final_overriders(const Subobjects& all, size_t node, const Function& f, bool compare_classes);

// The virtual functions of the nearest bases that a function of `r` overrides, with their classes.
void find_overridden(const Record& r, const Function& f, std::vector<std::pair<const Record*, const Function*>>& out);
// The classes that first declared what a function of `r` overrides; `r` itself if it overrides nothing.
void find_origins(const Record& r, const Function& f, std::set<const Record*>& out);

} // namespace linkrule
