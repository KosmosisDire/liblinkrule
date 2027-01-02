// A model as bytes: a head (saved_model.hpp), the target, and tables. Pointers are numbers in the tables, from 1 on, and 0 is null; every number
// has seven bits in a byte, the lowest first. Nothing here knows a struct: fields.hpp has the lists.
//
// Bytes can come from anybody. Whatever they are, reading stays inside of them, ends, and makes at most some 50 times as much of them; and
// what comes out has every pointer that the rules follow without a look, no value that its enumeration has not, and nothing that is inside of itself.
#include "saved_model.hpp"

#include <algorithm>
#include <cstring>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

#include "evidence.hpp"
#include "fields.hpp"

namespace linkrule {

// One more whenever a file means something else than before: fields.hpp, an enumeration in it, what a field says, how it is written here, or
// what the text of a wrapper expects of its caller, as a program that opens the model writes that text anew and has the compiled one of before.
// verify/c_names.py compares the fields and enumerators with these digits, and says which ones belong here after a change.
const unsigned kFormat = 1; // 295435dd4c7055f4

namespace {
const char kMagic[] = "linkrule model\n";

template <class T> struct IsNumber : std::integral_constant<bool, std::is_enum<T>::value || std::is_integral<T>::value> {};

// Whether following a class into what it holds, or a name into what it is made of, comes to an end, and before the stack does.
class Ends {
public:
    explicit Ends(unsigned deepest) : deepest_(deepest) {}
    template <class T> void holds(const std::vector<T*>& records) {
        for (const Record* r : records) held(r);
    }
    template <class T> void named(const std::vector<T*>& all) {
        for (const T* one : all) name(one);
    }
    bool too_deep() const { return too_deep_; }
    bool endless() const { return bad_ && !too_deep_; }

private:
    static const unsigned kOpen = ~0u;
    const unsigned deepest_;
    bool too_deep_ = false;
    std::unordered_map<const void*, unsigned> heights_;
    unsigned depth_ = 0;
    bool bad_ = false;

    template <class T, class Inside> unsigned height(const T* p, const Inside& inside) {
        if (!p || bad_) return 0;
        unsigned& known = heights_[p];
        if (known && known != kOpen) return known;
        if (known == kOpen) return bad_ = true, 0;
        if (++depth_ > deepest_) return bad_ = too_deep_ = true, 0;
        known = kOpen;
        const unsigned all = inside() + 1;
        --depth_;
        if (all > deepest_ && !bad_) bad_ = too_deep_ = true;
        return known = all;
    }
    unsigned held(const Record* r) {
        return height(r, [&] {
            unsigned most = 0;
            for (const Base& b : r->bases) most = std::max(most, held(b.record));
            for (const Field& f : r->fields) most = std::max(most, held(f.type.type));
            return most;
        });
    }
    unsigned held(const Type* t) {
        while (t->kind == TypeKind::Array || t->kind == TypeKind::Atomic) t = t->element.type;
        return held(t->record);
    }

