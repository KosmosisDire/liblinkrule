// The names of what a compiler makes by itself: tables, type info, guard variables, thunks. Each is a list of pieces for
// symbol_of(); substitutions, back-references, prefixes and long names are the encoders' business.
#include <algorithm>
#include <deque>
#include <set>

#include "evidence.hpp"
#include "names.hpp"
#include "records.hpp"

namespace linkrule {

namespace {
typedef std::vector<NamePiece> Pieces;

// Whether vtables have this destructor, so that a thunk may call it.
bool in_vtable(const Abi& abi, StructorVariant v) {
    if (abi.facts.cxx_abi == CxxAbi::Microsoft) return v == StructorVariant::VectorDeleting;
    return v == StructorVariant::Complete || v == StructorVariant::Deleting;
}

// Why no compiler makes this table of a class that is known in full; nothing if it may.
const char* no_such_table(const Abi& abi, const SpecialSymbol& s) {
    if (!s.record->complete) return nullptr;
    const bool microsoft = abi.facts.cxx_abi == CxxAbi::Microsoft, virtual_bases = has_virtual_bases(*s.record);
    if (s.kind == SpecialKind::Vtable || s.kind == SpecialKind::ObjectLocator) {
        if (!has_virtual_functions(*s.record) && (microsoft || !virtual_bases)) return "a class without virtual functions has no vtable";
    } else if (!virtual_bases) return "a class without virtual bases has no table for them";
    std::set<const Record*> bases;
    collect_bases(*s.record, bases);
    for (const Record* r : s.path)
        if (!bases.count(r)) return "a class in the path is no base of the class";
    if (s.kind == SpecialKind::ConstructionVtable && !s.path.empty()) {
        if (s.path[0] == s.record) return "a construction vtable is for a base, not for the class itself";
        if (!has_virtual_bases(*s.path[0])) return "only a base that has virtual bases needs a construction vtable";
    }
    return nullptr;
}

// Whether something in a base can be overridden, without which no thunk of the class's own functions exists.
bool overrides(const Record& r) {
    if (!r.complete) return true;
    for (const Base& b : r.bases)
        if (has_virtual_functions(*b.record)) return true;
    return false;
}

Error only_in(const char* abi) { return unsupported(std::string("only the ") + abi + " ABI has this symbol"); }

// Whether a variable of this type can keep a temporary alive: it is a reference, has one in it, or is a list whose elements
// are the temporary. A class whose fields are not known may.
bool can_hold_temporary(QualType t);
bool can_hold_temporary(const Record& r) {
    if (!r.complete || r.name == "initializer_list") return true;
    for (const Field& f : r.fields)
        if (can_hold_temporary(f.type)) return true;
    for (const Base& b : r.bases)
        if (b.record && can_hold_temporary(*b.record)) return true;
    return false;
}
bool can_hold_temporary(QualType t) {
    t = element_of(t);
    if (!t.type) return false;
    if (is_reference(t)) return true;
    return t.type->kind == TypeKind::Record && t.type->record && can_hold_temporary(*t.type->record);
}

QualType without_quals(QualType t, std::deque<Type>& made) {
    if (!t.type || t.type->kind != TypeKind::Array) return QualType(t.type);
    Type array = *t.type; // const on an array is const on its elements
    array.element = without_quals(array.element, made);
    made.push_back(array);
    return QualType(&made.back());
}

// ---- Itanium, 5.1.4 ----

std::string number(int64_t n) { return n < 0 ? "n" + std::to_string(0 - static_cast<uint64_t>(n)) : std::to_string(n); }

// <call-offset>: h for a fixed one, v with the place in the vtable of the rest.
std::string call_offset(int64_t offset, int64_t in_vtable) {
    return in_vtable ? "v" + number(offset) + "_" + number(in_vtable) + "_" : "h" + number(offset) + "_";
}

Result<Pieces> itanium_pieces(const Abi& abi, const SpecialSymbol& s) {
    const std::string index = itanium_sequence(s.index) + "_";
    switch (s.kind) {
    case SpecialKind::Vtable:
        if (!s.path.empty()) return invalid("an Itanium class has one vtable for all its bases");
        return Pieces{"TV", NamePiece(NamePiece::RecordName, *s.record)};
    case SpecialKind::Vtt: return Pieces{"TT", NamePiece(NamePiece::RecordName, *s.record)};
    case SpecialKind::ConstructionVtable:
        if (s.path.size() != 1) return invalid("a construction vtable is for one base");
        return Pieces{"TC", NamePiece(NamePiece::RecordName, *s.record), number(s.offset) + "_",
                      NamePiece(NamePiece::ConstructionBase, *s.path[0])};
    case SpecialKind::TypeInfo:
    case SpecialKind::TypeInfoName:
        return Pieces{s.kind == SpecialKind::TypeInfo ? "TI" : "TS", NamePiece(NamePiece::Type, s.type)};
    case SpecialKind::Guard: return Pieces{"GV", NamePiece(NamePiece::VariableName, *s.variable)};
    case SpecialKind::ReferenceTemporary:
        return Pieces{"GR", NamePiece(NamePiece::VariableName, *s.variable), index};
    case SpecialKind::ReferenceTemporaryGuard:
        if (!abi.facts.temporaries_guarded) return unsupported("this compiler has no guard for the temporary of a reference");
        return Pieces{"GV", NamePiece(NamePiece::VariableName, *s.variable), index};
    case SpecialKind::ThreadWrapper: return Pieces{"TW", NamePiece(NamePiece::VariableName, *s.variable)};
    case SpecialKind::ThreadInit: return Pieces{"TH", NamePiece(NamePiece::VariableName, *s.variable)};
    case SpecialKind::Thunk: {
        const bool covariant = s.result_offset || s.result_vbase_offset;
        if (covariant && !covariant_class(s.function->type->result)) return invalid("only a pointer or reference to a class can be adjusted as a result");
        if (!covariant && !s.offset && !s.vcall_offset) return invalid("a thunk that adjusts nothing");
        const std::string this_offset = call_offset(s.offset, s.vcall_offset);
        return Pieces{covariant ? "Tc" + this_offset + call_offset(s.result_offset, s.result_vbase_offset) : "T" + this_offset,
                      NamePiece(NamePiece::Function, *s.function, s.variant)};
    }
    case SpecialKind::VirtualBaseTable:
    case SpecialKind::BaseDescriptor:
    case SpecialKind::BaseArray:
    case SpecialKind::ClassHierarchy:
    case SpecialKind::ObjectLocator:
    case SpecialKind::VirtualCallThunk:
    case SpecialKind::PureVirtual:
    case SpecialKind::DeletedVirtual: break;
    }
    return only_in("Microsoft");
}

// ---- Microsoft ----

std::string number32(int64_t n) { return microsoft_number(static_cast<uint32_t>(n), false); }

} // namespace

std::vector<NamePiece> virtual_call_thunk(const Abi& abi, const Function& f, int64_t slot) {
    const bool by_operator = abi.facts.operators_name_their_thunks && (f.op != Operator::None || f.kind == FunctionKind::Conversion);
    Pieces all;
    if (by_operator) all.push_back(NamePiece(NamePiece::FunctionName, f, StructorVariant::Complete));
    else all = {"?_9", NamePiece(NamePiece::RecordName, *f.scope->record)};
    all.push_back("$B" + number32(slot) + "A");
    all.push_back(NamePiece(NamePiece::Convention, f, StructorVariant::Complete));
    return all;
}

namespace {
// `code` and the class, then `kind` and the path to the base.
Pieces table(const char* code, const char* kind, const SpecialSymbol& s) {
    Pieces all{code, NamePiece(NamePiece::RecordName, *s.record), kind};
    for (const Record* r : s.path) all.push_back(NamePiece(NamePiece::RecordName, *r));
    all.push_back("@");
    return all;
}

class Sharing {
public:
    explicit Sharing(const Abi& abi) : linkage_(abi.facts.guards_follow_linkage) {}

