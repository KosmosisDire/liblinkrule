// Class layout by the Itanium C++ ABI, chapter 2.4, with the bit-field rules of the platform's C ABI.
#include <algorithm>
#include <list>
#include <set>

#include "empties.hpp"

namespace linkrule {

namespace {

class Builder {
public:
    Builder(Records& all, const Record& r)
        : all_(all), facts_(all.facts()), r_(r), traits_(*all.traits(r)), empties_(all, r) {}

    ClassLayout build() {
        is_union_ = r_.tag == Tag::Union;
        out_.align = align_without_bits_ = std::max(1u, all_.asked_align(r_.align));
        // GCC drops packed from a class with a field that it cannot pack; bit-fields in it stay packed.
        out_.packed = r_.packed;
        if (facts_.unpackable_field_ends_packed)
            for (const Field& f : r_.fields) out_.packed &= can_pack(f);
        out_.no_data = !traits_.dynamic;
        for (const Base& b : r_.bases) out_.no_data &= layout(*b.record).no_data;
        for (const Field& f : r_.fields)
            out_.no_data &= f.is_bitfield ? is_no_data(f, facts_) : empties_.leaves_empty(f);
        out_.largest_empty = empties_.largest();
        out_.base_offsets.resize(r_.bases.size());

        place_nonvirtual_bases();
        end_ = size_;
        for (const Field& f : r_.fields) place(f);
        if (!r_.fields.empty()) {
            const Field& last = r_.fields.back();
            if (last.is_bitfield && last.bit_width <= all_.size_of(last.type)->size * 8) skip_rest_of_unit();
        }
        out_.nv_size = size_;
        out_.nv_align = out_.align;
        // GCC only hands an empty class's alignment on when something in it was written with alignas.
        const bool hands_on = facts_.bitfields_align_empty_bases || all_.asked_align(r_.align) || align_without_bits_ > 1;
        out_.empty_align = hands_on ? out_.align : 1;
        look_for_empties();
        place_virtual_bases(r_);
        out_.data_size = facts_.overlapping_fields_end_at_bits ? end_ : std::max(out_.nv_size, data_);
        for (const RecordLayout::VirtualBase& v : out_.virtual_bases) // an empty one may lie behind the data
            out_.data_size = std::max(out_.data_size, spanned_end(v.offset, layout(*v.record)));
        for (size_t i = 0; i < r_.bases.size(); ++i)
            if (r_.bases[i].is_virtual) out_.base_offsets[i] = out_.virtual_offset(*r_.bases[i].record);

        out_.of_size_zero = !size_ && out_.no_data;
        if (out_.of_size_zero) size_ = 1;
        out_.size = round_up(std::max(size_, padded_), out_.align);
        // 2.2: the tail padding of plain data is never reused.
        if (traits_.abi_pod) out_.nv_size = out_.data_size = out_.size;
        if (!facts_.has_overlapping_fields) out_.data_size = out_.size;
        else if (out_.no_data) out_.data_size = 0;
        if (traits_.dynamic) out_.vptr_offset = 0;
        return out_;
    }

private:
    const ClassLayout& layout(const Record& r) const { return *all_.layout(r); }
    // Up to where a virtual base keeps what follows the class as a [[no_unique_address]] field away.
    uint64_t spanned_end(uint64_t offset, const ClassLayout& base) const {
        switch (facts_.overlapping_fields_span_virtual_bases) {
        case SpannedBases::NotEmpty: return base.no_data ? 0 : offset + base.nv_size;
        case SpannedBases::OfTheirSize: return offset + (base.of_size_zero ? 0 : base.nv_size);
        default: return offset + std::max<uint64_t>(base.nv_size, 1);
        }
    }
    bool dynamic(const Record& r) const { return all_.traits(r)->dynamic; }
    uint64_t capped(uint64_t align) const { return r_.pack ? std::min<uint64_t>(align, r_.pack) : align; }
    void raise(uint64_t align) {
        out_.align = std::max(out_.align, align);
        align_without_bits_ = std::max(align_without_bits_, align);
    }

