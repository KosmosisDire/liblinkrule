// Type info: what typeid, dynamic_cast and catch read. Itanium 2.9.5, and Microsoft's descriptors as cl writes them. Places
// come from the layouts and tables, names from name_of(); here is only what the objects consist of.
#include <algorithm>

#include "evidence.hpp"
#include "names.hpp"
#include "vtables.hpp"

namespace linkrule {

namespace {
class Builder {
public:
    explicit Builder(Records& all) : c_(all), abi_(all.abi()) {}

    Result<TypeInfo> build(QualType type) {
        SpecialSymbol self = symbol_of(type);
        const Result<std::string> name = name_of(c_.records, self); // says no to what has no type info
        if (!name) return name.error();
        self.type = typeid_type(abi_, type, c_.made_types());
        const Files files = files_with(abi_, self.type);
        if (files == Files::Unknown)
            return unsupported("the type info of a class in a template that may be explicitly specialized; mark the function inline if it is not");
        only_here_ = files == Files::One;
        if (abi_.facts.cxx_abi == CxxAbi::Microsoft) microsoft(self);
        else itanium(self, *name);
        if (c_.failed) return c_.error;
        out_.owned = c_.made();
        return out_;
    }

private:
    TableContext c_;
    const Abi& abi_;
    TypeInfo out_;
    bool only_here_ = false; // no other file can have this type

    static SpecialSymbol symbol_of(QualType type, SpecialKind kind = SpecialKind::TypeInfo) {
        SpecialSymbol s;
        s.kind = kind;
        s.type = type;
        return s;
    }
    static SpecialSymbol symbol_of(const Record& r, SpecialKind kind) {
        SpecialSymbol s;
        s.kind = kind;
        s.record = &r;
        return s;
    }
    SpecialSymbol type_symbol(const Record& r) { return symbol_of(c_.type_of(r)); }

    static TypeInfoObject object(const SpecialSymbol& symbol, Linking linking) {
        TypeInfoObject o;
        o.symbol = symbol;
        o.linking = linking;
        return o;
    }
    static void add(TypeInfoObject& o, TypeInfoField::Kind kind, TypeInfoField::Form form, unsigned size, int64_t value, const SpecialSymbol& symbol) {
        const unsigned end = o.fields.empty() ? 0 : o.fields.back().offset + o.fields.back().size;
        o.fields.push_back(TypeInfoField{kind, form, static_cast<unsigned>(round_up(end, size)), size, value, symbol});
    }
    static void number(TypeInfoObject& o, TypeInfoField::Kind kind, unsigned size, int64_t value) {
        add(o, kind, TypeInfoField::Number, size, value, SpecialSymbol());
    }
    void address(TypeInfoObject& o, TypeInfoField::Kind kind, const SpecialSymbol& to, int64_t value = 0) {
        add(o, kind, TypeInfoField::Address, static_cast<unsigned>(c_.pointer()), value, to);
    }
    static void relative(TypeInfoObject& o, TypeInfoField::Kind kind, const SpecialSymbol& to) { add(o, kind, TypeInfoField::ImageRelative, 4, 0, to); }

    // ---- Itanium ----

