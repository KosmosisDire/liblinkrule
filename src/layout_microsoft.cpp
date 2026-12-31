// Class layout as Microsoft's compiler does it. There is no specification: every rule here is observed behaviour, checked
// by verify/records.cpp. Clang's reimplementation (RecordLayoutBuilder.cpp) describes the same rules.
#include "empties.hpp"
#include "overriders.hpp"

namespace linkrule {

namespace {

const uint64_t kVtordispSize = 4;

class Builder {
public:
    Builder(Records& all, const Record& r)
        : all_(all), facts_(all.facts()), pointer_(all.facts().pointer_size), r_(r), traits_(*all.traits(r)),
          empties_(all, r) {}

    ClassLayout build() {
        is_union_ = r_.tag == Tag::Union;
        // A pack value larger than a pointer is ignored.
        if (r_.pack && r_.pack <= pointer_) pack_ = r_.pack;
        if (r_.packed) pack_ = 1;
        pointer_align_ = capped(pointer_);
        out_.required_align = pointer_ == 8 ? 1 : 0; // on 32 bits the size after virtual bases is not rounded up
        out_.no_data = !traits_.dynamic;
        out_.largest_empty = empties_.largest();
        out_.base_offsets.resize(r_.bases.size());

        place_nonvirtual_bases();
        bases_end_ = size_;
        for (const Field& f : r_.fields) compares_ |= all_.overlapping_class(f) != nullptr;
        if (facts_.msvc_overlapping_fields) remember_bases();
        // Newer versions of Microsoft's compiler take bit-fields of the bases, also of virtual ones, for its own.
        if (facts_.msvc_overlapping_fields && !facts_.overlapping_fields_take_room && compares_)
            for (const Base& b : r_.bases) any_bits_ |= has_bitfield(*b.record);
        for (const Field& f : r_.fields) place(f);
        insert_vbptr();
        insert_vfptr();
        if (own_vfptr_ || (has_vbptr_ && !shares_vbptr_)) out_.align = std::max(out_.align, pointer_align_);
        size_ = round_up(size_, capped(out_.align));
        // A base without bases of its own that holds nothing but one byte of empty [[msvc::no_unique_address]] fields takes
        // no room.
        if (facts_.msvc_overlapping_fields && compares_ && !any_bits_ && out_.no_data && r_.bases.empty() &&
            size_ == 1) {
            size_ = 0;
            out_.one_overlapping_byte = true;
        }
        out_.nv_size = size_;
        out_.required_align = std::max<uint64_t>(out_.required_align, r_.align);
        place_virtual_bases();
        finish();
        if (facts_.empty_base_stays_inside) move_bases_inside();
        return out_;
    }

    bool erratic() const { return erratic_; }

private:
    const ClassLayout& layout(const Record& r) const { return *all_.layout(r); }
    uint64_t capped(uint64_t align) const { return pack_ ? std::min(align, pack_) : align; }
    static bool has_vfptr(const ClassLayout& l) { return l.vptr_offset >= 0; }

    // [[msvc::no_unique_address]] only does something for empty classes. Clang does not count one that has fields, or that
    // it does not call empty because its bases have some.
    bool gives_way(const Record& r, const ClassLayout& l, const RecordTraits& t) const {
        if (!l.no_data || !facts_.overlapping_class_fields_have_size) return l.no_data;
        return r.fields.empty() && (t.empty || r.tag == Tag::Union);
    }

    // ---- Bases

    // Takes a base's demands into account; returns the alignment it is placed with.
    uint64_t adopt(const ClassLayout& base) {
        const uint64_t align = capped(base.align);
        out_.ends_with_empty = base.ends_with_empty;
        out_.align = std::max(out_.align, align);
        out_.required_align = std::max(out_.required_align, base.required_align);
        return std::max(align, base.required_align);
    }