    unsigned name(const Type* t) {
        return height(t, [&] {
            return std::max({name(t->element.type), t->function ? signature(*t->function, true) : 0, name(t->member_of), name(t->record), name(t->enumeration)});
        });
    }
    unsigned signature(const FunctionType& f, bool result) {
        unsigned most = result ? name(f.result.type) : 0;
        for (const QualType& p : f.params) most = std::max(most, name(p.type));
        return most;
    }
    unsigned name(const Scope* s) {
        return height(s, [&] { return std::max({name(s->parent), name(s->record), name(s->enumeration), name(s->function)}); });
    }
    unsigned name(const Record* r) {
        return height(r, [&] { return std::max(name(r->scope), name(r->template_args)); });
    }
    unsigned name(const Enum* e) {
        return height(e, [&] { return name(e->scope); });
    }
    unsigned name(const Variable* v) {
        return height(v, [&] { return std::max(name(v->scope), name(v->type.type)); });
    }
    unsigned name(const Function* f) {
        // A deduced result can be a class inside of the function.
        return height(f, [&] { return std::max({name(f->scope), name(f->template_args), signature(*f->type, !f->deduced_result), f->pattern ? signature(*f->pattern, true) : 0}); });
    }
    unsigned name(const std::vector<TemplateArg>& args) {
        unsigned most = 0;
        for (const TemplateArg& a : args) most = std::max({most, name(a.type.type), name(a.function), name(a.variable), name(a.scope), a.pack.empty() ? 0 : packed(a.pack)});
        return most;
    }
    unsigned packed(const std::vector<TemplateArg>& pack) { // is one deeper, as it takes a call more
        if (bad_ || ++depth_ > deepest_) return bad_ ? 0 : (bad_ = too_deep_ = true, 0);
        const unsigned inside = name(pack) + 1;
        --depth_;
        return inside;
    }
};

Error nonsense() { return invalid("the model is damaged: what is in it does not fit together"); }
Error too_deep(const std::string& what, unsigned deepest) {
    return unsupported(what + " more than " + std::to_string(deepest) + " deep, and a model that says so would take more stack than some threads have");
}
// A text is there once for all who mention it, and each gets one of its own: a long one could fill all memory. Real models have up to 4 times their size.
const unsigned kTextTimes = 50;
Error too_much_text() {
    return unsupported("the texts of the model are more than " + std::to_string(kTextTimes) + " times as long as the model, as long ones are in it again and again, and would take too much memory");
}
// The same for who writes a model and who reads one, so that nobody writes what cannot be opened.
template <class R, class T, class S, class F, class V, class E>
Result<bool> ends(const std::vector<R*>& records, const std::vector<T*>& types, const std::vector<S*>& scopes, const std::vector<F*>& functions, const std::vector<V*>& variables, const std::vector<E*>& enums) {
    Ends holding(kDeepestClasses), names(kDeepestNames);
    holding.holds(records);
    names.named(types), names.named(scopes), names.named(records), names.named(functions), names.named(variables), names.named(enums);
    if (holding.endless() || names.endless()) return invalid("the model has a class that is inside of itself, or a name that is made of itself");
    if (holding.too_deep()) return too_deep("classes are in or below each other", kDeepestClasses);
    if (names.too_deep()) return too_deep("what the name of a type is made of is nested", kDeepestNames);
    return true;
}

// ---- What the rules take for granted of one object. Neither the writer nor the reader lets anything else pass.

bool all_there(const std::vector<TemplateArg>& args);
bool is_there(const TemplateArg& a) {
    switch (a.kind) {
    case TemplateArg::TypeArg:
    case TemplateArg::Integral:
    case TemplateArg::NullPointer: return a.type.type != nullptr;
    case TemplateArg::FunctionAddress: return a.type.type && a.function;
    case TemplateArg::VariableAddress: return a.type.type && a.variable;
    case TemplateArg::Pack: return all_there(a.pack);
    case TemplateArg::Template:
    case TemplateArg::ParamValue: break;
    }
    return true;
}
bool all_there(const std::vector<TemplateArg>& args) { return std::all_of(args.begin(), args.end(), is_there); }
template <class T> bool none_null(const std::vector<const T*>& all) { return std::find(all.begin(), all.end(), nullptr) == all.end(); }

template <class T> bool sound(const T&) { return true; }
bool sound(const QualType& t) { return t.quals <= (QualConst | QualVolatile | QualRestrict | QualUnaligned); }
bool sound(const Type& t) {
    switch (t.kind) {
    case TypeKind::Complex:
    case TypeKind::Atomic:
    case TypeKind::Vector:
    case TypeKind::Pointer:
    case TypeKind::LValueRef:
    case TypeKind::RValueRef:
    case TypeKind::Array:
    case TypeKind::PackExpansion: return t.element.type != nullptr;
    case TypeKind::MemberPointer: return t.element.type && t.member_of;
    case TypeKind::Record: return t.record != nullptr;
    case TypeKind::Enum: return t.enumeration != nullptr;
    case TypeKind::FunctionProto: return t.function != nullptr;
    default: return true;
    }
}
bool sound(const FunctionType& f) {
    return f.result.type && std::all_of(f.params.begin(), f.params.end(), [](const QualType& p) { return p.type != nullptr; });
}
bool sound(const Scope& s) {
    return (s.kind != ScopeKind::Record || s.record) && (s.kind != ScopeKind::Enum || s.enumeration) && (s.kind != ScopeKind::Function || s.function);
}
bool sound(const Function& f) { return f.type && all_there(f.template_args); }
bool sound(const Variable& v) { return v.type.type != nullptr; }
bool sound(const Field& f) { return f.type.type != nullptr; }
bool sound(const Base& b) { return b.record != nullptr; }
bool sound(const EarlierName& e) { return e.function != nullptr; }
bool sound(const Enum& e) { return e.underlying.type && e.underlying.type->kind <= TypeKind::LastScalar; }
bool sound(const Record& r) {
    return none_null(r.methods) && none_null(r.friends) && all_there(r.template_args) &&
           std::all_of(r.earlier_names.begin(), r.earlier_names.end(), [&](const EarlierName& e) { return e.before <= r.methods.size(); });
}
bool sound(const Declaration& d) {
    if (!d.model) return true;
    switch (d.kind) {
    case Declaration::Class: return d.model->record && d.model->type.type;
    case Declaration::Enumeration: return d.model->enumeration && d.model->type.type;
    case Declaration::Typedef: return d.model->type.type != nullptr;
    case Declaration::Function: return d.model->function != nullptr;
    case Declaration::Variable: return d.model->variable != nullptr;
    case Declaration::Template:
    case Declaration::Other: break;
    }
    return false;
}

class Writer {
public:
    template <class... T> void operator()(const T&... all) {
        const int in_order[] = {(put(all), 0)...};
        (void)in_order;
    }