    void itanium(const SpecialSymbol& self, const std::string& symbol) {
        const Type& t = *self.type.type;
        TypeInfoObject info = object(self, Linking::Shared);
        const char* of = "__fundamental_type_info"; // also of _Complex, _Atomic and vectors
        SpecialSymbol name = self;
        name.kind = SpecialKind::TypeInfoName;
        address(info, TypeInfoField::Vtable, SpecialSymbol(), 2 * c_.pointer()); // of which class comes out below
        address(info, TypeInfoField::Name, name);
        bool incomplete = false;
        if (t.kind == TypeKind::Array) of = "__array_type_info";
        else if (t.kind == TypeKind::FunctionProto) of = "__function_type_info";
        else if (t.kind == TypeKind::Enum) of = "__enum_type_info";
        else if (t.kind == TypeKind::Record) {
            incomplete = !t.record->complete;
            of = bases(*t.record, info);
            if (incomplete && t.record->is_template && abi_.facts.incomplete_specializations_unclear)
                c_.fail(unsupported("the type info of a template specialization that is not complete, which GCC shares or not, depending on its version"));
        } else if (t.kind == TypeKind::Pointer || t.kind == TypeKind::MemberPointer) {
            incomplete = pointer(t, info);
            of = t.kind == TypeKind::Pointer ? "__pointer_type_info" : "__pointer_to_member_type_info";
        }
        info.fields[0].symbol = symbol_of(c_.runtime_class("__cxxabiv1", of), SpecialKind::Vtable);

        TypeInfoObject text = object(name, Linking::Shared);
        if (in_runtime(t)) info.linking = text.linking = Linking::Runtime;
        else if (only_here_) info.linking = text.linking = Linking::Internal;
        else if (incomplete) {
            info.linking = Linking::Internal;
            if (!abi_.facts.incomplete_names_are_shared) text.linking = Linking::Internal;
        }
        if (only_here_ && abi_.facts.type_info_marks_internal) text.text = "*";
        text.text += symbol.substr(abi_.facts.underscore_prefix ? 5 : 4); // behind _ZTI

        if (abi_.facts.type_info_marks_shared && info.linking == Linking::Shared) info.fields[1].value = INT64_MIN;
        out_.objects = {info, text};
    }

    static bool in_runtime(const Type& t) {
        if (t.kind <= TypeKind::LastScalar) return true;
        return t.kind == TypeKind::Pointer && t.element.type->kind <= TypeKind::LastScalar && !(t.element.quals & ~QualConst);
    }

    const char* bases(const Record& r, TypeInfoObject& o) {
        if (!r.complete || r.bases.empty()) return "__class_type_info";
        const ClassLayout& layout = c_.layout(r);
        const Base& first = r.bases[0];
        if (r.bases.size() == 1 && !first.is_virtual && first.access == Access::Public && !layout.base_offsets[0]) {
            address(o, TypeInfoField::BaseType, type_symbol(*first.record));
            return "__si_class_type_info";
        }
        std::set<const Record*> ordinary, shared;
        number(o, TypeInfoField::Flags, 4, repeats(r, ordinary, shared));
        number(o, TypeInfoField::BaseCount, 4, static_cast<int64_t>(r.bases.size()));
        for (size_t i = 0; i < r.bases.size(); ++i) {
            const Base& b = r.bases[i];
            const int64_t at = b.is_virtual ? vbase_offset_place(c_, r, *b.record) : static_cast<int64_t>(layout.base_offsets[i]);
            address(o, TypeInfoField::BaseType, type_symbol(*b.record));
            number(o, TypeInfoField::BaseOffset, 8, at * 256 + b.is_virtual + 2 * (b.access == Access::Public));
        }
        return "__vmi_class_type_info";
    }
    unsigned repeats(const Record& r, std::set<const Record*>& ordinary, std::set<const Record*>& shared) const {
        unsigned flags = 0;
        for (const Base& b : r.bases) {
            bool again = false;
            if (b.is_virtual) {
                again = !shared.insert(b.record).second;
                flags |= (again ? 2 : 0) | (ordinary.count(b.record) ? 1 : 0);
            } else {
                flags |= !ordinary.insert(b.record).second || shared.count(b.record) ? 1 : 0;
            }
            if (!again || !abi_.facts.type_info_sees_shared_once) flags |= repeats(*b.record, ordinary, shared);
        }
        return flags;
    }