    Files with(QualType t) const { return type(t); }
    Files with(const Record& r) const { return record(r); }
    // Which have the same function, and share the variables in it.
    Files of(const Function& f) const {
        if (f.symbol == Symbol::InEachFile) return Files::One;
        const Files names = linkage_ ? linkage(f) : Files::Many;
        bool of_template = f.is_template;
        for (const Scope* s = f.scope; s; s = s->parent) {
            if (s->kind == ScopeKind::Function) return names; // all members of a class in a function are inline
            if (s->kind == ScopeKind::Record && s->record && s->record->is_template) of_template = true;
        }
        return f.is_inline ? names : std::max(names, of_template ? Files::Unknown : Files::One);
    }

private:
    const bool linkage_;
    mutable std::set<const Function*> open_; // whose types are being looked at: one can be a class in the function

    // Of what the name of something consists of: a class in a function that one file has is in no other, nor is anything in an
    // anonymous namespace. The types of a C function do not count, nor does a result that is only deduced.
    Files linkage(const Function& f) const {
        const Files names = std::max(arguments(f.template_args), scope(f.scope));
        if (f.extern_c || !f.type || !open_.insert(&f).second) return names;
        const Files types = signature(*f.type, !f.deduced_result);
        open_.erase(&f);
        return std::max(names, types);
    }
    Files signature(const FunctionType& f, bool with_result) const {
        Files all = with_result ? type(f.result) : Files::Many;
        for (QualType p : f.params) all = std::max(all, type(p));
        return all;
    }
    // No other file can say that it means the same class or enumeration. One in a class or function is known by its place there.
    static bool nameless(const std::string& name, const Scope* s) { return name.empty() && (!s || (s->kind != ScopeKind::Record && s->kind != ScopeKind::Function)); }
    Files scope(const Scope* s) const {
        Files all = Files::Many;
        for (; s; s = s->parent) {
            if (s->kind == ScopeKind::Function) return s->function ? std::max(all, of(*s->function)) : all;
            if (s->kind == ScopeKind::Namespace && s->name.empty()) return Files::One;
            if (s->kind == ScopeKind::Record && s->record) all = std::max(all, nameless(s->record->name, s->parent) ? Files::One : arguments(s->record->template_args));
        }
        return all;
    }
    Files arguments(const std::vector<TemplateArg>& args) const {
        Files all = Files::Many;
        for (const TemplateArg& a : args) {
            // The type of a value counts where the template says it, and of a null pointer always. Whether that of another
            // `auto` value does was not seen.
            const Files of_type = type(a.type);
            const bool unclear = a.deduced_type && a.kind != TemplateArg::NullPointer && of_type != Files::Many;
            all = std::max(all, unclear ? Files::Unknown : of_type);
            if (a.kind == TemplateArg::FunctionAddress && a.function) all = std::max(all, a.function->symbol == Symbol::InEachFile ? Files::One : linkage(*a.function));
            if (a.kind == TemplateArg::VariableAddress && a.variable) all = std::max(all, a.variable->symbol == Symbol::InEachFile ? Files::One : scope(a.variable->scope));
            if (a.kind == TemplateArg::Template) all = std::max(all, scope(a.scope));
            all = std::max(all, arguments(a.pack));
        }
        return all;
    }
    Files type(QualType t) const {
        if (!t.type) return Files::Many;
        Files all = type(t.type->element);
        if (t.type->record) all = std::max(all, record(*t.type->record));
        if (t.type->member_of) all = std::max(all, record(*t.type->member_of));
        if (const Enum* e = t.type->enumeration) all = std::max(all, nameless(e->name, e->scope) ? Files::One : scope(e->scope));
        if (t.type->function) all = std::max(all, signature(*t.type->function, true));
        return all;
    }
    Files record(const Record& r) const { return nameless(r.name, r.scope) ? Files::One : std::max(arguments(r.template_args), scope(r.scope)); }
};

Result<Pieces> microsoft_guard(const Abi& abi, const Variable& v, unsigned index) {
    if (!v.scope || v.scope->kind != ScopeKind::Function || !v.scope->function)
        return unsupported("only variables in functions have a guard in the Microsoft ABI");
    const NamePiece scope(NamePiece::VariableScope, v);
    if (!v.is_thread_local) return Pieces{NamePiece(NamePiece::SourceName, "$TSS" + std::to_string(index)), scope, "4HA"};
    const Files files = Sharing(abi).of(*v.scope->function);
    if (files == Files::Unknown)
        return unsupported("the guard of a thread_local variable in a template that may be explicitly specialized; mark the function inline if it is not");
    // One bit for each variable of the function; 1 is the block, as in the scope.
    if (files == Files::Many) return Pieces{"?__J", scope, "51"};
    return unsupported("the guard of a thread_local variable that only one source file has");
}

Result<Pieces> microsoft_thunk(const Abi& abi, const SpecialSymbol& s, Function& f, FunctionType& type) {
    f = *s.function;
    type = *f.type;
    // Clang names a thunk like that also where the results are the same.
    const bool covariant = s.adjusted_result.type && (abi.facts.covariant_slots_repeat || !same_type(s.adjusted_result, type.result));
    if (covariant && (!covariant_class(type.result) || !covariant_class(s.adjusted_result)))
        return invalid("only a pointer or reference to a class can be adjusted as a result");
    if (covariant) type.result = s.adjusted_result;
    f.type = &type;
    // For Clang only where the pointer changes.
    const bool converts = covariant && (!abi.facts.covariant_slots_repeat || s.result_offset || s.result_vbase_offset);
    if (converts && abi.facts.covariant_thunks_are_public) f.access = Access::Public;
    const unsigned access = f.access == Access::Public ? 0 : f.access == Access::Protected ? 1 : 2;
    std::string adjusts;
    if (s.vtordisp_offset && s.vbptr_offset >= 0) // from the vbptr, so the last number is added
        adjusts = std::string("$R") + "420"[access] + number32(s.vbptr_offset) + number32(s.vbtable_offset) +
                  number32(s.vtordisp_offset) + number32(s.offset);
    else if (s.vtordisp_offset)
        adjusts = std::string("$") + "420"[access] + number32(s.vtordisp_offset) + number32(-s.offset);
    else if (s.offset) adjusts = "WOG"[access] + number32(-s.offset);
    else if (covariant) adjusts = "QIA"[access];
    else return invalid("a thunk that adjusts nothing");
    return Pieces{NamePiece(NamePiece::FunctionName, f, s.variant), adjusts, NamePiece(NamePiece::FunctionType, f, s.variant)};
}

Result<std::string> microsoft_special(Records& all, const SpecialSymbol& s) {
    const Abi& abi = all.abi();
    Function function;
    FunctionType type;
    Result<Pieces> pieces = only_in("Itanium");
    switch (s.kind) {
    case SpecialKind::Vtable: pieces = table("?_7", "6B", s); break;
    case SpecialKind::VirtualBaseTable: pieces = table("?_8", "7B", s); break;
    case SpecialKind::ObjectLocator: {
        // The hash of a long one is that of the vtable, which is as long.
        const Result<std::string> vtable = symbol_of(all, table("?_7", "6B", s));
        if (vtable && vtable->compare(0, 3, "??@") == 0) return *vtable + "??_R4@";
        pieces = table("?_R4", "6B", s);
        break;
    }
    case SpecialKind::BaseDescriptor:
        pieces = Pieces{"?_R1" + signed_number(s.offset) + signed_number(s.vbptr_offset) + signed_number(s.vbtable_offset) +
                            signed_number(s.attributes),
                        NamePiece(NamePiece::RecordName, *s.record), "8"};
        break;
    case SpecialKind::BaseArray: pieces = Pieces{"?_R2", NamePiece(NamePiece::RecordName, *s.record), "8"}; break;
    case SpecialKind::ClassHierarchy: pieces = Pieces{"?_R3", NamePiece(NamePiece::RecordName, *s.record), "8"}; break;
    case SpecialKind::TypeInfo: pieces = Pieces{"?_R0", NamePiece(NamePiece::TypeResult, s.type), "@8"}; break;
    case SpecialKind::Guard: pieces = microsoft_guard(abi, *s.variable, s.index); break;
    case SpecialKind::ReferenceTemporary:
        if (!s.index) return invalid("the temporaries of a reference are counted from 1 in the Microsoft ABI");
        pieces = Pieces{NamePiece(NamePiece::SourceName, "$RT" + std::to_string(s.index)), *s.variable};
        break;
    case SpecialKind::Thunk: pieces = microsoft_thunk(abi, s, function, type); break;
    case SpecialKind::VirtualCallThunk: pieces = virtual_call_thunk(abi, *s.function, s.offset); break;
    case SpecialKind::Vtt:
    case SpecialKind::ConstructionVtable:
    case SpecialKind::TypeInfoName:
    case SpecialKind::ReferenceTemporaryGuard:
    case SpecialKind::ThreadWrapper:
    case SpecialKind::ThreadInit:
    case SpecialKind::PureVirtual:
    case SpecialKind::DeletedVirtual: break;
    }
    return pieces ? symbol_of(all, *pieces) : Result<std::string>(pieces.error());
}
} // namespace

Files files_with(const Abi& abi, QualType type) { return Sharing(abi).with(type); }
Symbol symbol_of_unwritten(const Abi& abi, const Record& record) { return Sharing(abi).with(record) == Files::One ? Symbol::InEachFile : Symbol::InUsers; }

QualType typeid_type(const Abi& abi, QualType type, std::deque<Type>& made) {
    if (type.type->kind == TypeKind::Array && abi.facts.type_info_keeps_array_quals) return type;
    return without_quals(type, made);
}

Result<std::string> symbol_name(const Session& session, const SpecialSymbol& symbol) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::SpecialNames)) return unverified(abi.target, Question::SpecialNames);
    return name_of(session.records(), symbol);
}