    // The objects that were mentioned, and those that they mention.
    std::string all(const Headers& headers) {
        put(headers);
        for (bool more = true; more;) more = fill(records_) || fill(functions_) || fill(variables_) || fill(enums_) || fill(scopes_);
        std::string whole;
        out_ = &whole;
        for (const size_t count : {string_count_, records_.all.size(), functions_.all.size(), variables_.all.size(), enums_.all.size(), scopes_.all.size(), type_count_}) number(count);
        whole += strings_ + types_ + scopes_.bytes + records_.bytes + functions_.bytes + variables_.bytes + enums_.bytes + first_;
        size_ = whole.size();
        return whole;
    }
    // Of what all() wrote.
    Result<bool> fine() const {
        if (too_deep_) return too_deep("what the name of a type is made of is nested", kDeepestNames);
        if (!sound_) return invalid("the model is not whole: a class, function, field or type in it lacks something that it needs, like a field without a type");
        if (text_ > static_cast<uint64_t>(size_) * kTextTimes) return too_much_text();
        return ends(records_.all, all_types_, scopes_.all, functions_.all, variables_.all, enums_.all);
    }
    std::string all(const Target& target) {
        put(target);
        return first_;
    }

private:
    template <class T> struct Table {
        std::unordered_map<const T*, uint64_t> numbers;
        std::vector<const T*> all;
        size_t filled = 0;
        std::string bytes;
    };
    Table<Record> records_;
    Table<Function> functions_;
    Table<Variable> variables_;
    Table<Enum> enums_;
    Table<Scope> scopes_;
    std::unordered_map<std::string, uint64_t> string_numbers_;
    std::unordered_map<const void*, uint64_t> type_numbers_; // of a function type by its FunctionType
    std::vector<const Type*> all_types_;
    size_t string_count_ = 0, type_count_ = 0;
    unsigned inside_ = 0; // types in types, and packs in packs
    bool too_deep_ = false, sound_ = true;
    uint64_t text_ = 0; // of all who mention one
    size_t size_ = 0;
    std::string first_, strings_, types_;
    std::string* out_ = &first_;