    // True if something about it is incomplete.
    bool pointer(const Type& t, TypeInfoObject& o) {
        const QualType to = typeid_type(abi_, t.element, c_.made_types());
        QualType inner = t.element;
        unsigned quals = inner.quals;
        for (; inner.type->kind == TypeKind::Array; quals |= inner.quals) inner = inner.type->element;
        SpecialSymbol pointee = symbol_of(to);
        int64_t flags = (quals & QualConst ? 1 : 0) | (quals & QualVolatile ? 2 : 0) | (quals & QualRestrict ? 4 : 0);
        if (to.type->kind == TypeKind::FunctionProto) {
            FunctionType plain = *to.type->function;
            const bool forgets = t.member_of && abi_.facts.type_info_forgets_method_quals;
            if (plain.is_noexcept && abi_.facts.noexcept_in_names && !forgets) flags |= 64;
            plain.is_noexcept = false;
            if (forgets) {
                plain.this_quals = QualNone;
                plain.ref_qual = RefQual::None;
            }
            pointee = symbol_of(c_.function_type(plain));
        }
        if (is_incomplete(to)) flags |= 8;
        if (t.member_of && !t.member_of->complete) flags |= 16;
        number(o, TypeInfoField::Flags, 4, flags);
        address(o, TypeInfoField::Pointee, pointee);
        if (t.member_of) address(o, TypeInfoField::MemberOf, type_symbol(*t.member_of));
        return (flags & 24) != 0;
    }
    // Whether type info calls a pointer to it one to something incomplete.
    bool is_incomplete(QualType t) const {
        const bool strict = abi_.facts.incomplete_like_the_language;
        switch (t.type->kind) {
        case TypeKind::Record: return !t.type->record->complete;
        case TypeKind::Pointer: return is_incomplete(t.type->element);
        case TypeKind::Array: return strict && (t.type->unsized || is_incomplete(t.type->element));
        case TypeKind::MemberPointer:
            if (strict && t.type->element.type->kind == TypeKind::FunctionProto) return false;
            return !t.type->member_of->complete || is_incomplete(t.type->element);
        default: return false;
        }
    }

    // ---- Microsoft ----

    void microsoft(const SpecialSymbol& self) {
        const Linking linking = only_here_ ? Linking::Internal : Linking::Shared;
        TypeInfoObject info = object(self, linking);
        address(info, TypeInfoField::Vtable, symbol_of(c_.runtime_class("", "type_info"), SpecialKind::Vtable));
        number(info, TypeInfoField::Spare, 8, 0);
        const Result<std::string> name = microsoft_name(c_.records, {NamePiece(NamePiece::TypeResult, self.type)});
        if (!name) return c_.fail(name.error());
        info.text = "." + *name;
        if (abi_.facts.type_info_hashes_names && info.text.size() > abi_.facts.longest_name) info.text = "." + microsoft_hash(*name);
        out_.objects.push_back(info);
        if (self.type.type->kind != TypeKind::Record) return;
        const Record& r = *self.type.type->record;
        if (!r.complete || r.tag == Tag::Union) return;

        const Subobjects all(r);
        std::map<const Record*, unsigned> times;
        unsigned flags = 0;
        for (const Subobjects::Node& n : all.nodes) {
            if (++times[n.record] > 1) flags |= 4;
            if (n.bases.size() > 1) flags |= 1;
        }
        if (flags & 1 && has_virtual_bases(r)) flags |= 2;
        std::vector<TypeInfoObject> descriptors;
        TypeInfoObject array = object(symbol_of(r, SpecialKind::BaseArray), linking);
        describe(PlacedSubobjects(c_, r, 0, r, abi_.facts.type_info_has_unmoved_bases), times, Way{0, false, false, false, false}, array, descriptors);

        const SpecialSymbol hierarchy_symbol = symbol_of(r, SpecialKind::ClassHierarchy);
        TypeInfoObject hierarchy = object(hierarchy_symbol, linking);
        number(hierarchy, TypeInfoField::Signature, 4, 0);
        number(hierarchy, TypeInfoField::HierarchyFlags, 4, flags);
        number(hierarchy, TypeInfoField::BaseCount, 4, static_cast<int64_t>(array.fields.size()));
        relative(hierarchy, TypeInfoField::Bases, array.symbol);
        out_.objects.push_back(hierarchy);
        out_.objects.push_back(array);
        std::set<std::string> written; // one that comes twice has one symbol
        for (const TypeInfoObject& d : descriptors) {
            const Result<std::string> symbol = name_of(c_.records, d.symbol);
            if (!symbol) return c_.fail(symbol.error());
            if (written.insert(*symbol).second) out_.objects.push_back(d);
        }
        if (!has_virtual_functions(r)) return;
        for (const linkrule::Vtable& t : microsoft_tables(c_, r).vtables) {
            for (const VtableEntry& e : t.entries) {
                if (e.kind != VtableEntry::TypeInfo) continue;
                TypeInfoObject locator = object(e.symbol, linking);
                number(locator, TypeInfoField::Signature, 4, 1);
                number(locator, TypeInfoField::TableOffset, 4, static_cast<int64_t>(t.vptr_offset));
                number(locator, TypeInfoField::VtorDisp, 4, behind_vtordisp(r, t.vptr_offset));
                relative(locator, TypeInfoField::Type, self);
                relative(locator, TypeInfoField::Hierarchy, hierarchy_symbol);
                relative(locator, TypeInfoField::Self, e.symbol);
                out_.objects.push_back(locator);
            }
        }
    }
    // How far a vtable pointer is behind the vtordisp of the virtual base that it is in; 0 without one.
    int64_t behind_vtordisp(const Record& r, uint64_t vptr) {
        const ClassLayout& layout = c_.layout(r);
        for (const Record* v : layout.vtordisps) {
            const uint64_t start = layout.virtual_offset(*v);
            if (vptr >= start && vptr < start + c_.layout(*v).nv_size) return static_cast<int64_t>(vptr - start) + 4;
        }
        return 0;
    }

