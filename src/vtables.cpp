// Virtual tables: what both ABIs share, and the questions. The tables themselves are in vtables_itanium.cpp and
// vtables_microsoft.cpp.
#include "evidence.hpp"
#include "names.hpp"
#include "vtables.hpp"

namespace linkrule {

const ClassLayout& TableContext::layout(const Record& r) {
    const Result<ClassLayout>& l = records.layout(r);
    if (l) return *l;
    fail(l.error());
    nothing_ = ClassLayout();
    nothing_.base_offsets.resize(r.bases.size());
    return nothing_;
}

namespace {
bool is_assignment(const Function& f) { return f.op == Operator::Equal && f.type->params.size() == 1; }

// Whether a class without an assignment operator of its own overrides a virtual one of a base with the one it gets.
bool overrides_assignment(const Record& r, const Record& base) {
    for (const Function* f : base.methods) {
        if (!f->is_virtual || !is_assignment(*f)) continue;
        const Type* t = f->type->params[0].type;
        if (is_reference(f->type->params[0])) t = t->element.type;
        if (t->kind == TypeKind::Record && t->record == &r) return true;
    }
    for (const Base& b : base.bases)
        if (overrides_assignment(r, *b.record)) return true;
    return false;
}
} // namespace

const std::vector<const Function*>& TableContext::functions(const Record& r) {
    const auto known = functions_.find(&r);
    if (known != functions_.end()) return known->second;
    std::vector<const Function*>& all = functions_[&r];
    bool destructor = false, assigns = false;
    for (const Function* f : r.methods) {
        if (f->kind == FunctionKind::Destructor) destructor = true;
        assigns |= is_assignment(*f);
        if (!f->is_virtual) continue;
        if (f->is_implicit && facts().implicit_equality_is_first) all.insert(all.begin(), f);
        else all.push_back(f);
    }
    for (const Base& b : r.bases)
        if (!assigns && overrides_assignment(r, *b.record))
            fail(unsupported("a virtual assignment operator that is overridden by one that nobody wrote"));
    if (destructor || !has_virtual_dtor(r)) return all;
    if (r.dtor != Special::Implicit) fail(invalid("the destructor of '" + r.name + "' is virtual and not among its functions"));
    owned->scopes.push_back(Scope());
    Scope& scope = owned->scopes.back();
    scope.kind = ScopeKind::Record;
    scope.parent = r.scope;
    scope.record = &r;
    owned->signatures.push_back(FunctionType());
    for (const Base& b : r.bases) // written like the one it overrides
        for (const Function* f : functions(*b.record))
            if (f->kind == FunctionKind::Destructor) owned->signatures.back() = *f->type;
    owned->functions.push_back(Function());
    Function& f = owned->functions.back();
    f.kind = FunctionKind::Destructor;
    f.scope = &scope;
    f.type = &owned->signatures.back();
    f.is_virtual = f.is_inline = true;
    f.symbol = symbol_of_unwritten(abi, r);
    all.push_back(&f);
    return all;
}

bool TableContext::has_made(const Function& f) const {
    for (const Function& m : owned->functions)
        if (&m == &f) return true;
    return false;
}

QualType TableContext::type_of(const Record& r) {
    owned->types.push_back(Type());
    owned->types.back().kind = TypeKind::Record;
    owned->types.back().record = &r;
    return QualType(&owned->types.back());
}

const Record& TableContext::runtime_class(const char* space, const char* name) {
    owned->classes.push_back(Record());
    Record& r = owned->classes.back();
    r.name = name;
    r.tag = Tag::Class;
    if (*space) {
        owned->scopes.push_back(Scope());
        owned->scopes.back().name = space;
        r.scope = &owned->scopes.back();
    }
    return r;
}

const Type* TableContext::function_type(const FunctionType& f) {
    owned->signatures.push_back(f);
    owned->types.push_back(Type());
    owned->types.back().kind = TypeKind::FunctionProto;
    owned->types.back().function = &owned->signatures.back();
    return &owned->types.back();
}

const Function* TableContext::same_in(const Record& r, const Function& f) {
    for (const Function* m : functions(r))
        if (same_function(*m, f)) return m;
    return nullptr;
}

bool TableContext::is_deleted(const Record& r, const Function& f) {
    if (f.is_deleted || f.kind != FunctionKind::Destructor) return f.is_deleted;
    const Result<RecordTraits>& t = records.traits(r);
    if (!t) fail(t.error());
    return t && t->dtor.state != RecordTraits::Member::Usable;
}

Shift TableContext::result_shift(const Function& from, const Function& to) {
    if (from.kind == FunctionKind::Destructor) return Shift();
    const Record *derived = covariant_class(from.type->result), *base = covariant_class(to.type->result);
    if (derived == base) return Shift();
    if (!derived || !base || !derived->complete) {
        fail(invalid("'" + from.name + "' overrides a function with a result that its own does not convert to"));
        return Shift();
    }
    const PlacedSubobjects all(*this, *derived, 0, *derived);
    size_t found = 0;
    for (size_t n = 1; n < all.nodes.size(); ++n) {
        if (all.nodes[n].record != base) continue;
        if (found) fail(invalid("the class that '" + from.name + "' returns has the overridden one's twice"));
        found = n;
    }
    if (!found) fail(invalid("the class that '" + from.name + "' returns is not derived from the overridden one's"));
    return all.shift(0, found);
}

PlacedSubobjects::PlacedSubobjects(TableContext& context, const Record& r, int64_t offset, const Record& whole, bool unmoved) : Subobjects(r) {
    offsets.push_back(offset);
    for (size_t n = 1; n < nodes.size(); ++n) {
        const Node& node = nodes[n];
        if (node.is_virtual) {
            offsets.push_back(static_cast<int64_t>(context.layout(whole).virtual_offset(*node.record)));
            continue;
        }
        const ClassLayout& around = context.layout(*nodes[node.in].record);
        const std::vector<uint64_t>& bases = unmoved && !around.unmoved_base_offsets.empty() ? around.unmoved_base_offsets : around.base_offsets;
        offsets.push_back(offsets[node.in] + static_cast<int64_t>(bases[node.index]));
    }
}

size_t PlacedSubobjects::primary_of(TableContext& context, size_t node) const {
    const ClassLayout& layout = context.layout(record(node));
    if (!layout.primary_base) return 0;
    if (layout.primary_base_is_virtual) return virtuals.at(layout.primary_base);
    for (size_t b : nodes[node].bases)
        if (!nodes[b].is_virtual && nodes[b].record == layout.primary_base) return b;
    return 0;
}

size_t PlacedSubobjects::virtual_around(size_t node) const {
    while (node && !nodes[node].is_virtual) node = nodes[node].in;
    return node;
}

Shift PlacedSubobjects::shift(size_t from, size_t to) const {
    Shift s;
    size_t n = to;
    while (n != from && n && !nodes[n].is_virtual) n = nodes[n].in;
    if (n != from) s.virtual_base = nodes[n].record;
    s.offset = offsets[to] - offsets[n];
    return s;
}

Overrider PlacedSubobjects::overrider(TableContext& context, size_t node, const Function& f) const {
    if (f.kind == FunctionKind::Destructor) return Overrider{0, context.same_in(record(0), f)};
    return final_overriders(*this, node, f, context.facts().overriders_compare_classes)[0];
}

PointerStep add(int64_t offset) { return PointerStep{PointerStep::Add, offset, 0, -1}; }
PointerStep add_loaded(int64_t offset, unsigned size) { return PointerStep{PointerStep::AddLoaded, offset, size, -1}; }
void append(PointerWay& way, int64_t offset) {
    if (offset) way.push_back(add(offset));
}

namespace {
bool is_microsoft(const Abi& abi) { return abi.facts.cxx_abi == CxxAbi::Microsoft; }

// Nothing wrong, or why there is no answer about this class.
Result<bool> check(TableContext& context, const Record& record) {
    if (record.tag == Tag::Union) return invalid("a union has no virtual functions and no bases");
    if (context.abi.facts.pointer_size != 8) return unsupported("virtual tables of 32-bit targets");
    const Result<RecordTraits>& traits = context.records.traits(record);
    if (!traits) return traits.error();
    const Result<ClassLayout>& layout = context.records.layout(record);
    if (!layout) return layout.error();
    return true;
}
} // namespace

VirtualCall call_of(TableContext& context, const Record& record, const Function& function, StructorVariant variant, bool for_pointer) {
    const Records::CallKey key(&record, context.has_made(function) ? nullptr : &function, variant, for_pointer);
    const auto known = context.records.virtual_calls.find(key);
    if (known != context.records.virtual_calls.end()) return known->second;
    const PlacedSubobjects all(context, record, 0, record);
    size_t found = 0, times = 0;
    for (size_t n = 0; n < all.nodes.size(); ++n)
        for (const Function* f : context.functions(all.record(n)))
            if (f == &function) found = n, ++times;
    if (!times) context.fail(invalid("no virtual function of '" + record.name + "' or its bases"));
    if (times > 1) context.fail(invalid("a function of a base that '" + record.name + "' has more than once: ask for that base"));
    if (context.failed) return VirtualCall();
    const VirtualCall call = is_microsoft(context.abi) ? microsoft_call(context, all, found, function, variant, for_pointer)
                                                       : itanium_call(context, all, found, function, variant);
    // Not why there is none: the function may be of no class here, and another could get its address.
    if (!context.failed) context.records.virtual_calls.insert(std::make_pair(key, call));
    return call;
}

namespace {
Result<VirtualTables> tables_of(Records& records, const Record& record) {
    TableContext context(records);
    const Result<bool> good = check(context, record);
    if (!good) return good.error();
    VirtualTables tables;
    if (records.traits(record)->dynamic)
        tables = is_microsoft(records.abi()) ? microsoft_tables(context, record) : itanium_tables(context, record);
    if (context.failed) return context.error;
    tables.owned = context.made();
    return tables;
}
} // namespace

Result<VirtualTables> virtual_tables(const Session& session, const Record& record) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::VirtualTables)) return unverified(abi.target, Question::VirtualTables);
    std::unique_ptr<Result<VirtualTables>>& known = session.records().virtual_tables[&record];
    if (!known) known.reset(new Result<VirtualTables>(tables_of(session.records(), record)));
    return *known;
}