    void number(uint64_t n) {
        for (; n >= 128; n >>= 7) out_->push_back(static_cast<char>(n | 128));
        out_->push_back(static_cast<char>(n));
    }
    template <class T> void write(const T& one) {
        fields(one, *this);
        if (!too_deep_ && !sound(one)) sound_ = false; // it goes down into packs
    }
    template <class T> bool fill(Table<T>& table) {
        const bool any = table.filled < table.all.size();
        while (table.filled < table.all.size()) {
            out_ = &table.bytes;
            write(*table.all[table.filled++]);
        }
        return any;
    }
    template <class T> void mention(Table<T>& table, const T* p) {
        if (!p) return number(0);
        const auto known = table.numbers.emplace(p, table.all.size() + 1);
        if (known.second) table.all.push_back(p);
        number(known.first->second);
    }
    void put(const Record* p) { mention(records_, p); }
    void put(const Function* p) { mention(functions_, p); }
    void put(const Variable* p) { mention(variables_, p); }
    void put(const Enum* p) { mention(enums_, p); }
    void put(const Scope* p) { mention(scopes_, p); }
    void put(const Type* p) {
        if (!p) return number(0);
        const size_t before = type_count_;
        number(p->function ? type_number(p->function, *p->function) : type_number(p, *p));
        if (type_count_ != before) all_types_.push_back(p);
    }
    void put(const TemplateArg& a) {
        if (deeper()) fields(a, *this);
        --inside_;
    }
    // Far more than fine() lets pass, which looks when all is written: until then only the stack has to hold.
    bool deeper() { return ++inside_ <= 2 * kDeepestNames || !(too_deep_ = true); }
    void put(const FunctionType* p) { number(p ? type_number(p, *p) : 0); }
    void put_kind(const FunctionType&) { put(TypeKind::FunctionProto); }
    void put_kind(const Type&) {} // its first field
    // A type comes behind those it is made of.
    template <class T> uint64_t type_number(const void* key, const T& type) {
        const auto known = type_numbers_.find(key);
        if (known != type_numbers_.end()) return known->second;
        std::string bytes, *const before = out_;
        out_ = &bytes;
        put_kind(type);
        if (deeper()) write(type);
        --inside_;
        out_ = before;
        types_ += bytes;
        return type_numbers_[key] = ++type_count_;
    }
    void put(const std::string& s) {
        if (s.empty()) return number(0);
        text_ += s.size();
        const auto known = string_numbers_.emplace(s, string_count_ + 1);
        if (known.second) {
            std::string* const before = out_;
            out_ = &strings_;
            number(s.size());
            strings_ += s;
            out_ = before;
            ++string_count_;
        }
        number(known.first->second);
    }
    void put(double d) {
        uint64_t bits;
        static_assert(sizeof bits == sizeof d, "");
        std::memcpy(&bits, &d, sizeof d);
        number(bits);
    }
    void put(const Result<Declaration::Model>& model) {
        put(static_cast<bool>(model));
        if (model) put(*model);
        else put(model.error());
    }
    template <class T> void put(const std::vector<T>& all) {
        number(all.size());
        for (const T& one : all) put(one);
    }
    template <class T> void put(const T& one) { put(one, IsNumber<T>()); }
    template <class T> void put(const T& one, std::true_type) { number(static_cast<uint64_t>(one)); }
    template <class T> void put(const T& one, std::false_type) { write(one); }
};

class Loader {
public:
    Loader(Context& context, const std::string& bytes, size_t from) : context_(context), at_(bytes.data() + from), end_(bytes.data() + bytes.size()), text_left_(static_cast<uint64_t>(bytes.size() - from) * kTextTimes) {}

    template <class... T> void operator()(T&... all) {
        const int in_order[] = {(get(all), 0)...};
        (void)in_order;
    }

