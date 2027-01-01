// Declarations that no header has: a class of the language's own, and the constructor or destructor that nobody wrote.
#include <algorithm>

#include "overriders.hpp"
#include "vtables.hpp"

namespace linkrule {

namespace {
// What C++ lets a function return that overrides another: the same, or a pointer or reference to a class derived from the other's.
bool may_return_instead(QualType own, QualType overridden) {
    if (same_type(own, overridden)) return true;
    const Record* const from = covariant_class(own);
    const Record* const to = covariant_class(overridden);
    std::set<const Record*> bases;
    if (!from || !to || own.type->kind != overridden.type->kind) return false;
    collect_bases(*from, bases);
    return bases.count(to) != 0;
}
} // namespace

Result<DerivedClass> derived_class(const Session& session, Context& context, const std::string& name, const Record& base,
                                   const std::vector<const Function*>& functions) {
    const std::string of = "'" + base.name + "'";
    if (name.empty()) return invalid("the class needs a name");
    if (context.find_record(nullptr, name)) return invalid("there is a class '" + name + "' already");
    if (!base.complete) return invalid(of + " is not defined");
    if (base.is_final || base.tag == Tag::Union) return invalid(of + " cannot be a base: it is " + (base.is_final ? "final" : "a union"));
    if (base.dtor == Special::Deleted || base.dtor_access == Access::Private) return invalid("the destructor of " + of + " cannot be reached");

    const Subobjects all(base);
    std::vector<const Function*> last; // for each asked, the one that the new one replaces
    for (const Function* f : functions) {
        if (!f) return invalid("a function is missing");
        const std::string what = "'" + f->name + "'";
        if (f->kind == FunctionKind::Destructor) return invalid("the class has a destructor by itself");
        if (!f->is_virtual) return invalid(what + " is not virtual");
        size_t node = 0;
        while (node < all.nodes.size() && !std::count(all.nodes[node].record->methods.begin(), all.nodes[node].record->methods.end(), f)) ++node;
        if (node == all.nodes.size()) return invalid(what + " is no function of " + of);
        for (const Function* other : last)
            if (same_function(*other, *f)) return invalid(what + " is asked for twice");
        const std::vector<Overrider> overriders = final_overriders(all, node, *f, session.abi().facts.overriders_compare_classes);
        if (overriders.size() != 1) return invalid(what + " of " + of + " has no unique final overrider");
        last.push_back(overriders[0].function);
        for (const Subobjects::Node& n : all.nodes) // also those of other bases with this signature
            for (const Function* m : n.record->methods) {
                if (!m->is_virtual || !same_function(*m, *f)) continue;
                if (m->is_final) return invalid(what + " is final in '" + n.record->name + "'");
                if (m->is_deleted) return invalid(what + " is deleted in '" + n.record->name + "'");
                if (!may_return_instead(last.back()->type->result, m->type->result)) return invalid(what + " of '" + n.record->name + "' returns another type");
            }
    }

    Record& r = *context.new_record();
    r.name = name;
    r.tag = Tag::Class;
    r.complete = true;
    Base part;
    part.record = &base;
    r.bases.push_back(part);
    DerivedClass made;
    made.record = &r;
    for (const Function* f : last) {
        Function& own = *context.new_function();
        own.name = f->name;
        own.scope = context.scope_of(&r);
        own.kind = f->kind;
        own.op = f->op;
        own.type = f->type;
        own.access = f->access;
        own.is_virtual = true;
        r.methods.push_back(&own);
        made.functions.push_back(&own);
    }
    return made;
}

Result<const Function*> unwritten_structor(const Session& session, Context& context, const Record& record, FunctionKind kind) {
    const bool constructor = kind == FunctionKind::Constructor;
    if (!constructor && kind != FunctionKind::Destructor) return invalid("only constructors and destructors can be missing");
    const std::string what = std::string(constructor ? "constructor" : "destructor") + " of '" + record.name + "'";
    if ((constructor ? record.default_ctor : record.dtor) != Special::Implicit) return invalid("the " + what + " is written");
    const Result<RecordTraits> traits = traits_of(session.records(), record);
    if (!traits) return traits.error();
    const RecordTraits::Member& member = constructor ? traits->default_ctor : traits->dtor;
    if (member.state == RecordTraits::Member::Absent) return invalid("the class has other constructors, so there is no " + what + " without parameters");
    if (member.state == RecordTraits::Member::Deleted) return invalid("there is no " + what + ": something in the class does not let C++ make one");
    Function& f = *context.new_function();
    f.kind = kind;
    f.scope = context.scope_of(&record);
    f.is_inline = true;
    f.is_virtual = !constructor && has_virtual_dtor(record);
    FunctionType type;
    type.result = context.scalar(TypeKind::Void);
    f.type = context.function(type)->function;
    return static_cast<const Function*>(&f);
}

} // namespace linkrule
