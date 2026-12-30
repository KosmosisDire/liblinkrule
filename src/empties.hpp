// Internal: keeps two empty classes of one type from sharing an address, which C++ forbids. Used by both layouts.
#pragma once
#include <algorithm>
#include <functional>
#include <set>

#include "records.hpp"

namespace linkrule {

// One base subobject of the class being laid out. A virtual base exists once.
struct Subobject {
    const Record* record;
    std::vector<Subobject*> bases;        // as in Record::bases
    Subobject* primary_virtual = nullptr; // the virtual base that shares this one's address
    Subobject* claimed_by = nullptr;      // of a virtual base: whose primary base it is
};

class Empties {
public:
    Empties(Records& all, const Record& r) : all_(all) {
        const auto measure = [this](const Record& part) {
            const ClassLayout& l = *all_.layout(part);
            largest_ = std::max(largest_, l.no_data ? l.size : l.largest_empty);
        };
        for (const Base& b : r.bases) measure(*b.record);
        for (const Field& f : r.fields)
            if (const Record* record = record_of(f.type)) measure(*record);
    }

    // The size of the largest empty class anywhere in the bases and fields.
    uint64_t largest() const { return largest_; }

    // A field that takes no room of its own.
    bool is_overlapping_empty(const Field& f) const {
        const Record* record = all_.overlapping_class(f);
        return record && all_.layout(*record)->no_data;
    }

    // A field that leaves its class empty.
    bool leaves_empty(const Field& f) const {
        if (is_overlapping_empty(f)) return true;
        const Record* record = record_of(f.type);
        return all_.facts().overlapping_arrays_are_nothing && record && all_.overlaps(f) && all_.layout(*record)->no_data;
    }

    // The empty classes that start before `end` in a base that has been placed, or only the base itself.
    void remember(const Record& base, uint64_t offset, uint64_t end, bool inside) {
        const auto place = [this](const Record& r, uint64_t at) {
            placed_[at].insert(&r);
            return false;
        };
        if (inside) walk(base, nullptr, false, offset, end, place);
        else if (offset < end && all_.layout(base)->no_data) place(base, offset);
    }

    void remember(const std::set<const Record*>& classes, uint64_t offset) {
        placed_[offset].insert(classes.begin(), classes.end());
    }

    // Finds the first offset, from `offset` on by way of `next`, where no empty class in the object (a Subobject or the
    // type of a field) meets another of its type, and remembers the empty classes there: with `may_overlap_later` all of them, as
    // Clang does for any field with [[no_unique_address]], also an array.
    template <class Object>
    uint64_t find_place(const Object& object, uint64_t offset, const std::function<uint64_t(uint64_t)>& next,
                        bool may_overlap_later) {
        if (!largest_) return offset;
        const uint64_t end = placed_.empty() ? 0 : placed_.rbegin()->first + 1;
        while (walk(object, offset, end, [this](const Record& r, uint64_t at) {
            const auto found = placed_.find(at);
            return found != placed_.end() && found->second.count(&r) != 0;
        }))
            offset = next(offset);
        // What follows goes at the end of the data, or at zero if it is empty itself, so later offsets cannot matter.
        walk(object, offset, may_overlap_later ? UINT64_MAX : largest_, [this](const Record& r, uint64_t at) {
            placed_[at].insert(&r);
            return false;
        });
        return offset;
    }

private:
    typedef std::function<bool(const Record&, uint64_t)> Visit;

    bool walk(const Subobject& base, uint64_t offset, uint64_t end, const Visit& visit) const {
        return walk(*base.record, &base, false, offset, end, visit);
    }

    // Calls visit(record, offset) for every empty class inside an object, up to an offset, until one returns true.
    // `sub` is the object's place in the hierarchy being laid out, null inside a finished object.
    bool walk(const Record& r, const Subobject* sub, bool complete, uint64_t offset, uint64_t end,
              const Visit& visit) const {
        if (offset >= end) return false;
        const ClassLayout& l = *all_.layout(r);
        if (l.no_data && visit(r, offset)) return true;
        for (size_t i = 0; i < r.bases.size(); ++i)
            if (!r.bases[i].is_virtual && walk(*r.bases[i].record, sub ? sub->bases[i] : nullptr, false,
                                               offset + l.base_offsets[i], end, visit))
                return true;
        if (complete) {
            for (const RecordLayout::VirtualBase& v : l.virtual_bases)
                if (walk(*v.record, nullptr, false, offset + v.offset, end, visit)) return true;
        } else if (sub && sub->primary_virtual && sub->primary_virtual->claimed_by == sub) {
            if (walk(*sub->primary_virtual->record, sub->primary_virtual, false, offset, end, visit)) return true;
        }
        for (size_t i = 0; i < r.fields.size(); ++i)
            if (!r.fields[i].is_bitfield && walk(r.fields[i].type, offset + l.field_bit_offsets[i] / 8, end, visit))
                return true;
        return false;
    }

    bool walk(QualType type, uint64_t offset, uint64_t end, const Visit& visit) const {
        const Record* record = record_of(type);
        if (!record) return false;
        uint64_t count = 1;
        for (; type.type->kind == TypeKind::Array; type = type.type->element) count *= type.type->count;
        for (uint64_t i = 0; i < count && offset < end; ++i, offset += all_.layout(*record)->size)
            if (walk(*record, nullptr, true, offset, end, visit)) return true;
        return false;
    }

    Records& all_;
    uint64_t largest_ = 0;
    std::map<uint64_t, std::set<const Record*>> placed_; // the empty classes at each offset
};

} // namespace linkrule