    bool target(Target& to) {
        get(to);
        return !bad_;
    }
    // Behind the target.
    Result<bool> all(Headers& to) {
        if (!tables(to)) return too_deep_ ? too_deep("packs of template arguments are in each other", kDeepestNames) : too_much_text_ ? too_much_text() : nonsense();
        return ends(records_, types_, scopes_, functions_, variables_, enums_);
    }

private:
    bool tables(Headers& to) {
        size_t counts[7];
        const size_t least[] = {1, fields_in<Record>(), fields_in<Function>(), fields_in<Variable>(), fields_in<Enum>(), fields_in<Scope>(), fields_in<FunctionType>()};
        for (size_t i = 0; i < 7; ++i) counts[i] = count(least[i]);
        for (size_t i = 0; i < counts[0] && !bad_; ++i) {
            const size_t size = count();
            strings_.push_back(std::string(at_, size));
            at_ += size;
        }
        if (bad_) return false;
        make(records_, counts[1], [&] { return context_.new_record(); });
        make(functions_, counts[2], [&] { return context_.new_function(); });
        make(variables_, counts[3], [&] { return context_.new_variable(); });
        make(enums_, counts[4], [&] { return context_.new_enum(); });
        types_.reserve(counts[6]);
        while (types_.size() < counts[6] && !bad_) types_.push_back(type());
        // The Context has one scope for the members of each class, and gives it to whoever asks: which ones these are has to be known first.
        const char* const scopes = at_;
        const uint64_t text_left = text_left_;
        Scope any;
        scopes_.assign(counts[5], &any);
        std::vector<Scope*> made;
        std::unordered_set<const Record*> seen;
        for (size_t i = 0; i < counts[5] && !bad_; ++i) {
            Scope one;
            get(one);
            const bool of_class = one.kind == ScopeKind::Record && one.record && seen.insert(one.record).second;
            made.push_back(of_class ? const_cast<Scope*>(context_.scope_of(one.record)) : context_.new_scope());
        }
        if (bad_) return false;
        at_ = scopes;
        text_left_ = text_left;
        scopes_ = made;
        fill(scopes_);
        fill(records_);
        fill(functions_);
        fill(variables_);
        fill(enums_);
        get(to);
        return !bad_ && at_ == end_;
    }

    Context& context_;
    const char *at_, *const end_;
    uint64_t text_left_;
    unsigned inside_ = 0; // packs in packs
    bool bad_ = false, too_deep_ = false, too_much_text_ = false;
    std::vector<std::string> strings_;
    std::vector<Record*> records_;
    std::vector<Function*> functions_;
    std::vector<Variable*> variables_;
    std::vector<Enum*> enums_;
    std::vector<Scope*> scopes_;
    std::vector<const Type*> types_;

    struct Count {
        size_t fields;
        template <class... T> void operator()(const T&...) { fields = sizeof...(T); }
    };
    template <class T> static size_t fields_in() {
        Count count = {0};
        fields(static_cast<const T&>(T()), count);
        return count.fields;
    }