    // The place of the next field, in bits. `width` is what it takes there by its type.
    void place_at(uint64_t offset, uint64_t width) {
        out_.field_bit_offsets.push_back(offset);
        end_ = std::max(end_, round_up(offset + width, 8) / 8);
    }
    void place_bits_at(uint64_t offset, uint64_t width, SizeAlign type) {
        place_at(offset, std::min(width, type.size * 8));
    }

    // ---- Bases

    Subobject* describe(const Record& r, bool is_virtual) {
        if (is_virtual && virtuals_.count(&r)) return virtuals_[&r];
        subobjects_.push_back(Subobject());
        Subobject* s = &subobjects_.back();
        s->record = &r;
        if (is_virtual) virtuals_[&r] = s;
        const ClassLayout& l = layout(r);
        const Record* primary = l.primary_base_is_virtual ? l.primary_base : nullptr;
        // The first in inheritance order to ask for a virtual base as its primary base gets it.
        const auto claim = [&]() {
            Subobject* base = virtuals_[primary];
            base->claimed_by = s;
            s->primary_virtual = base;
        };
        const bool known = primary && virtuals_.count(primary);
        if (known && !virtuals_[primary]->claimed_by) claim();
        for (const Base& b : r.bases) s->bases.push_back(describe(*b.record, b.is_virtual));
        if (primary && !known) claim(); // also from a class inside this one, which comes later in that order
        return s;
    }

    void find_indirect_primaries(const Record& r) {
        for (const Base& b : r.bases) {
            const ClassLayout& l = layout(*b.record);
            if (l.primary_base_is_virtual) indirect_primaries_.insert(l.primary_base);
            find_indirect_primaries(*b.record);
        }
    }

    // The first nearly empty virtual base that is no other base's primary base; if there is none, the first of all.
    const Record* find_virtual_primary(const Record& r, const Record*& first) const {
        for (const Base& b : r.bases) {
            if (b.is_virtual && layout(*b.record).nearly_empty) {
                if (!indirect_primaries_.count(b.record)) return b.record;
                if (!first) first = b.record;
            }
            if (const Record* found = find_virtual_primary(*b.record, first)) return found;
        }
        return nullptr;
    }

    void choose_primary() {
        if (!traits_.dynamic) return;
        find_indirect_primaries(r_);
        for (const Base& b : r_.bases)
            if (!b.is_virtual && dynamic(*b.record)) {
                out_.primary_base = b.record;
                return;
            }
        const Record* first = nullptr;
        const Record* found = find_virtual_primary(r_, first);
        out_.primary_base = found ? found : first;
        out_.primary_base_is_virtual = out_.primary_base != nullptr;
    }

    void place_nonvirtual_bases() {
        choose_primary();
        std::vector<Subobject*> bases;
        for (const Base& b : r_.bases) bases.push_back(describe(*b.record, b.is_virtual));
        if (out_.primary_base_is_virtual) {
            Subobject* primary = virtuals_[out_.primary_base];
            if (primary->claimed_by) primary->claimed_by->primary_virtual = nullptr;
            primary->claimed_by = nullptr;
            indirect_primaries_.insert(out_.primary_base);
            placed_.insert(out_.primary_base);
            place_virtual(*primary);
        } else if (!out_.primary_base && traits_.dynamic) {
            if (!out_.packed) raise(capped(facts_.pointer_size));
            size_ = data_ = facts_.pointer_size;
        }
        bool primary_done = false;
        for (int pass = 0; pass < 2; ++pass) // the primary base first
            for (size_t i = 0; i < r_.bases.size(); ++i) {
                const Base& b = r_.bases[i];
                if (b.is_virtual) continue;
                const bool primary = !out_.primary_base_is_virtual && b.record == out_.primary_base;
                if (primary != (pass == 0) || (primary && primary_done)) continue;
                primary_done |= primary;
                out_.base_offsets[i] = place(*bases[i]);
                add_primary_virtuals(*bases[i], out_.base_offsets[i]);
            }
    }

