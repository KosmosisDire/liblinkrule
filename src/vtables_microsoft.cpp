// Virtual tables as Microsoft's compiler makes them. There is no specification: every rule here is observed behaviour, checked
// by verify/vtables.cpp. Clang's reimplementation (VTableBuilder.cpp) describes most of the same rules.
#include <algorithm>

#include "vtables.hpp"

namespace linkrule {

namespace {

const int64_t kVbTableEntry = 4;

// A class whose functions or bases have the table of a pointer in `node`, on the way there from the class itself.
struct Pointer {
    size_t node = 0; // the class that brings the pointer
    std::vector<const Record*> path; // in the name of the table
    const Record* next = nullptr; // what is put at the end of the path if another table has the same
    const Record* owner = nullptr; // the class that last extended the table: it shares the pointer
};

class Classes {
public:
    Classes(TableContext& context, const Record& r) : c_(context), all_(context, r, 0, r) {}

    const PlacedSubobjects& all() const { return all_; }
    const Record& record(size_t node) const { return all_.record(node); }
    int64_t offset(size_t node) const { return all_.offsets[node]; }

    // The tables of functions or, with `virtual_bases`, of virtual bases.
    std::vector<Pointer> pointers(bool virtual_bases) { return pointers(0, virtual_bases); }

private:
    TableContext& c_;
    const PlacedSubobjects all_;

    static bool meet(const std::set<const Record*>& a, const std::set<const Record*>& b) {
        for (const Record* r : a)
            if (b.count(r)) return true;
        return false;
    }
    // The virtual bases on the way to a node, all of them above `from`.
    std::set<const Record*> virtuals_between(size_t from, size_t to) const {
        std::set<const Record*> out;
        for (size_t n = to; n != from && n; n = all_.nodes[n].in)
            if (all_.nodes[n].is_virtual) out.insert(&record(n));
        return out;
    }

    std::vector<Pointer> pointers(size_t node, bool virtual_bases) {
        std::vector<Pointer> found;
        const size_t shared = virtual_bases ? shared_vbptr(c_, all_, node) : primary_of(c_, all_, node);
        const ClassLayout& layout = c_.layout(record(node));
        if (!shared && (virtual_bases ? layout.vbptr_offset : layout.vptr_offset) >= 0) {
            Pointer own;
            own.node = node;
            own.next = own.owner = &record(node);
            found.push_back(own);
        }
        std::set<const Record*> seen;
        for (size_t b : all_.nodes[node].bases) {
            const Record* base = &record(b);
            if (all_.nodes[b].is_virtual && seen.count(base)) continue;
            for (Pointer& p : pointers(b, virtual_bases)) {
                if (meet(seen, virtuals_between(b, p.node))) continue;
                if (p.path.empty() || p.path.back() != base) p.next = base;
                if (b == shared && p.owner == base) p.owner = &record(node);
                found.push_back(p);
            }
            if (all_.nodes[b].is_virtual) seen.insert(base);
            std::vector<const Record*> inherited;
            collect_virtual_bases(*base, inherited);
            seen.insert(inherited.begin(), inherited.end());
        }
        tell_apart(found);
        return found;
    }