    uint64_t number() {
        uint64_t n = 0;
        for (unsigned shift = 0; at_ != end_ && shift < 64; shift += 7) {
            const unsigned char byte = static_cast<unsigned char>(*at_++);
            n |= static_cast<uint64_t>(byte & 127) << shift;
            if (byte < 128) return n;
        }
        bad_ = true;
        return 0;
    }
    // Of things that take so many bytes each at least.
    size_t count(size_t least = 1) {
        const uint64_t n = number();
        if (n > static_cast<uint64_t>(end_ - at_) / least) bad_ = true;
        return bad_ ? 0 : static_cast<size_t>(n);
    }
    template <class T, class New> void make(std::vector<T*>& table, size_t count, const New& one) {
        table.reserve(count);
        while (table.size() < count) table.push_back(one());
    }
    template <class T> void fill(const std::vector<T*>& table) {
        for (T* one : table) {
            if (bad_) return;
            *one = T();
            get(*one);
        }
    }
    template <class T, class P> void find(const std::vector<T>& table, P& p) {
        const uint64_t n = number();
        if (n > table.size()) bad_ = true;
        else p = n ? table[static_cast<size_t>(n - 1)] : P();
    }
    void get(const Record*& p) { find(records_, p); }
    void get(const Function*& p) { find(functions_, p); }
    void get(const Variable*& p) { find(variables_, p); }
    void get(const Enum*& p) { find(enums_, p); }
    void get(const Scope*& p) { find(scopes_, p); }
    void get(const Type*& p) { find(types_, p); }
    void get(const FunctionType*& p) {
        const Type* type = nullptr;
        get(type);
        if (type && !type->function) bad_ = true;
        p = type ? type->function : nullptr;
    }
    const Type* type() {
        const char* const start = at_;
        if (number() == static_cast<uint64_t>(TypeKind::FunctionProto)) {
            FunctionType f;
            get(f);
            return bad_ ? nullptr : context_.function(f);
        }
        at_ = start;
        Type t = *context_.scalar(TypeKind::Void);
        get(t);
        if (bad_) return nullptr;
        switch (t.kind) {
        case TypeKind::Complex: return context_.complex(t.element);
        case TypeKind::Atomic: return context_.atomic(t.element);
        case TypeKind::Vector: return context_.vector(t.element, t.count);
        case TypeKind::Pointer: return context_.pointer(t.element);
        case TypeKind::LValueRef: return context_.lvalue_ref(t.element);
        case TypeKind::RValueRef: return context_.rvalue_ref(t.element);
        case TypeKind::Array: return t.unsized ? context_.unsized_array(t.element) : context_.array(t.element, t.count);
        case TypeKind::MemberPointer: return context_.member_pointer(t.member_of, t.element);
        case TypeKind::Record: return context_.record(t.record);
        case TypeKind::Enum: return context_.enumeration(t.enumeration);
        case TypeKind::TemplateParam: return context_.template_param(static_cast<unsigned>(t.count));
        case TypeKind::PackExpansion: return context_.pack_expansion(t.element);
        default: return context_.scalar(t.kind);
        }
    }
    void get(std::string& s) {
        const uint64_t n = number();
        if (n > strings_.size()) bad_ = true;
        if (bad_ || !n) return s.clear();
        const std::string& from = strings_[static_cast<size_t>(n - 1)];
        if (from.size() > text_left_) return void(bad_ = too_much_text_ = true);
        text_left_ -= from.size();
        s = from;
    }
    void get(double& d) {
        const uint64_t bits = number();
        std::memcpy(&d, &bits, sizeof d);
    }
    void get(Result<Declaration::Model>& model) {
        bool ok = false;
        get(ok);
        Declaration::Model m;
        Error e = Error();
        if (ok) get(m), model = m;
        else get(e), model = e;
    }
    void get(TemplateArg& a) {
        if (++inside_ > kDeepestNames) bad_ = too_deep_ = true;
        else fields(a, *this);
        --inside_;
    }
    static Declaration blank(const Declaration*) {
        return Declaration{Declaration::Other, "", "", 0, false, false, false, Declaration::InNobody, {}, Value(), {}, Error()};
    }
    template <class T> static T blank(const T*) { return T(); }
    template <class T> void get(std::vector<T>& all) {
        all.clear();
        for (size_t left = count(); left && !bad_; --left) {
            all.push_back(blank(static_cast<const T*>(nullptr)));
            get(all.back());
        }
    }
    template <class T> void get(T& one) { get(one, IsNumber<T>()); }
    template <class T> void get(T& one, std::true_type) {
        const uint64_t n = number();
        if (!fits(one, n)) bad_ = true;
        else one = static_cast<T>(n);
    }
    template <class T> void get(T& one, std::false_type) {
        fields(one, *this);
        if (!bad_ && !sound(one)) bad_ = true;
    }
    static bool fits(bool, uint64_t n) { return n <= 1; }
    template <class T> static typename std::enable_if<std::is_enum<T>::value, bool>::type fits(T one, uint64_t n) { return n <= static_cast<uint64_t>(last_of(one)); }
    template <class T> static typename std::enable_if<std::is_integral<T>::value, bool>::type fits(T, uint64_t n) { return static_cast<uint64_t>(static_cast<T>(n)) == n; }
};

void add(std::string& to, uint64_t n, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) to += static_cast<char>(n >> 8 * i);
}
uint64_t number_at(const std::string& from, size_t at, unsigned bytes) {
    uint64_t n = 0;
    for (unsigned i = 0; i < bytes; ++i) n |= static_cast<uint64_t>(static_cast<unsigned char>(from[at + i])) << 8 * i;
    return n;
}
// FNV-1a: against accidents, not against anybody who means it. Another byte anywhere gives another one.
uint64_t checksum(const std::string& s, size_t from) {
    uint64_t sum = 14695981039346656037u;
    for (size_t i = from; i < s.size(); ++i) sum = (sum ^ static_cast<unsigned char>(s[i])) * 1099511628211u;
    return sum;
}

// Whether there is a model that this library can read, as far as the head says.
Result<bool> whole(const std::string& bytes) {
    const size_t magic = sizeof kMagic - 1;
    if (bytes.compare(0, magic, kMagic) != 0) return invalid("these bytes are no model that save_model() wrote");
    if (bytes.size() < kHead) return invalid("the model is cut: " + std::to_string(bytes.size()) + " bytes are less than its head");
    const uint64_t format = number_at(bytes, magic, 4), size = number_at(bytes, magic + 4, 8);
    if (format != kFormat)
        return unsupported("the model has format " + std::to_string(format) + ", and this library opens format " + std::to_string(kFormat) + ": read the headers again, with the version of the library that opens it");
    if (size != bytes.size() - kHead) return invalid("the model is cut or has too much: " + std::to_string(bytes.size() - kHead) + " bytes behind its head, which says " + std::to_string(size));
    if (number_at(bytes, magic + 12, 8) != checksum(bytes, kHead)) return invalid("the model is damaged: its checksum is another one");
    return true;
}

std::string bytes_of(Target target) {
    target.accept_unverified = false;
    return Writer().all(target);
}
} // namespace