    void place_nonvirtual_base(size_t index, const ClassLayout*& previous) {
        const ClassLayout& base = layout(*r_.bases[index].record);
        // Two empty classes may not touch.
        if (previous && previous->ends_with_empty && base.leads_with_empty && !r_.empty_bases) ++size_;
        const uint64_t align = adopt(base);
        const bool at_start = !base.nv_size || (facts_.declared_empty_bases_start_at_zero && all_.traits(*r_.bases[index].record)->empty);
        if (r_.empty_bases && base.no_data && at_start) {
            out_.base_offsets[index] = 0;
        } else {
            size_ = round_up(size_, align);
            out_.base_offsets[index] = size_;
        }
        size_ += previous && base.one_overlapping_byte && !r_.empty_bases ? 1 : base.nv_size;
        data_ = size_;
        previous = &base;
    }

    // Bases with a vtable pointer that can be shared come first; the first of them is the primary base.
    void place_nonvirtual_bases() {
        const ClassLayout* previous = nullptr;
        size_t vbptr_owner = 0;
        bool polymorphic_base = false;
        for (size_t i = 0; i < r_.bases.size(); ++i) {
            const Base& b = r_.bases[i];
            const ClassLayout& base = layout(*b.record);
            out_.no_data &= base.no_data;
            polymorphic_base |= all_.traits(*b.record)->polymorphic;
            if (b.is_virtual) {
                has_vbptr_ = true;
                continue;
            }
            if (!shares_vbptr_ && base.vbptr_offset >= 0) {
                shares_vbptr_ = has_vbptr_ = true;
                vbptr_owner = i;
            }
            if (!has_vfptr(base)) continue;
            if (!out_.primary_base) {
                out_.primary_base = b.record;
                out_.leads_with_empty = base.leads_with_empty;
            }
            place_nonvirtual_base(i, previous);
        }
        // A class that inherits virtual functions only from virtual bases gets a table of its own once it adds one.
        if (traits_.polymorphic && !polymorphic_base) own_vfptr_ = true;
        else if (traits_.polymorphic && !out_.primary_base) own_vfptr_ = adds_virtual_function();

        bool first = !out_.primary_base;
        uint64_t vbptr = 0;
        for (size_t i = 0; i < r_.bases.size(); ++i) {
            if (r_.bases[i].is_virtual) continue;
            const ClassLayout& base = layout(*r_.bases[i].record);
            if (!has_vfptr(base)) {
                if (first) out_.leads_with_empty = base.leads_with_empty;
                first = false;
                place_nonvirtual_base(i, previous);
            }
            const uint64_t end = out_.base_offsets[i] + (base.one_overlapping_byte ? 1 : base.nv_size);
            // The last one as declared, or as placed: a base with a vtable pointer goes first.
            vbptr = r_.empty_bases && facts_.declared_empty_bases_move_vbptr ? std::max(vbptr, end) : end;
        }
        if (shares_vbptr_) vbptr = out_.base_offsets[vbptr_owner] + layout(*r_.bases[vbptr_owner].record).vbptr_offset;
        if (has_vbptr_) out_.vbptr_offset = static_cast<int64_t>(vbptr);
    }

    // An empty base at the very end moves back by one byte, unless an empty class inside it, itself aside, is anywhere else
    // in the object, too, also in a virtual base of another base.
    void move_bases_inside() {
        const std::vector<uint64_t> before = out_.base_offsets;
        std::vector<const Record*> virtuals;
        collect_virtual_bases(r_, virtuals);
        for (size_t i = 0; i < r_.bases.size(); ++i) {
            if (r_.bases[i].is_virtual || !out_.base_offsets[i] || out_.base_offsets[i] != out_.nv_size) continue;
            std::set<const Record*> inside, elsewhere;
            collect_empties(*r_.bases[i].record, true, inside);
            inside.erase(r_.bases[i].record);
            for (size_t j = 0; j < r_.bases.size(); ++j)
                if (j != i) collect_empties(*r_.bases[j].record, true, elsewhere);
            for (const Record* v : virtuals) collect_empties(*v, true, elsewhere);
            for (const Field& f : r_.fields)
                if (f.type.type->kind == TypeKind::Record) collect_empties(*f.type.type->record, true, elsewhere);
            if (meet(inside, elsewhere)) continue;
            --out_.base_offsets[i];
            out_.unmoved_base_offsets = before;
        }
    }

    bool adds_virtual_function() const {
        for (const Function* m : r_.methods) {
            std::vector<std::pair<const Record*, const Function*>> overridden;
            if (m->is_virtual) find_overridden(r_, *m, overridden);
            if (m->is_virtual && overridden.empty()) return true;
        }
        return false;
    }