    static void tell_apart(std::vector<Pointer>& pointers) {
        for (bool changed = true; changed;) {
            changed = false;
            std::vector<bool> twice;
            for (const Pointer& p : pointers)
                twice.push_back(std::count_if(pointers.begin(), pointers.end(), [&p](const Pointer& q) { return q.path == p.path; }) > 1);
            for (size_t i = 0; i < pointers.size(); ++i) {
                if (!twice[i] || !pointers[i].next) continue;
                pointers[i].path.push_back(pointers[i].next);
                pointers[i].next = nullptr;
                changed = true;
            }
        }
    }

public:
    // The base that a class shares its vtable pointer or vbtable pointer with; 0 for none.
    static size_t primary_of(TableContext& context, const PlacedSubobjects& all, size_t node) {
        const Record* primary = context.layout(all.record(node)).primary_base;
        for (size_t b : all.nodes[node].bases)
            if (primary && !all.nodes[b].is_virtual && all.nodes[b].record == primary) return b;
        return 0;
    }
    static size_t shared_vbptr(TableContext& context, const PlacedSubobjects& all, size_t node) {
        for (size_t b : all.nodes[node].bases)
            if (!all.nodes[b].is_virtual && context.layout(all.record(b)).vbptr_offset >= 0) return b;
        return 0;
    }
};

// The virtual bases in the order of the vbtable, whose first entry leads back to the class.
std::vector<const Record*> vbtable_order(TableContext& context, const Record& r) {
    std::vector<const Record*> order, all;
    for (const Base& b : r.bases)
        if (!b.is_virtual && context.layout(*b.record).vbptr_offset >= 0) {
            order = vbtable_order(context, *b.record);
            break;
        }
    collect_virtual_bases(r, all);
    for (const Record* v : all)
        if (std::find(order.begin(), order.end(), v) == order.end()) order.push_back(v);
    return order;
}
} // namespace

int64_t vbtable_offset(TableContext& context, const Record& r, const Record* base) {
    const std::vector<const Record*> order = vbtable_order(context, r);
    return kVbTableEntry * (1 + (std::find(order.begin(), order.end(), base) - order.begin()));
}

int64_t vbtable_start(TableContext& context, const Record& r) {
    const PlacedSubobjects all(context, r, 0, r);
    size_t node = 0;
    while (const size_t shared = Classes::shared_vbptr(context, all, node)) node = shared;
    return all.offsets[node];
}

namespace {

// From the class to a virtual base of it.
void append_virtual_base(TableContext& context, const Record& r, const Record* base, PointerWay& way) {
    append(way, context.layout(r).vbptr_offset);
    way.push_back(add_loaded(vbtable_offset(context, r, base), static_cast<unsigned>(kVbTableEntry)));
}

// Overloads stand together where the first function of that name is, the last declared one first.
std::vector<const Function*> table_order(TableContext& context, const Record& r) {
    std::vector<std::vector<const Function*>> groups;
    std::vector<const Function*> names, all = r.methods;
    for (const Function* f : context.functions(r))
        if (std::find(all.begin(), all.end(), f) == all.end()) all.push_back(f);
    const auto same_name = [](const Function& a, const Function& b) {
        if (a.kind == FunctionKind::Conversion || b.kind == FunctionKind::Conversion)
            return a.kind == b.kind && same_type(a.type->result, b.type->result);
        const bool destructor = a.kind == FunctionKind::Destructor;
        return destructor == (b.kind == FunctionKind::Destructor) && (destructor || (a.op == b.op && a.name == b.name));
    };
    for (const Function* f : all) {
        size_t i = 0;
        while (i < names.size() && !same_name(*names[i], *f)) ++i;
        if (i == names.size()) {
            names.push_back(f);
            groups.push_back(std::vector<const Function*>());
        }
        if (f->is_virtual) groups[i].push_back(f);
    }
    std::vector<const Function*> order;
    for (const std::vector<const Function*>& g : groups) order.insert(order.end(), g.rbegin(), g.rend());
    return order;
}

// Where the `this` that a function wants is in the object: at the first of the classes that declared what it overrides.
int64_t wanted_this(TableContext& context, const Record& r, int64_t offset, const Function& f) {
    std::set<const Record*> origins;
    find_origins(r, f, origins);
    if (origins.count(&r)) return offset;
    const PlacedSubobjects own(context, r, offset, r);
    int64_t best = 0;
    bool first = true;
    for (size_t n = 1; n < own.nodes.size(); ++n) {
        if (!origins.count(&own.record(n))) continue;
        // `own` counts from the start of the class, and has its virtual bases where they are without anything derived from it.
        const size_t around = own.virtual_around(n);
        int64_t at = around ? offset + own.offsets[n] : own.offsets[n];
        // A destructor gets its class, or the virtual base.
        if (f.kind == FunctionKind::Destructor) at = around && own.offsets[around] ? offset + own.offsets[around] : offset;
        if (first || at < best) best = at;
        first = false;
    }
    return best;
}

// The class that cl takes for the one that first declared a function, when it asks whether that is a virtual base. It goes there one
// override at a time: of the functions in the bases of a class that no other one there overrides, on to the one with the lowest `this`,
// the first of several. That is the place of the first class of all that declared what it overrides, whichever the next steps lead to.
const Record* origin_by_steps(TableContext& context, const Record& r, const Function& f) {
    const PlacedSubobjects own(context, r, 0, r);
    std::vector<size_t> overridden;
    for (size_t n = 1; n < own.nodes.size(); ++n)
        if (context.same_in(own.record(n), f)) overridden.push_back(n);
    size_t next = 0;
    int64_t lowest = 0;
    for (size_t o : overridden) {
        if (std::any_of(overridden.begin(), overridden.end(), [&](size_t other) { return own.contains(other, o); })) continue;
        std::set<const Record*> origins;
        find_origins(own.record(o), *context.same_in(own.record(o), f), origins);
        for (size_t n = 1; n < own.nodes.size(); ++n) {
            if (!origins.count(&own.record(n)) || (n != o && !own.contains(o, n)) || (next && own.offsets[n] >= lowest)) continue;
            next = o;
            lowest = own.offsets[n];
        }
    }
    return next ? origin_by_steps(context, own.record(next), f) : &r;
}

class Table {
public:
    struct Slot {
        size_t index;
        bool shadowed; // another slot has the same function with the class's own result
    };

