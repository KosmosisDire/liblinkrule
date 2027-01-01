// How objects and arrays begin and end: which constructor or destructor to call, what is in front of an array, and which
// operator new or delete belongs to a type. How such a function is called is in call.cpp.
#include <algorithm>
#include <map>

#include "evidence.hpp"
#include "vtables.hpp"

namespace linkrule {

Result<StructorCall> structor_call(const Session& session, const Record& record, FunctionKind kind, ObjectRole role) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::Lifetime)) return unverified(abi.target, Question::Lifetime);
    const bool constructor = kind == FunctionKind::Constructor, complete = role == ObjectRole::Complete;
    if (!constructor && kind != FunctionKind::Destructor) return invalid("only constructors and destructors have variants");
    const Result<RecordTraits> traits = traits_of(session.records(), record);
    if (!traits) return traits.error();
    if (complete && traits->abstract) return invalid("'" + record.name + "' is abstract: it is only a base");
    if (!complete && (record.is_final || record.tag == Tag::Union)) return invalid("'" + record.name + "' cannot be a base");
    if (!constructor && traits->dtor.state != RecordTraits::Member::Usable) return invalid("the destructor of '" + record.name + "' is deleted");

    StructorCall call;
    if (abi.facts.cxx_abi == CxxAbi::Itanium) {
        call.variant = complete ? StructorVariant::Complete : StructorVariant::Base;
        return call;
    }
    const bool virtual_bases = has_virtual_bases(record);
    if (constructor) {
        if (virtual_bases) call.most_derived = complete;
        return call;
    }
    call.variant = StructorVariant::Base;
    call.leaves_virtual_bases = complete && virtual_bases;
    if (virtual_bases && has_virtual_dtor(record)) {
        const Result<VirtualCall> how = way_to_call(session.records(), record, nullptr, StructorVariant::Complete);
        if (!how) return how.error();
        call.this_offset = how->this_in_class;
    }
    return call;
}

namespace {
TypeKind size_kind(const AbiFacts& f) { return f.long_size == f.pointer_size ? TypeKind::ULong : TypeKind::ULongLong; }

// What an operator new or delete takes behind the size or the address.
struct Takes {
    bool known = false; // nothing but what follows, so that a new or delete expression may call it by itself
    bool size = false, align = false, destroying = false;
};
Takes takes(const AbiFacts& f, const Function& op) {
    Takes t;
    if (op.is_template || !op.type || op.type->variadic || op.type->params.empty()) return t;
    const std::vector<QualType>& params = op.type->params;
    size_t i = 1;
    if (i < params.size() && params[i].type->kind == TypeKind::Record && params[i].type->record->name == "destroying_delete_t" && is_std(params[i].type->record->scope))
        t.destroying = true, ++i;
    const bool deletes = op.op == Operator::Delete || op.op == Operator::DeleteArray;
    if (deletes && i < params.size() && params[i].type->kind == size_kind(f)) t.size = true, ++i;
    if (f.aligned_new_above && i < params.size() && params[i].type->kind == TypeKind::Enum &&
        params[i].type->enumeration->name == "align_val_t" && is_std(params[i].type->enumeration->scope))
        t.align = true, ++i;
    t.known = i == params.size();
    return t;
}

// The classes whose own operators a class has, as names are looked up, and whether each is reached by public bases.
void find_operators(const Record& r, Operator which, bool is_public, std::map<const Record*, bool>& found) {
    if (std::any_of(r.methods.begin(), r.methods.end(), [&](const Function* f) { return f->op == which; })) {
        found[&r] |= is_public;
        return;
    }
    for (const Base& b : r.bases) find_operators(*b.record, which, is_public && b.access == Access::Public, found);
}

struct Choice {
    const Function* function = nullptr; // null: the class has none
    Takes takes;
    bool cookie_by_gcc = false; // what cookies_ignore_aligned_delete goes by
};
Result<Choice> choose(const AbiFacts& f, const Record& record, Operator which, bool over_aligned) {
    Choice best;
    std::map<const Record*, bool> found;
    find_operators(record, which, true, found);
    if (found.empty()) return best;
    if (found.size() > 1) return unsupported("operators new or delete from several bases of '" + record.name + "'");
    const bool deletes = which == Operator::Delete || which == Operator::DeleteArray;
    bool sized = false, plain = false;
    for (const Function* op : found.begin()->first->methods) {
        if (op->op != which) continue;
        const Takes t = takes(f, *op);
        if (t.destroying) return unsupported("a destroying operator delete, before which nobody may call the destructor");
        if (!t.known) continue;
        sized |= t.size && !t.align;
        plain |= !t.size && !t.align;
        // First what fits the alignment, then in a class what does not ask for the size [expr.delete].
        const auto rank = [&](const Takes& x) { return (x.align == over_aligned ? 2 : 0) + !x.size; };
        if (best.function && rank(t) <= rank(best.takes)) continue;
        best.function = op;
        best.takes = t;
    }
    best.cookie_by_gcc = sized && !plain;
    if (!best.function) return unsupported("'" + record.name + "' has operators new or delete, but none that is called without more arguments");
    if (!deletes && best.takes.align && !over_aligned) return unsupported("a class that only has an operator new for larger alignments");
    if (best.function->is_deleted) return invalid("the operator of '" + record.name + "' is deleted");
    if (best.function->access != Access::Public || !found.begin()->second) return invalid("the operator of '" + record.name + "' is not public");
    return best;
}

// Everything that both questions about arrays and memory start with.
struct Asked {
    QualType type;
    const Record* record = nullptr;
    SizeAlign size = SizeAlign();
    bool over_aligned = false;
    bool destroyed = false; // by code
    bool abstract = false;
};
Result<Asked> ask(Records& all, QualType type) {
    Asked a;
    a.type = element_of(type);
    if (!a.type.type) return invalid("a type is missing");
    if (a.type.type->kind == TypeKind::Void || a.type.type->kind == TypeKind::FunctionProto || is_reference(a.type))
        return invalid("only objects are made with new");
    if (all.facts().pointer_size != 8) return unsupported("operators new and delete of 32-bit targets");
    const Result<SizeAlign> size = all.size_of(a.type);
    if (!size) return size.error();
    a.size = *size;
    a.over_aligned = all.facts().aligned_new_above && size->align > all.facts().aligned_new_above;
    if (a.type.type->kind != TypeKind::Record) return a;
    a.record = a.type.type->record;
    const Result<RecordTraits> traits = traits_of(all, *a.record);
    if (!traits) return traits.error();
    a.abstract = traits->abstract;
    a.destroyed = traits->dtor.state != RecordTraits::Member::Usable || !traits->dtor.trivial;
    return a;
}

Result<ArrayCookie> cookie_of(const AbiFacts& f, const Asked& a) {
    if (a.abstract) return invalid("'" + a.record->name + "' is abstract: there are no arrays of it");
    ArrayCookie cookie;
    bool needed = a.destroyed;
    if (!needed && a.record && f.array_cookies != ArrayCookies::Microsoft) {
        const Result<Choice> chosen = choose(f, *a.record, Operator::DeleteArray, a.over_aligned);
        if (!chosen) return chosen.error();
        needed = chosen->function && chosen->takes.size;
        if (f.cookies_ignore_aligned_delete && chosen->function && needed != chosen->cookie_by_gcc)
            return unsupported("this compiler's new[] and delete[] disagree about a cookie where operator delete[] takes the alignment");
    }
    if (!needed) return cookie;
    const uint64_t word = f.pointer_size;
    const bool with_size = f.array_cookies == ArrayCookies::ItaniumWithSize;
    cookie.size = std::max<uint64_t>(with_size ? 2 * word : word, a.size.align);
    if (f.max_array_cookie) cookie.size = std::min<uint64_t>(cookie.size, f.max_array_cookie);
    if (with_size) cookie.element_size_offset = 0;
    cookie.count_offset = f.array_cookies == ArrayCookies::Microsoft ? 0 : static_cast<int64_t>(with_size ? word : cookie.size - word);
    return cookie;
}
} // namespace