std::string head_of(const std::string& body, unsigned format) {
    std::string head = kMagic;
    add(head, format, 4);
    add(head, body.size(), 8);
    add(head, checksum(body, 0), 8);
    return head;
}

std::string unchecked_model(const Headers& headers, const Target& target) {
    const std::string body = bytes_of(target) + Writer().all(headers);
    return head_of(body, kFormat) + body;
}

Result<std::string> save_model(const Headers& headers, const Target& target) {
    Writer writer;
    const std::string body = bytes_of(target) + writer.all(headers);
    const Result<bool> fine = writer.fine();
    if (!fine) return fine.error();
    return head_of(body, kFormat) + body;
}

Result<Target> model_target(const std::string& bytes) {
    const Result<bool> fine = whole(bytes);
    if (!fine) return fine.error();
    Context none;
    Target target;
    if (!Loader(none, bytes, kHead).target(target) || target.accept_unverified) return nonsense();
    return target;
}

Result<Headers> open_model(Context& context, const Target& target, const std::string& bytes) {
    const Result<Target> made_for = model_target(bytes);
    if (!made_for) return made_for.error();
    const std::string asked = bytes_of(target);
    if (bytes_of(*made_for) != asked) return invalid("the model is for " + who_built(*made_for) + ", and not for " + who_built(target));
    Headers headers;
    const Result<bool> fine = Loader(context, bytes, kHead + asked.size()).all(headers);
    if (!fine) return fine.error();
    return headers;
}

} // namespace linkrule