    // The next offset to try when an empty class is in the way: from zero, the end of the data.
    std::function<uint64_t(uint64_t)> stepping(uint64_t align) const {
        return [this, align](uint64_t offset) { return offset == 0 && data_ ? round_up(data_, align) : offset + align; };
    }
    // The same for what is no empty class: it goes on from the end of the data, by the alignment of its type.
    std::function<uint64_t(uint64_t)> stepping(uint64_t align, uint64_t type_align) const {
        if (!facts_.moved_parts_ignore_packing) return stepping(align);
        uint64_t from = data_;
        return [from, align, type_align](uint64_t) mutable { return round_up(from += type_align, align); };
    }

    uint64_t place(const Subobject& base) {
        const ClassLayout& l = layout(*base.record);
        const uint64_t base_align = r_.packed && facts_.packs_bases ? 1 : l.nv_align;
        const uint64_t align = capped(base_align);
        if (l.no_data) {
            const uint64_t step = facts_.moved_parts_ignore_packing ? base_align : align;
            const uint64_t offset = empties_.find_place(base, 0, stepping(step), true);
            raise(std::min(offset ? step : base_align, l.empty_align));
            size_ = std::max(size_, offset + l.size);
            return offset;
        }
        raise(align);
        skip_rest_of_unit();
        unit_ = 0;
        const uint64_t offset = empties_.find_place(base, round_up(data_, align), stepping(align, l.nv_align), false);
        data_ = offset + l.nv_size;
        size_ = std::max(size_, data_);
        return offset;
    }

    void place_virtual(const Subobject& base) {
        const uint64_t offset = place(base);
        out_.virtual_bases.push_back(RecordLayout::VirtualBase{base.record, offset});
        add_primary_virtuals(base, offset);
    }

    // The virtual bases that share their address with a base that has just been placed.
    void add_primary_virtuals(const Subobject& base, uint64_t offset) {
        const Subobject* primary = base.primary_virtual;
        if (primary && primary->claimed_by == &base) {
            out_.virtual_bases.push_back(RecordLayout::VirtualBase{primary->record, offset});
            add_primary_virtuals(*primary, offset);
        }
        for (size_t i = 0; i < base.bases.size(); ++i)
            if (!base.record->bases[i].is_virtual)
                add_primary_virtuals(*base.bases[i], offset + layout(*base.record).base_offsets[i]);
    }

    // 2.4 III: in inheritance order, those that are no primary base.
    void place_virtual_bases(const Record& r) {
        for (const Base& b : r.bases) {
            if (b.is_virtual && !indirect_primaries_.count(b.record)) {
                if (!placed_.insert(b.record).second) continue;
                free_bits_ = 0;
                place_virtual(*virtuals_[b.record]);
            }
            place_virtual_bases(*b.record);
        }
    }

    // Fills in nearly_empty and spreads_empties, once the nonvirtual part is there.
    void look_for_empties() {
        bool only_pointer = traits_.dynamic;
        unsigned with_pointer = 0;
        for (size_t i = 0; i < r_.bases.size(); ++i) {
            if (r_.bases[i].is_virtual) continue;
            const ClassLayout& l = layout(*r_.bases[i].record);
            with_pointer += l.nearly_empty;
            const bool spread = out_.base_offsets[i] != 0 || l.spreads_empties;
            only_pointer &= l.nearly_empty || (l.no_data && !spread);
            out_.spreads_empties |= spread;
        }
        for (size_t i = 0; i < r_.fields.size(); ++i) {
            const Field& f = r_.fields[i];
            only_pointer &= f.is_bitfield ? is_no_data(f, facts_) : empties_.is_overlapping_empty(f);
            if (f.type.type->kind == TypeKind::Record)
                out_.spreads_empties |= out_.field_bit_offsets[i] != 0 || layout(*f.type.type->record).spreads_empties;
        }
        out_.nearly_empty = facts_.nearly_empty_by_parts ? only_pointer && with_pointer <= 1
                                                         : traits_.dynamic && out_.nv_size == facts_.pointer_size;
    }