    Table(TableContext& context, const Classes& classes, const Pointer& pointer)
        : c_(context), all_(classes.all()), at_(classes.offset(pointer.node)) {
        around_ = all_.virtual_around(pointer.node);
        way_.push_back(pointer.node);
        find_way(pointer.node);
        std::vector<const Record*> visited;
        add_functions(0, way_.size() - 1, visited);
    }

    std::vector<VtableEntry> entries;
    std::map<const Function*, Slot> slots;

private:
    TableContext& c_;
    const PlacedSubobjects& all_;
    const int64_t at_; // of the pointer in the object
    size_t around_;    // the virtual base it is in
    std::vector<size_t> way_; // from the pointer's class out to the class itself

    // From the class down in the order of its bases; each way is written from the pointer's class out.
    void ways_to(size_t target, size_t node, std::vector<size_t>& way, std::vector<std::vector<size_t>>& out) const {
        way.push_back(node);
        if (node == target) out.emplace_back(way.rbegin(), way.rend());
        else
            for (size_t b : all_.nodes[node].bases) ways_to(target, b, way, out);
        way.pop_back();
    }
    // The first way that no other one goes along with a detour.
    void find_way(size_t node) {
        std::vector<std::vector<size_t>> ways, kept;
        std::vector<size_t> way;
        ways_to(node, 0, way, ways);
        const auto is_on = [](size_t n, const std::vector<size_t>& w) { return std::find(w.begin(), w.end(), n) != w.end(); };
        for (const std::vector<size_t>& w : ways)
            if (std::none_of(ways.begin(), ways.end(), [&](const std::vector<size_t>& other) {
                    return other.size() > w.size() && std::all_of(w.begin(), w.end(), [&](size_t n) { return is_on(n, other); });
                }))
                kept.push_back(w);
        way_ = kept[0];
        // The way decides which results get slots of their own. A class that is on all of them has the same say on each. cl goes by
        // the first one of all, and mixes them up where a class on another one converts.
        const bool first_only = c_.facts().covariant_ways_are_mixed_up;
        const std::vector<std::vector<size_t>>& asked = first_only ? ways : kept;
        for (const std::vector<size_t>& w : asked)
            for (size_t n : w) {
                if (first_only && ways[0] == way_ && is_on(n, way_)) continue;
                if (std::all_of(asked.begin(), asked.end(), [&](const std::vector<size_t>& other) { return is_on(n, other); })) continue;
                for (size_t above : first_only ? way_ : std::vector<size_t>(1, node))
                    for (const Function* f : c_.functions(all_.record(above)))
                        if (const Function* o = all_.contains(n, above) ? c_.same_in(all_.record(n), *f) : nullptr)
                            if (!c_.result_shift(*o, *f).empty())
                                c_.fail(unsupported("a covariant function in a virtual base that is reached in several ways"));
            }
    }

    void add_functions(size_t node, size_t left, std::vector<const Record*>& visited) {
        const Record& r = all_.record(node);
        if (!c_.records.traits(r)->polymorphic) return;
        const size_t next = left ? way_[left - 1] : Classes::primary_of(c_, all_, node);
        if (next) {
            add_functions(next, left ? left - 1 : 0, visited);
            visited.push_back(&all_.record(next));
        }
        for (const Function* f : table_order(c_, r)) add_function(node, *f, visited);
    }

    // Whether the class shares the pointer, so that its new functions belong in this table.
    bool extends(size_t node) const {
        while (node != way_[0])
            if (!(node = Classes::primary_of(c_, all_, node))) return false;
        return true;
    }