    // Both pointers are put in after the fields have been placed, and move what follows by a multiple of the alignment.
    void insert_vbptr() {
        if (!has_vbptr_ || shares_vbptr_) return;
        const uint64_t site = static_cast<uint64_t>(out_.vbptr_offset);
        const uint64_t at = round_up(site, pointer_align_);
        const uint64_t shift = round_up(at + pointer_ - site, std::max(out_.required_align, out_.align));
        out_.vbptr_offset = static_cast<int64_t>(at);
        size_ += shift;
        // An empty field may lie before it, on top of a base. Clang moves that one, too.
        for (uint64_t& f : out_.field_bit_offsets)
            if (!facts_.msvc_overlapping_fields || f >= site * 8) f += shift * 8;
        for (size_t i = 0; i < r_.bases.size(); ++i)
            if (!r_.bases[i].is_virtual && out_.base_offsets[i] >= site) out_.base_offsets[i] += shift;
    }

    void insert_vfptr() {
        if (out_.primary_base) out_.vptr_offset = 0;
        if (!own_vfptr_) return;
        out_.vptr_offset = 0;
        const uint64_t shift = round_up(pointer_, std::max(out_.required_align, out_.align));
        if (has_vbptr_) out_.vbptr_offset += static_cast<int64_t>(shift);
        size_ += shift;
        for (uint64_t& f : out_.field_bit_offsets) f += shift * 8;
        for (uint64_t& b : out_.base_offsets) b += shift;
    }

    // A vtordisp goes before a virtual base whose virtual functions this class overrides, once a constructor or destructor
    // could let the object escape while it is being built. #pragma vtordisp changes that for the class itself, not for what a base has.
    std::set<const Record*> find_vtordisps(const std::vector<const Record*>& virtual_bases) const {
        std::set<const Record*> result;
        for (const Base& b : r_.bases)
            result.insert(layout(*b.record).vtordisps.begin(), layout(*b.record).vtordisps.end());
        if (r_.vtordisps == Vtordisps::All)
            for (const Record* v : virtual_bases)
                if (has_vfptr(layout(*v))) result.insert(v);
        if (r_.vtordisps == Vtordisps::None || !has_written_structor()) return result;

        std::set<const Record*> overridden;
        for (const Function* m : r_.methods)
            if (m->is_virtual && !m->is_pure && m->kind != FunctionKind::Destructor) find_origins(r_, *m, overridden);
        for (const Record* v : virtual_bases)
            if (is_or_contains(*v, overridden)) result.insert(v);
        return result;
    }

    bool has_written_structor() const {
        const auto declared = [](Special s) { return s != Special::Implicit; };
        const bool constructor =
            declared(r_.default_ctor) || declared(r_.copy_ctor) || declared(r_.move_ctor) || r_.has_other_ctors ||
            !r_.more_copy_ctors.empty();
        if (!facts_.vtordisp_ignores_defaulted) return constructor || declared(r_.dtor);
        // A defaulted default constructor even cancels the other constructors.
        return (constructor && r_.default_ctor != Special::Defaulted) ||
               (declared(r_.dtor) && r_.dtor != Special::Defaulted);
    }

    static bool is_or_contains(const Record& r, const std::set<const Record*>& classes) {
        if (classes.count(&r)) return true;
        for (const Base& b : r.bases)
            if (!b.is_virtual && is_or_contains(*b.record, classes)) return true;
        return false;
    }

    void place_virtual_bases() {
        if (!has_vbptr_) return;
        std::vector<const Record*> bases;
        collect_virtual_bases(r_, bases);
        for (const Record* v : bases) out_.required_align = std::max(out_.required_align, layout(*v).required_align);
        const uint64_t gap_align = std::max(capped(kVtordispSize), out_.required_align);
        out_.vtordisps = find_vtordisps(bases);
        const ClassLayout* previous = nullptr;
        for (const Record* v : bases) {
            const ClassLayout& base = layout(*v);
            const bool vtordisp = out_.vtordisps.count(v) != 0;
            // Between two empty classes there is the same gap as for a vtordisp.
            if (vtordisp || (previous && previous->ends_with_empty && base.leads_with_empty && !r_.empty_bases)) {
                size_ = round_up(size_, gap_align) + kVtordispSize;
                out_.align = std::max(out_.align, gap_align);
            }
            const uint64_t offset = round_up(size_, adopt(base));
            out_.virtual_bases.push_back(RecordLayout::VirtualBase{v, offset});
            size_ = offset + (base.one_overlapping_byte ? 1 : base.nv_size);
            previous = &base;
        }
        for (size_t i = 0; i < r_.bases.size(); ++i)
            if (r_.bases[i].is_virtual) out_.base_offsets[i] = out_.virtual_offset(*r_.bases[i].record);
    }