    // ---- Fields

    void place(const Field& f) {
        const SizeAlign type = *all_.size_of(f.type);
        if (f.is_bitfield) {
            if (facts_.bitfields == BitFields::SystemV) return place_bits(f, type);
            return facts_.bitfields == BitFields::MicrosoftByGcc ? place_gcc_ms_bits(f, type) : place_ms_bits(f, type);
        }
        const bool overlapping_empty = empties_.is_overlapping_empty(f);
        if (overlapping_empty && facts_.empty_fields_stand_aside) return place_aside(f, type);
        uint64_t align = can_pack(f) ? 1 : type.align;
        align = capped(std::max<uint64_t>(align, all_.asked_align(f.align)));
        // GCC skips the rest of the padding a second time, but only where the field needs no alignment yet. It then
        // aligns for the type alone, so that a field with alignas can end up between its multiples.
        if (after_padding_ && rest_of_unit_ && !is_union_) {
            if (data_ % align) unit_ = 0;
            else align = can_pack(f) ? 1 : capped(type.align);
        }
        skip_rest_of_unit();
        free_bits_ = 0;
        unit_ = 0;
        after_padding_ = false;
        const Record* overlapping = all_.overlapping_class(f);
        const uint64_t occupied = overlapping ? layout(*overlapping).data_size : type.size;

        uint64_t offset = 0;
        if (!is_union_)
            offset = empties_.find_place(f.type, overlapping_empty ? 0 : round_up(data_, align),
                                         overlapping_empty ? stepping(align) : stepping(align, type.align), all_.overlaps(f));
        place_at(offset * 8, (overlapping_empty ? type.size : occupied) * 8);
        if (!overlapping_empty) {
            data_ = std::max(data_, offset + occupied);
            if (!overlapping || facts_.overlapping_fields_keep_padding)
                padded_ = std::max(padded_, offset + type.size);
            size_ = std::max(size_, data_);
        } else {
            size_ = std::max(size_, offset + type.size);
        }
        raise(capped(std::max<uint64_t>(align, all_.asked_align(f.align))));
    }

    // How GCC places an empty [[no_unique_address]] field: like an empty base. Bit-fields around it still share their
    // bytes, and neither packed nor #pragma pack changes its alignment.
    void place_aside(const Field& f, SizeAlign type) {
        const uint64_t step = std::max<uint64_t>(type.align, all_.asked_align(f.align));
        uint64_t offset = 0;
        if (!is_union_)
            offset = empties_.find_place(f.type, 0, [&](uint64_t at) {
                return at ? at + step : std::max(round_up((data_ * 8 - free_bits_) / 8, type.align), type.align);
            }, true);
        place_at(offset * 8, type.size * 8);
        size_ = std::max(size_, offset + type.size);
        raise(all_.asked_align(f.align) ? step : layout(*f.type.type->record).empty_align);
    }

    bool can_pack(const Field& f) {
        if (!r_.packed) return false;
        const Record* record = record_of(f.type);
        if (!record || facts_.packs_every_field) return true;
        if (facts_.packs_every_array && f.type.type->kind == TypeKind::Array) return true;
        return all_.traits(*record)->abi_pod || layout(*record).packed;
    }

    // The bit-field rule of the System V ABI: at the next free bit, unless it would then cross more units of its type
    // than it has to. No padding is ever added in packed classes.
    void place_bits(const Field& f, SizeAlign type) {
        const uint64_t width = f.bit_width, unit = type.size * 8;
        if (width > unit) return place_wide_bits(width, type);
        const uint64_t next = is_union_ ? 0 : data_ * 8 - free_bits_;
        // Under #pragma pack, packed does not lower the alignment a bit-field asks for.
        uint64_t align = r_.packed && !r_.pack && width ? 1 : type.align * 8;
        if (width && r_.pack) align = std::min<uint64_t>(align, r_.pack * 8);
        uint64_t at = next;
        if (!width || (!r_.pack && next % align + width > unit)) at = round_up(next, align);
        place_bits_at(at, width, type);
        end_bits(at + width);
        if (!f.name.empty() || facts_.anonymous_bitfields_align) out_.align = std::max(out_.align, align / 8);
    }