    void add_function(size_t node, const Function& f, const std::vector<const Record*>& visited) {
        const Record& r = all_.record(node);
        const Overrider o = all_.overrider(c_, node, f);
        const int64_t wanted = wanted_this(c_, all_.record(o.node), all_.offsets[o.node], *o.function);
        const Function* overridden = nullptr;
        for (size_t i = visited.size(); i-- && !overridden;) overridden = c_.same_in(*visited[i], f);
        bool extra = false, converts = false;
        if (overridden) {
            const auto old = slots.find(overridden);
            if (old == slots.end()) return; // it is in the table of another pointer
            extra = !c_.result_shift(f, *overridden).empty() || (extra_.count(overridden) && (c_.facts().covariant_slots_repeat || !same_type(f.type->result, overridden->type->result)));
            if (!extra) {
                const Slot slot = old->second;
                slots.erase(old);
                slots[&f] = slot;
                if (extra_.count(overridden)) extra_.insert(&f);
                return;
            }
            old->second.shadowed = true;
            converts = &f != o.function || wanted != at_;
        } else {
            std::set<const Record*> origins;
            find_origins(r, f, origins);
            if (!extends(node) || !origins.count(&r)) return;
            // cl and Clang both look for the table where the class starts, so calling the function crashes; Clang leaves it out, too.
            if (all_.offsets[node] != at_) c_.fail(unsupported("a new function in the table of a base that an empty one has moved"));
        }
        slots[&f] = Slot{entries.size(), false};
        if (extra) extra_.insert(&f);

        VtableEntry e;
        e.offset = c_.pointer() * static_cast<int64_t>(entries.size());
        e.function = o.function;
        e.kind = o.function->is_pure                                ? VtableEntry::Pure
                 : c_.is_deleted(all_.record(o.node), *o.function) ? VtableEntry::Deleted
                                                                    : VtableEntry::Function;
        if (e.kind != VtableEntry::Function) {
            e.symbol.kind = e.kind == VtableEntry::Pure ? SpecialKind::PureVirtual : SpecialKind::DeletedVirtual;
            entries.push_back(e);
            return;
        }
        if (o.function->kind == FunctionKind::Destructor)
            e.variant = c_.facts().tables_have_scalar_destructors ? StructorVariant::Deleting : StructorVariant::VectorDeleting;
        e.symbol.kind = SpecialKind::Thunk;
        adjust_this(e, node, f, o, wanted, extra && &f == o.function);
        const Shift result = c_.result_shift(*o.function, f);
        if (!result.empty()) {
            if (result.virtual_base) {
                append_virtual_base(c_, *covariant_class(o.function->type->result), result.virtual_base, e.result_way);
                e.symbol.result_vbase_offset = e.result_way.back().offset;
            }
            e.symbol.result_offset = result.offset;
            append(e.result_way, result.offset);
            converts = true;
        }
        // Clang names it like that even where nothing is converted in the end.
        converts &= c_.facts().covariant_slots_repeat || !same_type(f.type->result, o.function->type->result);
        if (converts) e.symbol.adjusted_result = f.type->result;
        if (converts || !e.this_way.empty()) {
            e.symbol.function = o.function;
            if (o.function->kind == FunctionKind::Destructor) e.variant = StructorVariant::VectorDeleting;
            e.symbol.variant = e.variant;
        }
        entries.push_back(e);
    }

    // cl fills the table from the first base that has it. An entry that is still the virtual base's own function there, and that
    // another base overrides, comes from that one. If that one has no vtordisp, the thunk does without it as well, although the class
    // has one now: `this` moves as if there were none.
    bool forgets_vtordisp(size_t node, const Function& f, const Overrider& o) const {
        const Record* const in = &all_.record(around_);
        bool first = true;
        for (const Base& b : all_.record(0).bases) {
            const PlacedSubobjects inside(c_, *b.record, 0, *b.record);
            const auto virtual_base = inside.virtuals.find(in);
            if (virtual_base == inside.virtuals.end() && !(b.is_virtual && b.record == in)) continue;
            const size_t around = virtual_base == inside.virtuals.end() ? 0 : virtual_base->second;
            size_t n = around;
            while (n < inside.nodes.size() && (&inside.record(n) != &all_.record(node) || inside.virtual_around(n) != around)) ++n;
            if (n == inside.nodes.size()) continue; // the function is new in a class on the way
            const Overrider there = inside.overrider(c_, n, f);
            if (there.function == o.function) return !first && !c_.layout(*b.record).vtordisps.count(in);
            if (first && inside.virtual_around(there.node) != around) return false;
            first = false;
        }
        return false;
    }