    // ---- Fields

    // Itself or from a base, not from a field.
    bool has_bitfield(const Record& r) const {
        for (const Field& f : r.fields)
            if (f.is_bitfield && (!f.name.empty() || !facts_.unnamed_bitfields_are_nothing)) return true;
        for (const Base& b : r.bases)
            if (has_bitfield(*b.record)) return true;
        return false;
    }
    // Whether a base has an empty overlapping field, itself or from a base. Or only a virtual one with a vtable pointer.
    bool has_overlapping_base() const {
        for (const Base& b : r_.bases)
            if (has_empty_overlapping_field(*b.record)) return true;
        return false;
    }
    bool has_overlapping_virtual_base() const {
        std::vector<const Record*> virtuals;
        collect_virtual_bases(r_, virtuals);
        for (const Record* v : virtuals)
            if (has_vfptr(layout(*v)) && has_empty_overlapping_field(*v)) return true;
        return false;
    }
    bool has_empty_overlapping_field(const Record& r) const {
        for (const Field& f : r.fields)
            if (empties_.is_overlapping_empty(f)) return true;
        for (const Base& b : r.bases)
            if (has_empty_overlapping_field(*b.record)) return true;
        return false;
    }

    // Of an array of arrays each one that is empty counts as one.
    SizeAlign size_in_union(QualType type) {
        if (type.type->kind != TypeKind::Array) return *all_.size_of(type);
        const SizeAlign element = size_in_union(type.type->element);
        return SizeAlign{element.size * std::max<uint64_t>(type.type->count, 1), element.align};
    }

    void place(const Field& f) {
        const bool aside = empties_.is_overlapping_empty(f);
        if (facts_.msvc_overlapping_fields && !aside) {
            // On top of the bases, also of two empty ones: every version. On top of other fields: the newer ones.
            const bool misled = after_aside_ && ((out_.field_bit_offsets.size() > 1 && has_overlapping_base()) ||
                                                 has_overlapping_virtual_base());
            erratic_ |= (after_aside_ && bases_end_) || ((collided_ || misled) && !facts_.overlapping_fields_take_room);
        }
        after_aside_ |= aside;
        const SizeAlign type = is_union_ && facts_.empty_arrays_fill_unions ? size_in_union(f.type) : *all_.size_of(f.type);
        const Record* record = record_of(f.type);
        out_.no_data &= f.is_bitfield ? !f.bit_width : empties_.is_overlapping_empty(f);
        uint64_t align = type.align;
        if (f.is_bitfield) {
            align = capped(align);
            return f.bit_width ? place_bits(f, type.size, align) : place_zero_bits(type.size, align);
        }
        uint64_t required = f.align;
        QualType element = f.type;
        while (element.type->kind == TypeKind::Array) element = element.type->element;
        // __m128 and its siblings are declared with __declspec(align).
        if (element.type->kind == TypeKind::Vector) {
            if (element.type == f.type.type || !facts_.vector_arrays_lose_alignment) required = std::max(required, type.align);
            if (!facts_.gnu_vectors) out_.ends_with_empty = false; // there they are unions, so this is as for a class
        }
        if (record) {
            out_.ends_with_empty = layout(*record).ends_with_empty;
            required = std::max(required, layout(*record).required_align);
        }
        align = std::max(capped(align), required);
        const uint64_t natural = std::max(capped(type.align), record ? layout(*record).required_align : 1);
        after_bits_ = false;
        if (facts_.msvc_overlapping_fields && !is_union_) {
            if (!place_msvc(f, type.size, align, natural)) return;
        } else {
            const bool overlapping_empty =
                empties_.is_overlapping_empty(f) && gives_way(*record, layout(*record), *all_.traits(*record));
            uint64_t offset = is_union_ || overlapping_empty ? 0 : round_up(data_, align);
            if (!is_union_)
                offset = empties_.find_place(f.type, offset, [&](uint64_t at) {
                    // Without bases it goes to the next offset, even where that is inside another field.
                    return !at && data_ && !r_.bases.empty() ? round_up(data_, align) : at + align;
                }, all_.overlaps(f));
            out_.field_bit_offsets.push_back(offset * 8);
            if (!overlapping_empty) data_ = std::max(data_, offset + type.size);
            size_ = std::max(size_, offset + type.size);
        }
        out_.required_align = std::max(out_.required_align, required);
        out_.align = std::max(out_.align, align);
    }

