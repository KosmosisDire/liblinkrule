// A model in a file: a head, what it was read from, and tables. Pointers are numbers in the tables, from 1 on, and 0 is null; every number
// has seven bits in a byte, the lowest first. Nothing here knows a struct: fields.hpp has the lists.
#include "headers/saved.hpp"

#include <cstring>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

#include <clang/Basic/Version.h>
#include <llvm/Support/BLAKE3.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>

#include "headers/fields.hpp"

namespace linkrule {

namespace {
const char kMagic[] = "linkrule model 1\n"; // the number is that of the format
const size_t kHash = 32;

class Writer {
public:
    template <class... T> void operator()(const T&... all) { (put(all), ...); }

    void number(uint64_t n) {
        for (; n >= 128; n >>= 7) out_->push_back(static_cast<char>(n | 128));
        out_->push_back(static_cast<char>(n));
    }
    // The objects that were mentioned, and those that they mention.
    std::string all(const Headers& headers, std::map<std::string, size_t>* parts) {
        put(headers);
        for (bool more = true; more;) more = fill(records_) || fill(functions_) || fill(variables_) || fill(enums_) || fill(scopes_);
        std::string whole;
        const std::string body = std::move(headers_);
        const auto add = [&](const char* name, const std::string& bytes) {
            whole += bytes;
            if (parts) (*parts)[name] = bytes.size();
        };
        out_ = &whole;
        for (const size_t count : {string_count_, records_.all.size(), functions_.all.size(), variables_.all.size(), enums_.all.size(), scopes_.all.size(), type_count_}) number(count);
        add("texts", strings_), add("types", types_), add("scopes", scopes_.bytes), add("classes", records_.bytes);
        add("functions", functions_.bytes), add("variables", variables_.bytes), add("enumerations", enums_.bytes), add("declarations", body);
        return whole;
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
    size_t string_count_ = 0, type_count_ = 0;
    std::string headers_, strings_, types_;
    std::string* out_ = &headers_;

    template <class T> bool fill(Table<T>& table) {
        const bool any = table.filled < table.all.size();
        while (table.filled < table.all.size()) {
            out_ = &table.bytes;
            fields(*table.all[table.filled++], *this);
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
    void put(const Type* p) { number(!p ? 0 : p->function ? type_number(p->function, *p->function) : type_number(p, *p)); }
    void put(const FunctionType* p) { number(p ? type_number(p, *p) : 0); }
    // A type comes behind those it is made of.
    template <class T> uint64_t type_number(const void* key, const T& type) {
        const auto known = type_numbers_.find(key);
        if (known != type_numbers_.end()) return known->second;
        std::string bytes, *const before = out_;
        out_ = &bytes;
        if constexpr (std::is_same_v<T, FunctionType>) put(TypeKind::FunctionProto);
        fields(type, *this);
        out_ = before;
        types_ += bytes;
        return type_numbers_[key] = ++type_count_;
    }
    void put(const std::string& s) {
        if (s.empty()) return number(0);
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
    template <class T> void put(const T& one) {
        if constexpr (std::is_enum_v<T> || std::is_integral_v<T>) number(static_cast<uint64_t>(one));
        else fields(one, *this);
    }
};

class Loader {
public:
    Loader(Context& context, const std::string& bytes) : context_(context), at_(bytes.data()), end_(at_ + bytes.size()) {}

    template <class... T> void operator()(T&... all) { (get(all), ...); }

    std::optional<Headers> all() {
        size_t counts[7];
        for (size_t& c : counts) c = count();
        for (size_t i = 0; i < counts[0]; ++i) {
            const size_t size = count();
            strings_.push_back(std::string(at_, size));
            at_ += size;
        }
        if (bad_) return std::nullopt;
        make(records_, counts[1], [&] { return context_.new_record(); });
        make(functions_, counts[2], [&] { return context_.new_function(); });
        make(variables_, counts[3], [&] { return context_.new_variable(); });
        make(enums_, counts[4], [&] { return context_.new_enum(); });
        types_.reserve(counts[6]);
        while (types_.size() < counts[6] && !bad_) types_.push_back(type());
        // The Context has one scope for the members of each class, and gives it to whoever asks: which ones these are has to be known first.
        const char* const scopes = at_;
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
        if (bad_) return std::nullopt;
        at_ = scopes;
        scopes_ = made;
        for (Scope* s : scopes_) *s = Scope(), get(*s);
        for (Record* r : records_) get(*r);
        for (Function* f : functions_) get(*f);
        for (Variable* v : variables_) get(*v);
        for (Enum* e : enums_) get(*e);
        Headers headers;
        get(headers);
        if (bad_ || at_ != end_) return std::nullopt;
        return headers;
    }

private:
    Context& context_;
    const char *at_, *const end_;
    bool bad_ = false;
    std::vector<std::string> strings_;
    std::vector<Record*> records_;
    std::vector<Function*> functions_;
    std::vector<Variable*> variables_;
    std::vector<Enum*> enums_;
    std::vector<Scope*> scopes_;
    std::vector<const Type*> types_;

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
    // Of things that take a byte each at least.
    size_t count() {
        const uint64_t n = number();
        if (n > static_cast<uint64_t>(end_ - at_)) bad_ = true;
        return bad_ ? 0 : static_cast<size_t>(n);
    }
    template <class T, class New> void make(std::vector<T*>& table, size_t count, const New& one) {
        table.reserve(count);
        while (table.size() < count) table.push_back(one());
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
            return context_.function(f);
        }
        at_ = start;
        Type t = *context_.scalar(TypeKind::Void);
        get(t);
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
    void get(std::string& s) { find(strings_, s); }
    void get(double& d) {
        const uint64_t bits = number();
        std::memcpy(&d, &bits, sizeof d);
    }
    void get(Result<Declaration::Model>& model) {
        bool ok = false;
        get(ok);
        Declaration::Model m;
        Error e{};
        if (ok) get(m), model = m;
        else get(e), model = e;
    }
    void get(std::vector<Declaration>& all) {
        const size_t n = count();
        all.assign(n, Declaration{Declaration::Other, "", "", 0, false, Declaration::InNobody, {}, Value(), {}, Error{}});
        for (Declaration& one : all) get(one);
    }
    template <class T> void get(std::vector<T>& all) {
        all.resize(count());
        for (T& one : all) get(one);
    }
    template <class T> void get(T& one) {
        if constexpr (std::is_enum_v<T> || std::is_integral_v<T>) one = static_cast<T>(number());
        else fields(one, *this);
    }
};

void add(std::string& to, const std::string& s) {
    const uint64_t size = s.size();
    for (unsigned i = 0; i < 8; ++i) to += static_cast<char>(size >> 8 * i);
    to += s;
}
std::optional<std::string> next(llvm::StringRef& from) {
    uint64_t size = 0;
    if (from.size() < 8) return std::nullopt;
    for (unsigned i = 0; i < 8; ++i) size |= static_cast<uint64_t>(static_cast<unsigned char>(from[i])) << 8 * i;
    from = from.drop_front(8);
    if (size > from.size()) return std::nullopt;
    const std::string s = from.take_front(static_cast<size_t>(size)).str();
    from = from.drop_front(static_cast<size_t>(size));
    return s;
}

// What has to be the same for the headers to say the same, but for the files themselves. As text, field for field.
class Key {
public:
    template <class... T> void operator()(const T&... all) { (put(all), ...); }
    std::string text = std::string(LINKRULE_READER) + "\nClang " + CLANG_VERSION_STRING + "\n"; // what reads, and what it knows of the model
private:
    void put(const std::string& s) { text += std::to_string(s.size()) + ":" + s + "\n"; }
    template <class T> void put(const std::vector<T>& all) {
        put(all.size());
        for (const T& one : all) put(one);
    }
    template <class T> void put(const T& one) {
        if constexpr (std::is_enum_v<T> || std::is_integral_v<T>) text += std::to_string(static_cast<long long>(one)) + "\n";
        else fields(one, *this);
    }
};
std::string key_of(const HeaderRequest& request) {
    Key key;
    fields(request, key);
    // Paths that start in the current folder lead elsewhere from another one.
    bool here = false;
    for (const auto* paths : {&request.include_paths, &request.cxx_library_paths, &request.system_include_paths})
        for (const std::string& path : *paths) here |= !llvm::sys::path::is_absolute(path);
    for (const std::string& flag : request.flags) here |= flag.compare(0, 2, "-I") == 0 || flag.compare(0, 8, "-include") == 0;
    here |= !request.clang_headers.empty() && !llvm::sys::path::is_absolute(request.clang_headers);
    llvm::SmallString<256> folder;
    if (here && !llvm::sys::fs::current_path(folder)) key.text += folder.str();
    return key.text;
}

std::optional<std::string> content(const std::string& file) {
    // Volatile: not mapped, or Windows would let nobody put another in its place.
    const auto read = llvm::MemoryBuffer::getFile(file, /*IsText=*/false, /*RequiresNullTerminator=*/false, /*IsVolatile=*/true);
    if (!read) return std::nullopt;
    return (*read)->getBuffer().str();
}

bool still_there(const std::string& path, const std::string& was) {
    if (was == Inputs::kMissing) return !llvm::sys::fs::exists(path);
    if (was == Inputs::kUnread) return llvm::sys::fs::exists(path);
    const auto now = llvm::MemoryBuffer::getFile(path, false, false, true);
    return now && hash_of((*now)->getBufferStart(), (*now)->getBufferSize()) == was;
}
} // namespace

std::string hash_of(const char* data, size_t size) {
    llvm::BLAKE3 hash;
    hash.update(llvm::StringRef(data, size));
    const auto bytes = hash.final<kHash>();
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

std::string bytes_of(const Headers& headers, std::map<std::string, size_t>* parts) { return Writer().all(headers, parts); }
std::optional<Headers> headers_from(Context& context, const std::string& bytes) { return Loader(context, bytes).all(); }

std::optional<Headers> load(Context& context, const HeaderRequest& request, const std::string& file) {
    const std::optional<std::string> whole = content(file);
    if (!whole) return std::nullopt;
    llvm::StringRef rest = *whole;
    if (!rest.consume_front(kMagic) || rest.size() < kHash) return std::nullopt;
    const std::string hash = rest.take_front(kHash).str();
    rest = rest.drop_front(kHash);
    if (hash_of(rest.data(), rest.size()) != hash) return std::nullopt;
    const std::optional<std::string> key = next(rest), files = next(rest);
    if (!key || *key != key_of(request) || !files) return std::nullopt;
    for (llvm::StringRef left = *files; !left.empty();) {
        const std::optional<std::string> path = next(left), was = next(left);
        if (!path || !was || !still_there(*path, *was)) return std::nullopt;
    }
    return headers_from(context, rest.str());
}

bool save(const Headers& headers, const HeaderRequest& request, const Inputs& inputs, const std::string& file) {
    std::string files, rest;
    for (const auto& one : inputs.found) add(files, one.first), add(files, one.second);
    add(rest, key_of(request));
    add(rest, files);
    rest += bytes_of(headers);
    // Under a name of its own first: whoever reads or writes the same file meanwhile has a whole one.
    int open = 0;
    llvm::SmallString<256> beside;
    if (llvm::sys::fs::createUniqueFile(file + ".%%%%%%%%%%%%", open, beside)) return false;
    llvm::raw_fd_ostream out(open, /*shouldClose=*/true);
    out << llvm::StringRef(kMagic) << hash_of(rest.data(), rest.size()) << rest;
    out.close();
    const bool written = !out.has_error();
    out.clear_error();
    if (written && !llvm::sys::fs::rename(beside, file)) return true;
    llvm::sys::fs::remove(beside);
    // Windows lets nobody replace a file while another process does. That one has written the same.
    const std::optional<std::string> there = content(file);
    return there && llvm::StringRef(*there).ends_with(rest);
}

} // namespace linkrule