    // 2.4 II 2: a bit-field wider than its type is placed like the largest integer that fits in it; the rest is padding.
    uint64_t integer_within(uint64_t width) const {
        uint64_t size = 1;
        for (uint64_t bytes : {uint64_t(2), uint64_t(4), uint64_t(8), uint64_t(16)})
            if (bytes * 8 <= width && (bytes < 16 || facts_.wide_bitfields_use_int128)) size = bytes;
        return size;
    }

    // GCC adds the padding as a field of its own.
    void align_for_padding(uint64_t at, uint64_t width) {
        if (!facts_.bitfield_padding_aligns) return;
        for (uint64_t bits : {16, 32, 64, 128})
            if (bits == width && at % bits == 0) raise(capped(bits / 8));
    }

    void place_wide_bits(uint64_t width, SizeAlign type) {
        uint64_t align = integer_within(width);
        if (facts_.packs_wide_bitfields) align = r_.packed ? 1 : capped(align);
        const uint64_t at = is_union_ ? 0 : round_up(data_, align) * 8;
        place_bits_at(at, width, type);
        end_bits(at + width);
        raise(align);
        if (r_.packed && r_.pack && facts_.packs_wide_bitfields) raise(capped(type.align));
        const uint64_t integer = is_union_ ? 0 : integer_within(width) * 8;
        align_for_padding(at + integer, width - integer);
    }

    void end_bits(uint64_t end) {
        const uint64_t bytes = round_up(end, 8) / 8;
        data_ = is_union_ ? std::max(data_, bytes) : bytes;
        size_ = std::max(size_, data_);
        free_bits_ = is_union_ ? 0 : bytes * 8 - end;
    }

    // GCC's version of Microsoft's rule. The next bit-field goes straight after the last one, and the rest of the unit is
    // only skipped when something else follows or when the class ends. packed takes away all alignment.
    void place_gcc_ms_bits(const Field& f, SizeAlign type) {
        const uint64_t width = f.bit_width;
        const bool wide = width > type.size * 8;
        after_padding_ = false;
        const uint64_t integer = wide ? integer_within(width) : 1;
        const uint64_t wanted = !wide ? 1 : 8 * capped(integer);
        if (width ? !r_.packed : unit_ != 0) raise(capped(std::max(type.align, integer)));
        if (is_union_) {
            place_bits_at(0, width, type);
            return end_bits(width);
        }
        place_bits_at(add_to_unit(wide ? integer * 8 : width, type, wanted), width, type);
        if (width > integer * 8 && wide) { // the padding, as chars; it takes the rest of its last char at once
            const uint64_t padding = width - integer * 8;
            add_to_unit(padding, SizeAlign{1, 1}, 1);
            skip_rest_of_unit();
            after_padding_ = true;
        }
    }

    uint64_t add_to_unit(uint64_t width, SizeAlign type, uint64_t wanted) {
        const uint64_t unit = type.size * 8;
        const uint64_t unused = width > unit ? 0 : unit - width;
        uint64_t at = data_ * 8 - free_bits_;
        if (unit_ == unit && width && width <= rest_of_unit_) {
            rest_of_unit_ -= width;
        } else {
            if (unit_) at += rest_of_unit_;
            at = round_up(at, wanted);
            const bool same = unit_ == unit; // out of bits, or a width of zero: already at the end of a unit
            if (!same && (unit_ || width)) at = round_up(at, (r_.packed ? 1 : capped(type.align)) * 8);
            rest_of_unit_ = unused;
        }
        unit_ = width ? unit : 0;
        end_bits(at + width);
        return at;
    }

    // GCC forgets that it has done this already, so it can happen twice: at the end of the class and before the first
    // virtual base.
    void skip_rest_of_unit() {
        if (facts_.bitfields == BitFields::MicrosoftByGcc && unit_ && !is_union_)
            end_bits(data_ * 8 - free_bits_ + rest_of_unit_);
    }

