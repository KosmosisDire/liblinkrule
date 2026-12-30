#include "overriders.hpp"

namespace linkrule {

size_t Subobjects::add(const Record& r, bool is_virtual, size_t in, size_t position) {
    const size_t node = nodes.size();
    nodes.push_back(Node{&r, std::vector<size_t>(), is_virtual, in, position});
    if (is_virtual) virtuals[&r] = node;
    for (size_t i = 0; i < r.bases.size(); ++i) {
        const Base& b = r.bases[i];
        const bool known = b.is_virtual && virtuals.count(b.record);
        const size_t child = known ? virtuals[b.record] : add(*b.record, b.is_virtual, node, i);
        nodes[node].bases.push_back(child);
    }
    return node;
}

std::map<const Record*, unsigned> Subobjects::copies() const {
    std::map<const Record*, unsigned> times;
    for (const Node& n : nodes) ++times[n.record];
    return times;
}

bool Subobjects::contains(size_t outer, size_t inner) const {
    for (size_t b : nodes[outer].bases)
        if (b == inner || contains(b, inner)) return true;
    return false;
}

bool Subobjects::contains_class(size_t outer, size_t inner) const {
    for (size_t n = 0; n < nodes.size(); ++n)
        if (nodes[n].record == nodes[inner].record && contains(outer, n)) return true;
    return false;
}

bool Subobjects::overrides(size_t node, const Function& f) const {
    for (size_t b : nodes[node].bases) {
        for (const Function* m : nodes[b].record->methods)
            if (m->is_virtual && same_function(*m, f)) return true;
        if (overrides(b, f)) return true;
    }
    return false;
}

std::vector<Overrider> final_overriders(const Subobjects& all, size_t node, const Function& f, bool compare_classes) {
    std::vector<Overrider> overriders(1, Overrider{node, &f}), last;
    for (size_t t = 0; t < all.nodes.size(); ++t)
        for (const Function* m : all.nodes[t].record->methods)
            if (t != node && same_function(*m, f) && all.contains(t, node)) overriders.push_back(Overrider{t, m});
    for (const Overrider& o : overriders) {
        bool overridden = false;
        for (const Overrider& other : overriders)
            overridden |= compare_classes ? all.contains_class(other.node, o.node) : all.contains(other.node, o.node);
        if (overridden) continue;
        if (!compare_classes || last.empty() || last[0].function != o.function) last.push_back(o);
    }
    return last;
}

void find_overridden(const Record& r, const Function& f, std::vector<std::pair<const Record*, const Function*>>& out) {
    for (const Base& b : r.bases) {
        bool found = false;
        for (const Function* m : b.record->methods)
            if (m->is_virtual && same_function(*m, f)) {
                out.push_back(std::make_pair(b.record, m));
                found = true;
            }
        if (!found) find_overridden(*b.record, f, out);
    }
}

void find_origins(const Record& r, const Function& f, std::set<const Record*>& out) {
    std::vector<std::pair<const Record*, const Function*>> overridden;
    find_overridden(r, f, overridden);
    if (overridden.empty()) out.insert(&r);
    for (const auto& o : overridden) find_origins(*o.first, *o.second, out);
}

} // namespace linkrule
