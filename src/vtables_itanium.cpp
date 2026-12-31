// Virtual tables by the Itanium C++ ABI: 2.5 (tables), 2.6.2 (VTT and construction vtables), 3.2.3 (thunks).
#include "vtables.hpp"

namespace linkrule {

namespace {

// What stands in front of the offset to top of a table, nearest first.
struct Front {
    explicit Front(bool splits) : restrict_splits(splits) {}
    bool restrict_splits; // AbiFacts::restrict_splits_vcall_offsets
    std::vector<VtableEntry> entries;
    std::map<const Record*, int64_t> virtual_bases;                 // where the offset of each is, from the address point
    std::vector<std::pair<const Function*, int64_t>> vcall_offsets; // the same for the functions of virtual bases

    int64_t of(const Function& f) const {
        for (const auto& v : vcall_offsets)
            if (same_function(*v.first, f) && !(restrict_splits && (v.first->type->this_quals ^ f.type->this_quals) & QualRestrict)) return v.second;
        return 0;
    }
};

class FrontBuilder {
public:
    // `node` is the class that the table is for, as a virtual base or not.
    FrontBuilder(TableContext& context, const PlacedSubobjects& all, size_t node, bool is_virtual)
        : front(context.facts().restrict_splits_vcall_offsets), c_(context), all_(all), top_(node) {
        add_all(node, is_virtual);
    }
    Front front;

private:
    int64_t next() const { return -c_.pointer() * static_cast<int64_t>(3 + front.entries.size()); }
    void add_entry(VtableEntry::Kind kind, int64_t value, const Record* base, const Function* function) {
        VtableEntry e;
        e.kind = kind;
        e.offset = next();
        e.value = value;
        e.base = base;
        e.function = function;
        front.entries.push_back(e);
    }

    void add_all(size_t node, bool is_virtual) {
        const ClassLayout& layout = c_.layout(all_.record(node));
        const size_t primary = primary_of(c_, all_, node);
        if (primary) add_all(primary, layout.primary_base_is_virtual);
        add_virtual_bases(node);
        if (is_virtual) add_vcall_offsets(node, primary && !layout.primary_base_is_virtual ? primary : 0);
    }
    void add_virtual_bases(size_t node) {
        for (size_t b : all_.nodes[node].bases) {
            const Record* base = &all_.record(b);
            if (all_.nodes[b].is_virtual && !front.virtual_bases.count(base)) {
                front.virtual_bases[base] = next();
                add_entry(VtableEntry::VbaseOffset, all_.offsets[b] - all_.offsets[top_], base, nullptr);
            }
            add_virtual_bases(b);
        }
    }
    void add_vcall_offsets(size_t node, size_t primary) {
        if (primary) add_vcall_offsets_of(primary);
        for (const Function* f : c_.functions(all_.record(node))) {
            if (front.of(*f)) continue;
            front.vcall_offsets.push_back(std::make_pair(f, next()));
            const Overrider o = all_.overrider(c_, node, *f);
            add_entry(VtableEntry::VcallOffset, all_.offsets[o.node] - all_.offsets[top_], nullptr, o.function);
        }
        for (size_t b : all_.nodes[node].bases)
            if (!all_.nodes[b].is_virtual && b != primary) add_vcall_offsets_of(b);
    }
    void add_vcall_offsets_of(size_t node) {
        const size_t primary = primary_of(c_, all_, node);
        add_vcall_offsets(node, primary && !all_.nodes[primary].is_virtual ? primary : 0);
    }

public:
    // The base whose vtable pointer the class at `node` shares, 0 for none.
    static size_t primary_of(TableContext& context, const PlacedSubobjects& all, size_t node) {
        const ClassLayout& layout = context.layout(all.record(node));
        if (!layout.primary_base) return 0;
        if (layout.primary_base_is_virtual) return all.virtuals.at(layout.primary_base);
        for (size_t b : all.nodes[node].bases)
            if (!all.nodes[b].is_virtual && all.nodes[b].record == layout.primary_base) return b;
        return 0;
    }

private:
    TableContext& c_;
    const PlacedSubobjects& all_;
    const size_t top_;
};

Front front_of(TableContext& context, const Record& r) {
    const PlacedSubobjects all(context, r, 0, r);
    return FrontBuilder(context, all, 0, false).front;
}

// The tables of one class: its own group, or as a base while it is being constructed in an object of `whole`.
class Group {
public:
    Group(TableContext& context, const Record& r, int64_t offset, const Record& whole, bool is_virtual)
        : c_(context), all_(context, r, offset, whole), construction_(&r != &whole),
          asked_(construction_ && context.facts().constructions_keep_own_slots ? PlacedSubobjects(context, r, 0, r) : all_) {
        add_with_secondaries(0, is_virtual, false);
        find_primary_virtuals(0);
        visited_.clear();
        add_virtual_bases(0);
    }