    void adjust_this(VtableEntry& e, size_t node, const Function& f, const Overrider& o, int64_t wanted, bool extra) {
        const ClassLayout& layout = c_.layout(all_.record(0));
        int64_t offset = wanted - at_;
        const size_t base = all_.virtual_around(o.node);
        // Within one virtual base nothing moves.
        const bool careful = !c_.facts().vtordisp_thunks_are_partial;
        if (around_ && base != around_ && (careful || !(extra || forgets_vtordisp(node, f, o))) && layout.vtordisps.count(&all_.record(around_))) {
            const int64_t vtordisp = all_.offsets[around_] - at_ - 4;
            e.symbol.vtordisp_offset = vtordisp;
            e.this_way.push_back(PointerStep{PointerStep::SubStored, vtordisp, 4, -1});
            // The function may be in another virtual base, whose place only the object knows. cl looks for its class among them by
            // name, so with several copies of that class it finds the virtual one.
            const Record* through = base ? &all_.record(base) : nullptr;
            if (!careful) {
                const Record& r = all_.record(o.node);
                through = all_.virtuals.count(&r) && all_.virtuals.count(origin_by_steps(c_, r, *o.function)) ? &r : nullptr;
            }
            if (through) {
                // Clang goes on as if the function's class were the virtual base, and so passes a wrong `this`.
                if (careful && all_.offsets[base] != all_.offsets[o.node])
                    c_.fail(unsupported("a thunk to a function in a base of a virtual base, which Clang gets wrong"));
                e.symbol.vbptr_offset = at_ - layout.vbptr_offset;
                e.symbol.vbtable_offset = vbtable_offset(c_, all_.record(0), through);
                append(e.this_way, -e.symbol.vbptr_offset);
                e.this_way.push_back(add_loaded(e.symbol.vbtable_offset, static_cast<unsigned>(kVbTableEntry)));
                offset = wanted - all_.offsets[o.node];
            }
        }
        append(e.this_way, offset);
        e.symbol.offset = offset;
    }