    // The way from the class to a base.
    struct Way {
        size_t to;
        bool last_closed;     // the last step is not public
        bool is_virtual;      // through a virtual base
        bool closed;          // a step is not public; the way starts again at a virtual base
        bool hidden_by_class; // at some step, the class after it cannot be reached by public steps from the one before
    };
    // Itself and its bases, each before its own and as often as there are ways to it.
    void describe(const PlacedSubobjects& all, const std::map<const Record*, unsigned>& times, const Way& way, TypeInfoObject& array,
                  std::vector<TypeInfoObject>& out) {
        const Subobjects::Node& node = all.nodes[way.to];
        const Record &whole = all.record(0), &r = *node.record;
        const size_t index = out.size();
        const Shift shift = all.shift(0, way.to);
        SpecialSymbol s = symbol_of(r, SpecialKind::BaseDescriptor);
        s.offset = shift.offset;
        if (shift.virtual_base) {
            s.vbptr_offset = c_.layout(whole).vbptr_offset;
            s.vbtable_offset = vbtable_offset(c_, whole, shift.virtual_base);
        }
        const bool hidden = !abi_.facts.hidden_bases_by_class ? way.closed : way.is_virtual ? !reaches(whole, r) : way.hidden_by_class;
        s.attributes = 64 | (node.is_virtual ? 16 : 0) | (times.at(&r) > 1 ? 2 : 0) | (hidden ? 9 : 0) | (way.last_closed ? 4 : 0);
        out.push_back(object(s, files_with(abi_, c_.type_of(r)) == Files::Many ? Linking::Shared : Linking::Internal));
        for (size_t i = 0; i < r.bases.size(); ++i) {
            const Base& b = r.bases[i];
            const bool closed = b.access != Access::Public;
            describe(all, times, Way{node.bases[i], closed, way.is_virtual || b.is_virtual, closed || (way.closed && !b.is_virtual),
                                     way.hidden_by_class || !reaches(r, *b.record)}, array, out);
        }
        TypeInfoObject& d = out[index];
        relative(d, TypeInfoField::Type, type_symbol(r));
        number(d, TypeInfoField::ContainedBases, 4, static_cast<int64_t>(out.size() - index - 1));
        number(d, TypeInfoField::OffsetInBase, 4, s.offset);
        number(d, TypeInfoField::VbptrOffset, 4, s.vbptr_offset);
        number(d, TypeInfoField::VbtableOffset, 4, s.vbtable_offset);
        number(d, TypeInfoField::Attributes, 4, s.attributes);
        relative(d, TypeInfoField::Hierarchy, symbol_of(r, SpecialKind::ClassHierarchy));
        if (way.to) return;
        for (const TypeInfoObject& one : out) relative(array, TypeInfoField::Descriptor, one.symbol);
    }

    static bool reaches(const Record& from, const Record& to) {
        if (&from == &to) return true;
        for (const Base& b : from.bases)
            if (b.access == Access::Public && reaches(*b.record, to)) return true;
        return false;
    }
};
} // namespace

Result<TypeInfo> type_info_of(const Session& session, QualType type) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::TypeInfo)) return unverified(abi.target, Question::TypeInfo);
    if (abi.facts.pointer_size != 8) return unsupported("type info on a target that is not 64-bit");
    if (!type.type) return invalid("a type is missing");
    return Builder(session.records()).build(type);
}

} // namespace linkrule