    // A virtual base has no place yet and counts as if everything in it were at the start.
    void remember_bases() {
        std::vector<const Record*> virtuals;
        std::set<const Record*> at_start;
        if (facts_.overlapping_fields_see_inside) collect_virtual_bases(r_, virtuals);
        for (const Record* v : virtuals) collect_empties(*v, true, at_start);
        empties_.remember(at_start, 0);
        seen_ = at_start;
        for (size_t i = 0; i < r_.bases.size(); ++i) {
            const Record& base = *r_.bases[i].record;
            const bool inside = facts_.overlapping_fields_see_inside;
            // What starts where the bases end is not in the way of a field that goes there.
            if (!(r_.bases[i].is_virtual && inside))
                empties_.remember(base, out_.base_offsets[i], std::max<uint64_t>(bases_end_, 1), inside);
            collect_overlapping(base, bases_of_fields_);
            if (facts_.overlapping_fields_see_inside) collect_empties(base, true, seen_);
            else if (layout(base).no_data) seen_.insert(&base);
        }
    }

    // The empty classes a class consists of. The compiler does not look into arrays.
    void collect_empties(const Record& r, bool with_fields, std::set<const Record*>& out) const {
        if (layout(r).no_data) out.insert(&r);
        for (const Base& b : r.bases)
            if (!b.is_virtual) collect_empties(*b.record, with_fields, out);
        if (!with_fields) return;
        for (const Field& f : r.fields)
            if (f.type.type->kind == TypeKind::Record) collect_empties(*f.type.type->record, true, out);
    }

    // Those of a class's overlapping fields, and of its bases'.
    void collect_overlapping(const Record& r, std::set<const Record*>& out) const {
        for (const Field& f : r.fields)
            if (empties_.is_overlapping_empty(f)) collect_empties(*f.type.type->record, true, out);
        for (const Base& b : r.bases) collect_overlapping(*b.record, out);
    }

    static bool meet(const std::set<const Record*>& a, const std::set<const Record*>& b) {
        for (const Record* r : a)
            if (b.count(r)) return true;
        return false;
    }