    std::set<const Function*> extra_; // whose slots exist because of a result, or whose slots those were
};
} // namespace

VirtualTables microsoft_tables(TableContext& context, const Record& record) {
    VirtualTables out;
    Classes classes(context, record);
    const ClassLayout& layout = context.layout(record);
    for (const Pointer& p : classes.pointers(false)) {
        Vtable t;
        t.vptr_offset = static_cast<uint64_t>(classes.offset(p.node));
        t.symbol.kind = SpecialKind::Vtable;
        t.symbol.record = &record;
        t.symbol.path = p.path;
        VtableEntry locator;
        locator.kind = VtableEntry::TypeInfo;
        locator.offset = -context.pointer();
        locator.symbol = t.symbol;
        locator.symbol.kind = SpecialKind::ObjectLocator;
        t.entries.push_back(locator);
        const Table table(context, classes, p);
        t.entries.insert(t.entries.end(), table.entries.begin(), table.entries.end());
        out.vtables.push_back(t);
    }
    for (const Pointer& p : classes.pointers(true)) {
        VbTable t;
        const int64_t in_class = context.layout(classes.record(p.node)).vbptr_offset;
        const int64_t at = classes.offset(p.node) + in_class;
        t.vbptr_offset = static_cast<uint64_t>(at);
        t.symbol.kind = SpecialKind::VirtualBaseTable;
        t.symbol.record = &record;
        t.symbol.path = p.path;
        t.bases.push_back(nullptr);
        t.entries.push_back(static_cast<int32_t>(-in_class));
        for (const Record* v : vbtable_order(context, *p.owner)) {
            t.bases.push_back(v);
            t.entries.push_back(static_cast<int32_t>(static_cast<int64_t>(layout.virtual_offset(*v)) - at));
        }
        out.vbtables.push_back(t);
    }
    for (const RecordLayout::VirtualBase& v : layout.virtual_bases)
        if (layout.vtordisps.count(v.record)) out.vtordisps.push_back(VtorDisp{v.record, v.offset - 4});
    return out;
}

namespace {
// A table that has a function, for a call of it.
struct Place {
    size_t node; // that brought the table
    int64_t slot;
    bool in_virtual_base;
};

// The one cl takes for the class at `node`: the lowest in the object of those that need no virtual base of that class, else what it
// takes for the first of its bases that has any.
const Place* place_in(const PlacedSubobjects& all, const std::vector<Place>& places, size_t node) {
    const Place* best = nullptr;
    std::vector<size_t> inside(1, node);
    for (size_t i = 0; i < inside.size(); ++i) {
        for (const Place& p : places)
            if (p.node == inside[i] && (!best || all.offsets[p.node] < all.offsets[best->node])) best = &p;
        for (size_t b : all.nodes[inside[i]].bases)
            if (!all.nodes[b].is_virtual) inside.push_back(b);
    }
    for (size_t b : all.nodes[node].bases)
        if (!best) best = place_in(all, places, b);
    return best;
}

// Whether that is all there is to it, for the `best` of the whole class. cl has more rules, which nobody found out, if the class that
// brings that table is also in a virtual base; and if every table is in one: for a class that brings two of them, for one that has
// several and does not override the function, and for a base that is also a base of the one next to it.
bool is_place_certain(const PlacedSubobjects& all, const std::vector<Place>& places, const Place& best, const Function& function) {
    if (places.size() < 2) return true;
    std::set<const Record*> bring;
    bool twice = false, best_in_virtual_base = false;
    for (const Place& p : places) {
        twice = !bring.insert(all.nodes[p.node].record).second || twice;
        best_in_virtual_base = best_in_virtual_base || (p.in_virtual_base && all.nodes[p.node].record == all.nodes[best.node].record);
    }
    if (!best_in_virtual_base) return true;
    if (!best.in_virtual_base || twice) return false;
    for (size_t n = 0; n < all.nodes.size(); ++n) {
        const std::vector<size_t>& bases = all.nodes[n].bases;
        const std::vector<const Function*>& methods = all.nodes[n].record->methods;
        if (all.overrides(n, function) && std::none_of(methods.begin(), methods.end(), [&function](const Function* m) { return same_function(*m, function); }))
            return false;
        for (size_t a : bases)
            for (size_t b : bases)
                if (all.contains(a, b)) return false;
    }
    return true;
}
} // namespace

VirtualCall microsoft_call(TableContext& context, const PlacedSubobjects& all, size_t node, const Function& function, StructorVariant variant, bool for_pointer) {
    VirtualCall call;
    const Shift shift = all.shift(0, node);
    if (shift.virtual_base) append_virtual_base(context, all.record(0), shift.virtual_base, call.to_vptr);
    const Record& r = all.record(node);
    Classes classes(context, r);
    // Any of the tables that have the function with its own result would do for a call, but a pointer to the function names one,
    // and only then equals C++'s. Clang takes the one that needs no virtual base, then the first in the object.
    std::vector<Place> places;
    for (const Pointer& p : classes.pointers(false)) {
        const Table table(context, classes, p);
        const auto slot = table.slots.find(&function);
        if (slot == table.slots.end() || slot->second.shadowed) continue;
        places.push_back(Place{p.node, table.entries[slot->second.index].offset, classes.all().shift(0, p.node).virtual_base != nullptr});
    }
    if (places.empty()) {
        context.fail(unsupported("a function without a place in its class's virtual tables"));
        return call;
    }
    const std::vector<int64_t>& offsets = classes.all().offsets;
    Place best = *std::min_element(places.begin(), places.end(), [&offsets](const Place& a, const Place& b) {
        return a.in_virtual_base != b.in_virtual_base ? b.in_virtual_base : offsets[a.node] < offsets[b.node];
    });
    if (for_pointer && context.facts().overriders_compare_classes) {
        best = *place_in(classes.all(), places, 0);
        if (!is_place_certain(classes.all(), places, best, function))
            context.fail(unsupported("a pointer to a virtual function that is in several tables, of which cl's choice is not known"));
    }
    call.slot = best.slot;
    const Shift to = classes.all().shift(0, best.node);
    const Record* const best_base = to.virtual_base;
    const int64_t best_offset = to.offset;
    int64_t offset = shift.offset;
    if (best_base) {
        append(call.to_vptr, offset);
        append_virtual_base(context, r, best_base, call.to_vptr);
        offset = 0;
    }
    append(call.to_vptr, offset + best_offset);
    call.to_this = call.to_vptr;
    call.this_in_class = wanted_this(context, r, 0, function);
    if (function.kind == FunctionKind::Destructor)
        call.flags = variant == StructorVariant::Complete ? 0 : variant == StructorVariant::Deleting ? 1 : 3;
    return call;
}

} // namespace linkrule