    std::vector<Vtable> tables;
    std::map<const Function*, int64_t> own_slots; // of the class itself, in its first table

    unsigned table_of(const Record& r, int64_t offset) {
        const auto found = points_.find(std::make_pair(&r, offset));
        if (found != points_.end()) return found->second;
        c_.fail(unsupported("a base without a virtual table of its own"));
        return 0;
    }

private:
    struct Slot {
        size_t node;
        size_t index; // in the entries of the table
    };
    typedef std::map<const Function*, Slot> Slots;

    TableContext& c_;
    const PlacedSubobjects all_;
    const bool construction_;
    const PlacedSubobjects asked_; // which slots are unused is seen here
    std::map<std::pair<const Record*, int64_t>, unsigned> points_;
    std::set<const Record*> visited_, primary_virtuals_;
    int64_t size_ = 0;

    const Record& record(size_t node) const { return all_.record(node); }
    size_t primary_of(size_t node) { return FrontBuilder::primary_of(c_, all_, node); }

    // `on_virtual_way`: a virtual base, or in one.
    void add_with_secondaries(size_t node, bool is_virtual, bool on_virtual_way) {
        add_table(node, is_virtual);
        add_secondaries(node, on_virtual_way);
    }
    void add_secondaries(size_t node, bool on_virtual_way) {
        const size_t primary = primary_of(node);
        for (size_t b : all_.nodes[node].bases) {
            if (all_.nodes[b].is_virtual || !c_.records.traits(record(b))->dynamic) continue;
            // 2.6.4: nothing in such a base depends on what is being constructed.
            if (construction_ && !on_virtual_way && !has_virtual_bases(record(b))) continue;
            if (b == primary) add_secondaries(b, on_virtual_way); // shares the table; others in it do not
            else add_with_secondaries(b, false, on_virtual_way);
        }
    }
    void find_primary_virtuals(size_t node) {
        const size_t primary = primary_of(node);
        if (primary && all_.nodes[primary].is_virtual && all_.offsets[primary] == all_.offsets[node]) primary_virtuals_.insert(&record(primary));
        for (size_t b : all_.nodes[node].bases)
            if (!all_.nodes[b].is_virtual || visited_.insert(&record(b)).second) find_primary_virtuals(b);
    }
    void add_virtual_bases(size_t node) {
        for (size_t b : all_.nodes[node].bases) {
            const Record& base = record(b);
            if (all_.nodes[b].is_virtual && c_.records.traits(base)->dynamic && !primary_virtuals_.count(&base) && visited_.insert(&base).second)
                add_with_secondaries(b, true, true);
            add_virtual_bases(b);
        }
    }