    // How Microsoft's own compiler does it, as observed; nothing of this is documented. An empty
    // [[msvc::no_unique_address]] field goes where the first field is that is no bit-field, or if a class of its type is
    // there, to the end. False if the field has no say in the size and alignment of the class.
    bool place_msvc(const Field& f, uint64_t size, uint64_t align, uint64_t natural) {
        const bool aside = empties_.is_overlapping_empty(f), first = !any_field_;
        const bool moves_next = facts_.overlapping_fields_take_room;
        const uint64_t from = first || !aside ? data_ : start_;
        // The first field that is not empty ignores the empty ones before it.
        uint64_t offset = round_up(!aside && !any_data_ && !moves_next && !first ? std::max(data_, start_) : from, align);
        if (aside && !first) offset = start_;
        const uint64_t wanted = offset;
        if (compares_ && f.type.type->kind == TypeKind::Record) { // it does not look into arrays
            const Record& record = *f.type.type->record;
            std::set<const Record*> inside;
            collect_empties(record, aside || facts_.overlapping_fields_see_inside || !moves_next, inside);
            if (aside && first) {
                offset = empties_.find_place(f.type, offset, [&](uint64_t at) { return at + align; }, true);
            } else if (aside ? meet(inside, seen_) : field_ends_.count(&record) && field_ends_[&record] > offset) {
                offset = round_up(std::max(std::max(size_, data_), offset + 1), align);
            } else if (!aside && !moves_next && meet(inside, bases_of_fields_)) {
                erratic_ = true;
            }
            if (layout(record).no_data) {
                seen_.insert(&record);
                field_ends_[&record] = offset + size;
            }
            if (facts_.overlapping_fields_see_inside) seen_.insert(inside.begin(), inside.end());
            if (aside)
                for (const Base& b : record.bases) collect_empties(*b.record, false, bases_of_fields_);
        }
        out_.field_bit_offsets.push_back(offset * 8);
        const bool moved = offset != wanted, after_bits = any_bits_;
        if (first) start_ = offset;
        any_field_ = true;
        collided_ |= moved;
        if (aside && !first && !moved) {
            if (!moves_next) return false;
            if (any_data_ || after_bits) data_ = round_up(data_, align);
            size_ = round_up(size_, align);
            return true;
        }
        const uint64_t end = offset + size;
        if (!aside) {
            data_ = std::max(std::max(data_, end), moves_next ? round_up(size_, align) : round_up(first_end_, natural));
            const bool covered = !moves_next && !any_data_ && first_end_ && end <= size_;
            any_data_ = true;
            if (covered) return false; // by the empty fields before it, which it shares its place with
        } else if (first) {
            first_end_ = end;
            if (after_bits) data_ = end;
        } else if (after_bits || (moves_next && any_data_)) {
            data_ = std::max(data_, end);
        }
        size_ = std::max(size_, end);
        return true;
    }

    // A whole unit of the type, shared by the bit-fields that follow while their types have the same size and they fit.
    void place_bits(const Field& f, uint64_t unit, uint64_t align) {
        any_bits_ = true;
        if (!is_union_ && after_bits_ && unit_ == unit && f.bit_width <= free_bits_) {
            out_.field_bit_offsets.push_back(size_ * 8 - free_bits_);
            free_bits_ -= f.bit_width;
            return;
        }
        after_bits_ = true;
        unit_ = unit;
        if (is_union_) { // the alignment of the type is ignored
            out_.field_bit_offsets.push_back(0);
            size_ = std::max(size_, unit);
        } else {
            const uint64_t offset = round_up(size_, align);
            erratic_ |= offset < data_; // cl before 19.50: a field over an empty one keeps the padding that its alignment asks for
            out_.field_bit_offsets.push_back(offset * 8);
            size_ = offset + unit;
            out_.align = std::max(out_.align, align);
            free_bits_ = unit * 8 - f.bit_width;
        }
        data_ = size_;
    }

    // Only counts straight after another bit-field.
    void place_zero_bits(uint64_t unit, uint64_t align) {
        // What follows does not go on top of empty fields.
        if (facts_.msvc_overlapping_fields && compares_ && !facts_.unnamed_bitfields_are_nothing) {
            any_bits_ = true;
            data_ = std::max(data_, size_);
        }
        if (!after_bits_) {
            out_.field_bit_offsets.push_back(is_union_ ? 0 : size_ * 8);
            return;
        }
        after_bits_ = false;
        if (is_union_) {
            out_.field_bit_offsets.push_back(0);
            size_ = std::max(size_, unit);
        } else {
            size_ = round_up(size_, align);
            out_.field_bit_offsets.push_back(size_ * 8);
            out_.align = std::max(out_.align, align);
        }
        data_ = size_;
    }

    void finish() {
        if (out_.required_align) {
            out_.align = std::max(out_.align, out_.required_align);
            size_ = round_up(size_, std::max(capped(out_.align), out_.required_align));
        }
        if (!size_) {
            if (!r_.empty_bases || !out_.no_data) {
                out_.ends_with_empty = true;
                out_.leads_with_empty = !out_.one_overlapping_byte;
            }
            size_ = out_.required_align ? out_.align : 1;
        }
        if (r_.empty_bases && facts_.declared_empty_bases_hide_edges) out_.leads_with_empty = out_.ends_with_empty = false;
        out_.size = size_;
        out_.data_size = size_;
        if (facts_.has_overlapping_fields && gives_way(r_, out_, traits_))
            out_.data_size = facts_.msvc_overlapping_fields && out_.nv_size ? size_ : 0;
        out_.nv_align = out_.align;
    }