Result<ArrayCookie> array_cookie(const Session& session, QualType element) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::Lifetime)) return unverified(abi.target, Question::Lifetime);
    const Result<Asked> a = ask(session.records(), element);
    if (!a) return a.error();
    return cookie_of(abi.facts, *a);
}

Result<Allocation> allocation(const Session& session, QualType type, Operator which) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::Lifetime)) return unverified(abi.target, Question::Lifetime);
    const AbiFacts& f = abi.facts;
    const bool deletes = which == Operator::Delete || which == Operator::DeleteArray;
    if (!deletes && which != Operator::New && which != Operator::NewArray) return invalid("only new and delete are about memory");
    const Result<Asked> a = ask(session.records(), type);
    if (!a) return a.error();
    Allocation answer;
    answer.size_per_element = a->size.size;
    answer.align = a->size.align;
    if (which == Operator::NewArray || which == Operator::DeleteArray) {
        const Result<ArrayCookie> cookie = cookie_of(f, *a);
        if (!cookie) return cookie.error();
        answer.fixed_size = cookie->size;
        if (deletes && !cookie->size && f.array_cookies == ArrayCookies::Microsoft) std::swap(answer.fixed_size, answer.size_per_element);
    }
    if (a->record) {
        const Result<Choice> own = choose(f, *a->record, which, a->over_aligned);
        if (!own) return own.error();
        answer.function = own->function;
        if (answer.function) return answer;
    }
    const std::shared_ptr<Context> made(new Context);
    Context& c = *made;
    const QualType size = c.scalar(size_kind(f)), nothing = c.scalar(TypeKind::Void), address = c.pointer(nothing);
    FunctionType signature;
    signature.result = deletes ? nothing : address;
    signature.params.push_back(deletes ? address : size);
    // Of an array the size is only known from a cookie.
    if (deletes && f.has_sized_delete && (which == Operator::Delete || a->destroyed)) signature.params.push_back(size);
    if (a->over_aligned) {
        Scope* const space = c.new_scope();
        space->name = "std";
        Enum* const align = c.new_enum();
        align->name = "align_val_t";
        align->scope = space;
        align->scoped = true;
        align->underlying = size;
        signature.params.push_back(c.enumeration(align));
    }
    Function* const function = c.new_function();
    function->op = which;
    function->type = c.function(signature)->function;
    answer.function = function;
    answer.owned = made;
    return answer;
}

} // namespace linkrule