    void add_table(size_t node, bool is_virtual) {
        Vtable t;
        t.vptr_offset = static_cast<uint64_t>(all_.offsets[node]);
        const FrontBuilder front(c_, all_, node, is_virtual);
        t.entries.assign(front.front.entries.rbegin(), front.front.entries.rend());
        VtableEntry top;
        top.kind = VtableEntry::OffsetToTop;
        top.offset = -2 * c_.pointer();
        top.value = all_.offsets[0] - all_.offsets[node];
        t.entries.push_back(top);
        VtableEntry info;
        info.kind = VtableEntry::TypeInfo;
        info.offset = -c_.pointer();
        info.symbol.kind = SpecialKind::TypeInfo;
        info.symbol.type = c_.type_of(record(0));
        t.entries.push_back(info);
        const size_t first = t.entries.size();

        Slots slots;
        std::vector<const Record*> primaries;
        add_functions(node, node, primaries, t, slots);
        for (const auto& s : slots) adjust_this(*s.first, s.second, node, t);
        for (size_t i = first; i < t.entries.size(); ++i) finish(t.entries[i], static_cast<int64_t>(i - first));
        t.address_point = static_cast<uint64_t>(size_ + c_.pointer() * static_cast<int64_t>(first));
        size_ += c_.pointer() * static_cast<int64_t>(t.entries.size());

        // Every class that shares the pointer.
        for (size_t n = node;;) {
            points_[std::make_pair(&record(n), all_.offsets[node])] = static_cast<unsigned>(tables.size());
            const size_t primary = primary_of(n);
            if (!primary || all_.offsets[primary] != all_.offsets[node]) break;
            n = primary;
        }
        if (!node)
            for (const auto& s : slots) own_slots[s.first] = c_.pointer() * static_cast<int64_t>(s.second.index - first);
        tables.push_back(t);
    }

    // The functions of the primary base first; a class then adds what overrides nothing there, or returns something that has
    // to be converted.
    void add_functions(size_t node, size_t first, std::vector<const Record*>& primaries, Vtable& t, Slots& slots) {
        if (const size_t primary = primary_of(node)) {
            add_functions(primary, first, primaries, t, slots);
            primaries.push_back(&record(primary));
        }
        for (const Function* f : c_.functions(record(node))) {
            const Function* overridden = nullptr;
            for (size_t i = primaries.size(); i-- && !overridden;) overridden = c_.same_in(*primaries[i], *f);
            if (overridden && c_.result_shift(*f, *overridden).empty()) {
                const auto old = slots.find(overridden);
                if (old != slots.end()) {
                    const size_t index = old->second.index;
                    slots.erase(old);
                    slots[f] = Slot{node, index};
                    continue;
                }
            }
            slots[f] = Slot{node, t.entries.size()};
            const Overrider o = all_.overrider(c_, node, *f);
            VtableEntry e;
            e.function = o.function;
            const bool destructor = f->kind == FunctionKind::Destructor;
            const Shift result = c_.result_shift(*o.function, *f);
            const bool follows = c_.facts().converting_slots_follow_their_class && !result.empty();
            if (!(follows ? caller_of_converting(o, *f, node, first).second : is_used(o, node, first))) {
                e.kind = VtableEntry::Zero;
            } else if (o.function->is_pure) {
                e.kind = VtableEntry::Pure;
            } else if (c_.is_deleted(record(o.node), *o.function)) {
                e.kind = VtableEntry::Deleted;
            } else {
                e.kind = VtableEntry::Function;
                if (result.virtual_base) {
                    const int64_t at = front_of(c_, *covariant_class(o.function->type->result)).virtual_bases[result.virtual_base];
                    e.symbol.result_vbase_offset = at;
                    e.result_way.push_back(add_loaded(at, static_cast<unsigned>(c_.pointer())));
                }
                e.symbol.result_offset = result.offset;
                append(e.result_way, result.offset);
            }
            t.entries.push_back(e);
            if (!destructor) continue;
            e.variant = StructorVariant::Deleting;
            t.entries.push_back(e);
        }
    }

