#include "linkrule/model.hpp"

namespace linkrule {

namespace {
typedef std::vector<uint64_t> Key;

uint64_t id(const void* p) { return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(p)); }

void add(Key& key, QualType t) {
    key.push_back(id(t.type));
    key.push_back(t.quals);
}

template <class T> T* own(std::vector<std::unique_ptr<T>>& all) {
    all.push_back(std::unique_ptr<T>(new T()));
    return all.back().get();
}

Type blank(TypeKind kind) {
    Type t;
    t.kind = kind;
    t.count = 0;
    t.unsized = false;
    t.function = nullptr;
    t.member_of = nullptr;
    t.record = nullptr;
    t.enumeration = nullptr;
    return t;
}

Type wrap(TypeKind kind, QualType element, uint64_t count = 0) {
    Type t = blank(kind);
    t.element = element;
    t.count = count;
    return t;
}
} // namespace

bool same_type(QualType a, QualType b) {
    if (a.type == b.type && a.quals == b.quals) return true;
    if (!a.type || !b.type || a.type->kind != b.type->kind) return false;
    const Type &s = *a.type, &t = *b.type;
    if (s.count != t.count || s.unsized != t.unsized || s.member_of != t.member_of || s.record != t.record ||
        s.enumeration != t.enumeration)
        return false;
    if (s.kind == TypeKind::Array) // qualifiers of an array are those of its elements
        return same_type(QualType(s.element.type, s.element.quals | a.quals),
                         QualType(t.element.type, t.element.quals | b.quals));
    if (a.quals != b.quals || !same_type(s.element, t.element)) return false;
    if (s.function == t.function) return true;
    if (!s.function || !t.function) return false;
    const FunctionType &f = *s.function, &g = *t.function;
    return same_type(f.result, g.result) && same_parameters(f, g) && f.is_noexcept == g.is_noexcept &&
           f.conv == g.conv && f.this_quals == g.this_quals && f.ref_qual == g.ref_qual;
}

bool same_parameters(const FunctionType& a, const FunctionType& b) {
    if (a.variadic != b.variadic || a.params.size() != b.params.size()) return false;
    for (size_t i = 0; i < a.params.size(); ++i)
        if (!same_type(QualType(a.params[i].type), QualType(b.params[i].type))) return false;
    return true;
}

struct Context::Store {
    std::map<Key, std::unique_ptr<Type>> types;
    std::map<Key, std::unique_ptr<FunctionType>> signatures;
    std::map<const Record*, const Scope*> record_scopes;
    std::vector<std::unique_ptr<Record>> records;
    std::vector<std::unique_ptr<Enum>> enums;
    std::vector<std::unique_ptr<Function>> functions;
    std::vector<std::unique_ptr<Variable>> variables;
    std::vector<std::unique_ptr<Scope>> scopes;
};

Context::Context() : store_(new Store()) {}
Context::~Context() {}

const Type* Context::intern(const Type& t) {
    Key key;
    key.push_back(static_cast<uint64_t>(t.kind));
    add(key, t.element);
    key.push_back(t.count);
    key.push_back(t.unsized);
    key.push_back(id(t.function));
    key.push_back(id(t.member_of));
    key.push_back(id(t.record));
    key.push_back(id(t.enumeration));
    std::unique_ptr<Type>& slot = store_->types[key];
    if (!slot) slot.reset(new Type(t));
    return slot.get();
}

const Type* Context::scalar(TypeKind kind) { return intern(blank(kind)); }
const Type* Context::pointer(QualType to) { return intern(wrap(TypeKind::Pointer, to)); }
const Type* Context::rvalue_ref(QualType to) { return intern(wrap(TypeKind::RValueRef, to)); }
const Type* Context::lvalue_ref(QualType to) { return intern(wrap(TypeKind::LValueRef, to)); }
const Type* Context::array(QualType of, uint64_t count) { return intern(wrap(TypeKind::Array, of, count)); }
const Type* Context::complex(QualType of) { return intern(wrap(TypeKind::Complex, of)); }
const Type* Context::atomic(QualType of) { return intern(wrap(TypeKind::Atomic, of)); }
const Type* Context::vector(QualType of, uint64_t count) { return intern(wrap(TypeKind::Vector, of, count)); }
const Type* Context::template_param(unsigned index) {
    return intern(wrap(TypeKind::TemplateParam, QualType(), index));
}
const Type* Context::pack_expansion(QualType of) { return intern(wrap(TypeKind::PackExpansion, of)); }

const Type* Context::unsized_array(QualType of) {
    Type t = wrap(TypeKind::Array, of);
    t.unsized = true;
    return intern(t);
}

const Type* Context::member_pointer(const Record* of, QualType to) {
    Type t = wrap(TypeKind::MemberPointer, to);
    t.member_of = of;
    return intern(t);
}

const Type* Context::record(const Record* r) {
    Type t = blank(TypeKind::Record);
    t.record = r;
    return intern(t);
}

const Type* Context::enumeration(const Enum* e) {
    Type t = blank(TypeKind::Enum);
    t.enumeration = e;
    return intern(t);
}

const Type* Context::function(const FunctionType& f) {
    Key key;
    add(key, f.result);
    key.push_back(f.variadic);
    key.push_back(f.is_noexcept);
    key.push_back(static_cast<uint64_t>(f.conv));
    key.push_back(f.this_quals);
    key.push_back(static_cast<uint64_t>(f.ref_qual));
    for (const QualType& p : f.params) add(key, p);
    std::unique_ptr<FunctionType>& slot = store_->signatures[key];
    if (!slot) slot.reset(new FunctionType(f));
    Type t = blank(TypeKind::FunctionProto);
    t.function = slot.get();
    return intern(t);
}

Record* Context::new_record() { return own(store_->records); }
Enum* Context::new_enum() { return own(store_->enums); }
Function* Context::new_function() { return own(store_->functions); }
Variable* Context::new_variable() { return own(store_->variables); }
Scope* Context::new_scope() { return own(store_->scopes); }

const Record* Context::find_record(const Scope* scope, const std::string& name) const {
    for (const std::unique_ptr<Record>& r : store_->records)
        if (r->scope == scope && !r->is_template && r->name == name) return r.get();
    return nullptr;
}

const Scope* Context::scope_of(const Record* r) {
    const Scope*& slot = store_->record_scopes[r];
    if (!slot) {
        Scope* s = new_scope();
        s->kind = ScopeKind::Record;
        s->parent = r->scope;
        s->record = r;
        slot = s;
    }
    return slot;
}

} // namespace linkrule