    // Microsoft's rule: a whole unit of the type, shared by the bit-fields that follow while their types have the same
    // size and they fit. A width of zero only counts after another bit-field.
    void place_ms_bits(const Field& f, SizeAlign type) {
        const uint64_t width = f.bit_width, unit = type.size * 8;
        if (width > unit) return place_wide_bits(width, type);
        uint64_t align = unit;
        if (unit_ != unit || free_bits_ < width) {
            if (!unit_ && !width) align = 8;
            free_bits_ = 0;
            unit_ = 0;
        }
        if (r_.pack && width) align = std::min<uint64_t>(align, r_.pack * 8);
        if (is_union_) align = 8;
        uint64_t at = is_union_ ? 0 : data_ * 8 - free_bits_;
        if (!width || width > free_bits_) {
            at = round_up(at, align);
            free_bits_ = 0;
        }
        place_bits_at(at, width, type);
        if (is_union_) {
            data_ = std::max<uint64_t>(data_, width ? type.size : 1);
        } else if (width) {
            if (!free_bits_) {
                data_ = at / 8 + type.size;
                free_bits_ = unit;
            }
            free_bits_ -= width;
            unit_ = unit;
        } else {
            data_ = at / 8;
            unit_ = 0;
        }
        size_ = std::max(size_, data_);
        raise(align / 8);
    }

    Records& all_;
    const AbiFacts& facts_;
    const Record& r_;
    const RecordTraits& traits_;
    ClassLayout out_;
    bool is_union_ = false;
    uint64_t data_ = 0;         // dsize(C): where the next thing that is not empty goes
    uint64_t size_ = 0;         // sizeof(C) so far: may be more than data_ because of empty classes
    uint64_t padded_ = 0;       // the end of the last field with its tail padding
    uint64_t free_bits_ = 0;    // still unused before data_, after a bit-field
    uint64_t rest_of_unit_ = 0; // GCC: bits after the last bit-field that belong to its unit
    bool after_padding_ = false; // GCC: the last bit-field was wider than its type, and `rest_of_unit_` is skipped already
    uint64_t end_ = 0;          // the end of the base or field that reaches furthest, see place_at
    uint64_t align_without_bits_ = 1; // the alignment without what bit-fields ask for
    uint64_t unit_ = 0;         // Microsoft bit-fields: the bits of the unit in use
    Empties empties_;
    std::list<Subobject> subobjects_;
    std::map<const Record*, Subobject*> virtuals_;
    std::set<const Record*> indirect_primaries_; // virtual bases that are the primary base of some base
    std::set<const Record*> placed_;
};
} // namespace

Result<ClassLayout> itanium_layout(Records& all, const Record& record) {
    // No rule we know gives the places that GCC gives these there.
    if (record.packed && all.facts().bitfields == BitFields::MicrosoftByGcc) {
        bool after_bits = false;
        for (const Field& f : record.fields) {
            if (f.is_bitfield && f.bit_width > all.size_of(f.type)->size * 8)
                return unsupported("a bit-field wider than its type in a packed class, by GCC for Windows");
            if (after_bits && all.asked_align(f.align))
                return unsupported("a field with alignas after a bit-field in a packed class, by GCC for Windows");
            after_bits |= f.is_bitfield;
        }
    }
    // Apple's Clang leaves such bits out of the layout and not out of its code, which then writes the bit-fields that
    // follow behind their place, even behind the object.
    const auto nameless = [&all](const Record& part) {
        bool bits = false;
        for (const Field& f : part.fields) bits |= f.is_bitfield && f.bit_width;
        return bits && all.layout(part)->no_data;
    };
    bool affected = false;
    for (const Base& b : record.bases) affected |= nameless(*b.record);
    for (const Field& f : record.fields)
        if (const Record* part = all.overlapping_class(f)) affected |= nameless(*part);
    if (affected) return unsupported("a base with only unnamed bit-fields, by Apple's Clang");
    return Builder(all, record).build();
}

} // namespace linkrule