    Records& all_;
    const AbiFacts& facts_;
    const uint64_t pointer_;
    const Record& r_;
    const RecordTraits& traits_;
    Empties empties_;
    ClassLayout out_;
    bool is_union_ = false;
    uint64_t pack_ = 0; // 0 for none
    uint64_t pointer_align_ = 0;
    uint64_t size_ = 0;
    uint64_t bases_end_ = 0; // of those that are not virtual
    uint64_t start_ = 0;     // where empty [[msvc::no_unique_address]] fields go
    uint64_t first_end_ = 0; // the end of the first field, if it is one of those
    bool collided_ = false;  // two empty fields of one type wanted the same place
    bool after_aside_ = false; // there was an empty [[msvc::no_unique_address]] field
    bool erratic_ = false;   // a field that cl puts on top of others: see microsoft_layout
    // Of the fields so far, for how Microsoft's compiler does it: an empty [[msvc::no_unique_address]] one avoids its type
    // wherever that is, an ordinary one only if a field of its type reaches further than where it would go itself.
    std::set<const Record*> seen_;
    std::map<const Record*, uint64_t> field_ends_;
    std::set<const Record*> bases_of_fields_; // and the classes of the bases' own such fields
    bool compares_ = false;  // a class without such fields is laid out as before there were any
    bool any_field_ = false; // that is no bit-field
    bool any_data_ = false;  // that is neither a bit-field nor empty
    bool any_bits_ = false;
    uint64_t data_ = 0; // the end of what is not a [[msvc::no_unique_address]] empty class
    bool own_vfptr_ = false, has_vbptr_ = false, shares_vbptr_ = false;
    bool after_bits_ = false; // the last field was a bit-field with a width
    uint64_t unit_ = 0, free_bits_ = 0;
};
} // namespace

// An empty class with empty [[msvc::no_unique_address]] fields or, without /permissive, bit-fields of width 0, its own or those of
// an empty base or field.
static bool holds_overlapping(Records& all, const Record& r) {
    if (!all.layout(r)->no_data) return false;
    for (const Field& f : r.fields)
        if (all.overlapping_class(f) || (f.is_bitfield && !all.facts().unnamed_bitfields_are_nothing) ||
            (record_of(f.type) && holds_overlapping(all, *record_of(f.type)))) return true;
    for (const Base& b : r.bases)
        if (holds_overlapping(all, *b.record)) return true;
    return false;
}

// Whether such a class is one of the bases, or the type of one of the fields.
static bool has_overlapping_empty(Records& all, const Record& r) {
    for (const Base& b : r.bases)
        if (holds_overlapping(all, *b.record) || has_overlapping_empty(all, *b.record)) return true;
    for (const Field& f : r.fields)
        if (record_of(f.type) && holds_overlapping(all, *record_of(f.type))) return true;
    return false;
}

static bool is_packed(const Record& r) {
    if (r.packed || (r.pack && r.pack < 8)) return true;
    for (const Base& b : r.bases)
        if (is_packed(*b.record)) return true;
    return false;
}

Result<ClassLayout> microsoft_layout(Records& all, const Record& record) {
    const AbiFacts& facts = all.facts();
    if (facts.msvc_overlapping_fields && !facts.overlapping_fields_take_room &&
        (all.traits(record)->dynamic || is_packed(record)) && has_overlapping_empty(all, record))
        return unsupported("an empty class with [[msvc::no_unique_address]] fields or int : 0, in one with virtual functions, "
                           "virtual bases or #pragma pack, by cl from 19.50 on");
    if (facts.vector_alignment_is_unknown)
        for (const Field& f : record.fields)
            if (f.type.type->kind == TypeKind::Vector)
                return unsupported("a class with a vector, by Clang for Windows before 8: its alignment depends on how the type is written");
    Builder builder(all, record);
    ClassLayout layout = builder.build();
    // Its compiler then puts later fields on top of others, loses the alignment of the class or leaves gaps.
    if (builder.erratic()) return unsupported("fields that the compiler puts in unusual places after empty [[msvc::no_unique_address]] ones");
    return layout;
}

} // namespace linkrule