Result<VirtualCall> virtual_call(const Session& session, const Record& record, const Function* function, StructorVariant variant) {
    const Abi& abi = session.abi();
    if (!may_answer(abi, Question::VirtualCalls)) return unverified(abi.target, Question::VirtualCalls);
    return way_to_call(session.records(), record, function, variant);
}

Result<VirtualCall> way_to_call(Records& records, const Record& record, const Function* function, StructorVariant variant) {
    const Abi& abi = records.abi();
    TableContext context(records);
    const Result<bool> good = check(context, record);
    if (!good) return good.error();
    if (!function)
        for (const Function* f : context.functions(record))
            if (f->kind == FunctionKind::Destructor) function = f;
    if (!function) return invalid("'" + record.name + "' has no virtual destructor");
    if (function->kind == FunctionKind::Destructor) {
        const bool known = variant == StructorVariant::Complete || variant == StructorVariant::Deleting ||
                           (is_microsoft(abi) && !abi.facts.tables_have_scalar_destructors && variant == StructorVariant::VectorDeleting);
        if (!known) return invalid("tables do not have this variant of a destructor");
    }
    const VirtualCall call = call_of(context, record, *function, variant);
    if (context.failed) return context.error;
    return call;
}

Result<std::string> symbol_name(const Session& session, const VtableEntry& entry) {
    switch (entry.kind) {
    case VtableEntry::Function:
        if (!entry.symbol.function) return symbol_name(session, *entry.function, entry.variant);
        return symbol_name(session, entry.symbol);
    case VtableEntry::TypeInfo:
    case VtableEntry::Pure:
    case VtableEntry::Deleted: return symbol_name(session, entry.symbol);
    default: return invalid("this entry of a virtual table holds no address");
    }
}

} // namespace linkrule