Result<std::string> name_of(Records& all, const SpecialSymbol& symbol) {
    const Abi& abi = all.abi();
    SpecialSymbol s = symbol;
    if ((s.function && s.function->symbol == Symbol::InEachFile) || (s.variable && s.variable->symbol == Symbol::InEachFile)) return only_in_its_file();
    std::deque<Type> made;
    for (const Record* r : s.path)
        if (!r) return invalid("a class is missing");
    switch (s.kind) {
    case SpecialKind::Vtable:
    case SpecialKind::Vtt:
    case SpecialKind::ConstructionVtable:
    case SpecialKind::VirtualBaseTable:
    case SpecialKind::BaseDescriptor:
    case SpecialKind::BaseArray:
    case SpecialKind::ClassHierarchy:
    case SpecialKind::ObjectLocator:
        if (!s.record) return invalid("a class is missing");
        if (s.record->tag == Tag::Union) return invalid("a union has no virtual functions and is no base");
        if (s.kind != SpecialKind::BaseDescriptor && s.kind != SpecialKind::BaseArray && s.kind != SpecialKind::ClassHierarchy)
            if (const char* why = no_such_table(abi, s)) return invalid(why);
        break;
    case SpecialKind::TypeInfo:
    case SpecialKind::TypeInfoName:
        if (!s.type.type) return invalid("a type is missing");
        if (is_reference(s.type))
            return invalid("references have no type info: ask for the type that is referred to");
        if (s.type.type->kind >= TypeKind::Auto) return invalid("only a real type has type info, not a deduced one");
        s.type = typeid_type(abi, s.type, made);
        break;
    case SpecialKind::Guard:
    case SpecialKind::ReferenceTemporary:
    case SpecialKind::ReferenceTemporaryGuard:
    case SpecialKind::ThreadWrapper:
    case SpecialKind::ThreadInit:
        if (!s.variable || s.variable->name.empty()) return invalid("a variable is missing or has no name");
        if ((s.kind == SpecialKind::ThreadWrapper || s.kind == SpecialKind::ThreadInit) &&
            (!s.variable->is_thread_local || (s.variable->scope && s.variable->scope->kind == ScopeKind::Function)))
            return invalid("only a thread_local variable outside of functions has a thread wrapper");
        if ((s.kind == SpecialKind::ThreadWrapper || s.kind == SpecialKind::ThreadInit) && s.variable->no_thread_wrapper)
            return invalid("a variable declared with __thread or the like has no thread wrapper");
        if (s.kind == SpecialKind::ReferenceTemporaryGuard && s.variable->scope && s.variable->scope->kind == ScopeKind::Function)
            return invalid("the guard of a variable in a function is also that of its temporaries");
        if ((s.kind == SpecialKind::ReferenceTemporary || s.kind == SpecialKind::ReferenceTemporaryGuard) && !can_hold_temporary(s.variable->type))
            return invalid("only a reference, or what has one in it, keeps a temporary");
        if (s.kind == SpecialKind::ReferenceTemporary && abi.facts.temporaries_counted_by_file)
            return unsupported("the temporary of a reference, whose number here depends on the whole source file");
        break;
    case SpecialKind::Thunk:
        if (!s.function || !s.function->type) return invalid("a function is missing or has no type");
        if (!s.function->is_virtual || s.function->is_template || !s.function->scope || s.function->scope->kind != ScopeKind::Record ||
            (s.function->kind != FunctionKind::Method && s.function->kind != FunctionKind::Conversion && s.function->kind != FunctionKind::Destructor))
            return invalid("only virtual functions have thunks");
        if (s.unknown) return unsupported("this thunk: cl can leave out a part of the way to a function in a base, and when it does is not known");
        if (s.function->scope->record && !overrides(*s.function->scope->record))
            return invalid("a function that overrides nothing has no thunks");
        if (s.function->kind == FunctionKind::Destructor && !in_vtable(abi, s.variant))
            return invalid(abi.facts.cxx_abi == CxxAbi::Itanium ? "only the complete and the deleting destructor have thunks"
                                                                : "only the vector deleting destructor has thunks");
        break;
    case SpecialKind::VirtualCallThunk:
        if (!s.function || !s.function->type || !s.function->is_virtual || !s.function->scope || !s.function->scope->record ||
            (s.function->kind != FunctionKind::Method && s.function->kind != FunctionKind::Conversion))
            return invalid("only pointers to virtual functions that are no destructors have such a thunk");
        if (s.offset < 0 || s.offset % abi.facts.pointer_size) return invalid("a virtual table has no function there");
        break;
    case SpecialKind::PureVirtual:
    case SpecialKind::DeletedVirtual:
        return with_prefix(abi, abi.facts.cxx_abi == CxxAbi::Microsoft ? "_purecall" : s.kind == SpecialKind::PureVirtual ? "__cxa_pure_virtual" : "__cxa_deleted_virtual");
    }
    if (s.kind == SpecialKind::Guard || s.kind == SpecialKind::ReferenceTemporary || s.kind == SpecialKind::ReferenceTemporaryGuard) {
        const Result<bool> known = check_thread_local(abi, *s.variable);
        if (!known) return known.error();
    }
    if (abi.facts.cxx_abi == CxxAbi::Microsoft) return microsoft_special(all, s);
    const Result<Pieces> pieces = itanium_pieces(abi, s);
    return pieces ? symbol_of(all, *pieces) : Result<std::string>(pieces.error());
}

} // namespace linkrule