    // A class whose virtual primary base went elsewhere keeps slots for its functions that no call uses, because calls go
    // through the table of that base.
    bool is_used(const Overrider& o, size_t node, size_t first) {
        if (asked_.offsets[node] == asked_.offsets[first] || &record(o.node) == &record(first)) return true;
        for (size_t n = first;;) {
            if (overrides_in(record(o.node), record(n), *o.function)) return true;
            const size_t primary = primary_of(n);
            if (!primary || asked_.offsets[primary] != asked_.offsets[first]) return false;
            n = primary;
        }
    }
    // GCC, with a result that is converted: a base that overrides the function itself uses another slot, so the first one down
    // the primary bases that needs no conversion in this slot is the one that calls through it. 0 and false if a class on the
    // way there lost its table. `f` is the function that the slot is from, or a later one in it, of the class at `node`.
    std::pair<size_t, bool> caller_of_converting(const Overrider& o, const Function& f, size_t node, size_t first) {
        std::vector<size_t> way(1, first);
        while (way.back() != node) way.push_back(primary_of(way.back()));
        const auto keeps_primary = [&](size_t i) { return asked_.offsets[way[i]] == asked_.offsets[way[i + 1]]; };
        size_t i = 0;
        for (; !c_.same_in(record(way[i]), f); ++i)
            if (!keeps_primary(i)) return std::make_pair(0, false);
        if (&record(way[i]) == &record(o.node)) ++i;
        for (; i + 1 < way.size() && converts(record(way[i]), way.size() - 1 - i, f); ++i)
            if (!keeps_primary(i)) return std::make_pair(0, false);
        return std::make_pair(way[i], true);
    }
    // Whether an object of this very class has a converting function in a slot that is from so many primary bases below.
    bool converts(const Record& r, size_t below, const Function& f) {
        const PlacedSubobjects own(c_, r, 0, r);
        size_t node = 0;
        while (below--) node = FrontBuilder::primary_of(c_, own, node);
        return !c_.result_shift(*own.overrider(c_, node, f).function, f).empty();
    }
    bool overrides_in(const Record& derived, const Record& base, const Function& f) {
        std::set<const Record*> bases;
        collect_bases(derived, bases);
        return bases.count(&base) && c_.same_in(base, f);
    }

    void adjust_this(const Function& f, const Slot& slot, size_t first, Vtable& t) {
        VtableEntry& e = t.entries[slot.index];
        if (e.kind != VtableEntry::Function) return;
        const Overrider o = all_.overrider(c_, slot.node, f);
        // Where the result is converted, `this` goes the long way even if it ends where it was.
        if (all_.offsets[slot.node] == all_.offsets[o.node] && e.result_way.empty()) return;
        const bool follows = c_.facts().converting_slots_follow_their_class && !e.result_way.empty();
        const Shift shift = all_.shift(o.node, follows ? caller_of_converting(o, f, slot.node, first).first : slot.node);
        if (shift.empty()) return;
        const size_t entries = f.kind == FunctionKind::Destructor ? 2 : 1;
        for (size_t i = slot.index; i < slot.index + entries; ++i) {
            VtableEntry& entry = t.entries[i];
            append(entry.this_way, -shift.offset);
            entry.symbol.offset = -shift.offset;
            if (!shift.virtual_base) continue;
            const PlacedSubobjects base(c_, *shift.virtual_base, 0, *shift.virtual_base);
            const int64_t at = FrontBuilder(c_, base, 0, true).front.of(f);
            entry.this_way.push_back(add_loaded(at, static_cast<unsigned>(c_.pointer())));
            entry.symbol.vcall_offset = at;
        }
    }

    void finish(VtableEntry& e, int64_t index) {
        e.offset = index * c_.pointer();
        // The thunk of a destructor is there for others, but an object that is abstract is never destroyed through its table.
        if (e.kind == VtableEntry::Function && e.function->kind == FunctionKind::Destructor && c_.facts().unusable_destructors_are_zero &&
            (construction_ || c_.records.traits(record(0))->abstract))
            e.kind = VtableEntry::Zero;
        if (e.kind == VtableEntry::Pure) e.symbol.kind = SpecialKind::PureVirtual;
        if (e.kind == VtableEntry::Deleted) e.symbol.kind = SpecialKind::DeletedVirtual;
        if (e.kind == VtableEntry::Zero) e.this_way.clear(), e.result_way.clear();
        if (e.kind != VtableEntry::Function || (e.this_way.empty() && e.result_way.empty())) return;
        e.symbol.kind = SpecialKind::Thunk;
        e.symbol.function = e.function;
        e.symbol.variant = e.variant;
    }
};

// 2.6.2. The table of the addresses that constructors and destructors of bases give to vtable pointers.
class VttBuilder {
public:
    VttBuilder(TableContext& context, const Record& r, Group& own, VirtualTables& out)
        : c_(context), all_(context, r, 0, r), own_(own), out_(out) {
        add_vtt(0);
    }

private:
    TableContext& c_;
    const PlacedSubobjects all_;
    Group& own_;
    VirtualTables& out_;
    std::set<const Record*> visited_;

    const Record& record(size_t node) const { return all_.record(node); }

    void add_vtt(size_t node) {
        if (!has_virtual_bases(record(node))) return;
        if (node) {
            out_.sub_vtts.push_back(SubVtt{&record(node), static_cast<uint64_t>(all_.offsets[node]), static_cast<unsigned>(out_.vtt.size())});
            ConstructionVtables v;
            v.base = &record(node);
            v.offset = static_cast<uint64_t>(all_.offsets[node]);
            v.symbol.kind = SpecialKind::ConstructionVtable;
            v.symbol.record = &record(0);
            v.symbol.path.push_back(v.base);
            v.symbol.offset = all_.offsets[node];
            Group group(c_, record(node), all_.offsets[node], record(0),
                        all_.nodes[node].is_virtual && c_.facts().constructions_have_vcall_offsets);
            v.tables = group.tables;
            for (Vtable& t : v.tables) t.symbol = v.symbol;
            const int index = static_cast<int>(out_.constructions.size());
            out_.constructions.push_back(v);
            add_pointers(node, group, index);
        } else {
            add_pointers(node, own_, -1);
        }
        if (node) return;
        std::set<const Record*> visited;
        add_virtual_vtts(node, visited);
    }
    void add_pointers(size_t node, Group& group, int construction) {
        add_pointer(node, group, construction);
        for (size_t b : all_.nodes[node].bases)
            if (!all_.nodes[b].is_virtual) add_vtt(b);
        std::set<const Record*> visited;
        add_secondary_pointers(node, false, group, construction, visited);
    }
    void add_pointer(size_t node, Group& group, int construction) {
        out_.vtt.push_back(VttEntry{construction, group.table_of(record(node), all_.offsets[node])});
    }
    void add_secondary_pointers(size_t node, bool on_virtual_way, Group& group, int construction, std::set<const Record*>& visited) {
        if (!has_virtual_bases(record(node)) && !on_virtual_way) return;
        for (size_t b : all_.nodes[node].bases) {
            const bool is_virtual = all_.nodes[b].is_virtual;
            if (!c_.records.traits(record(b))->dynamic || (is_virtual && !visited.insert(&record(b)).second)) continue;
            const bool shares = !is_virtual && FrontBuilder::primary_of(c_, all_, node) == b;
            if (!shares && (has_virtual_bases(record(b)) || on_virtual_way || is_virtual)) add_pointer(b, group, construction);
            add_secondary_pointers(b, on_virtual_way || is_virtual, group, construction, visited);
        }
    }
    void add_virtual_vtts(size_t node, std::set<const Record*>& visited) {
        for (size_t b : all_.nodes[node].bases) {
            if (all_.nodes[b].is_virtual) {
                if (!visited.insert(&record(b)).second) continue;
                add_vtt(b);
            }
            add_virtual_vtts(b, visited);
        }
    }
};
} // namespace

int64_t vbase_offset_place(TableContext& context, const Record& record, const Record& base) {
    return front_of(context, record).virtual_bases[&base];
}

VirtualTables itanium_tables(TableContext& context, const Record& record) {
    VirtualTables out;
    Group group(context, record, 0, record, false);
    out.vtables = group.tables;
    for (Vtable& t : out.vtables) t.symbol.record = &record;
    VttBuilder(context, record, group, out);
    return out;
}

VirtualCall itanium_call(TableContext& context, const PlacedSubobjects& all, size_t node, const Function& function, StructorVariant variant) {
    VirtualCall call;
    const Shift shift = all.shift(0, node);
    if (shift.virtual_base) call.to_this.push_back(add_loaded(front_of(context, all.record(0)).virtual_bases[shift.virtual_base], static_cast<unsigned>(context.pointer())));
    append(call.to_this, shift.offset);
    call.to_vptr = call.to_this;
    const Group group(context, all.record(node), 0, all.record(node), false);
    const auto slot = group.own_slots.find(&function);
    if (slot == group.own_slots.end()) context.fail(unsupported("a function without a place in its class's virtual table"));
    else call.slot = slot->second + (variant == StructorVariant::Deleting ? context.pointer() : 0);
    return call;
}

} // namespace linkrule
