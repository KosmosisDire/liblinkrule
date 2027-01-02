// The file that read_headers() keeps: a hash, what was asked, the files that it was read from, and behind them a model as save_model() writes it.
// Here is only whether it still holds.
#include "headers/saved.hpp"

#include <type_traits>

#include <clang/Basic/Version.h>
#include <llvm/Support/BLAKE3.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/raw_ostream.h>

namespace linkrule {

namespace {
const char kMagic[] = "linkrule saved headers\n";
const size_t kHash = 32;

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
    std::string text = std::string(kReader) + "\nClang " + CLANG_VERSION_STRING + "\n"; // what reads, and what it knows of the model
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
// Nothing if the current folder is not known: relative paths start there, and #include "..." looks there first.
std::optional<std::string> key_of(const HeaderRequest& request) {
    llvm::SmallString<256> folder;
    if (llvm::sys::fs::current_path(folder)) return std::nullopt;
    Key key;
    fields(request, key);
    key.text += folder.str();
    return key.text;
}

std::optional<std::string> content(const std::string& file) {
    // Volatile: not mapped, or Windows would let nobody put another in its place.
    const auto read = llvm::MemoryBuffer::getFile(file, /*IsText=*/false, /*RequiresNullTerminator=*/false, /*IsVolatile=*/true);
    if (!read) return std::nullopt;
    return (*read)->getBuffer().str();
}

// What stands in the file, behind a hash that holds.
struct Kept {
    std::string key;
    std::vector<std::pair<std::string, std::string>> files; // as Inputs::found
    std::string model;
};
std::optional<Kept> kept_in(const std::string& file) {
    const std::optional<std::string> whole = content(file);
    if (!whole) return std::nullopt;
    llvm::StringRef rest = *whole;
    if (!rest.consume_front(kMagic) || rest.size() < kHash) return std::nullopt;
    const std::string hash = rest.take_front(kHash).str();
    rest = rest.drop_front(kHash);
    if (hash_of(rest.data(), rest.size()) != hash) return std::nullopt;
    const std::optional<std::string> key = next(rest), files = next(rest);
    if (!key || !files) return std::nullopt;
    Kept kept{*key, {}, rest.str()};
    for (llvm::StringRef left = *files; !left.empty();) {
        const std::optional<std::string> path = next(left), was = next(left);
        if (!path || !was) return std::nullopt;
        kept.files.emplace_back(*path, *was);
    }
    return kept;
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

const char* const kReader = LINKRULE_READER;

std::optional<Headers> load(Context& context, const HeaderRequest& request, const std::string& file) {
    const std::optional<std::string> asked = key_of(request);
    const std::optional<Kept> kept = asked ? kept_in(file) : std::nullopt;
    if (!kept || kept->key != *asked) return std::nullopt;
    for (const auto& one : kept->files)
        if (!still_there(one.first, one.second)) return std::nullopt;
    const Result<Headers> headers = open_model(context, request.target, kept->model);
    return headers ? std::optional<Headers>(*headers) : std::nullopt;
}

std::vector<std::string> files_read(const std::string& file) {
    std::vector<std::string> files;
    if (const std::optional<Kept> kept = kept_in(file))
        for (const auto& one : kept->files)
            if (one.second != Inputs::kMissing && one.second != Inputs::kUnread) files.push_back(one.first);
    return files;
}

bool save(const Headers& headers, const HeaderRequest& request, const Inputs& inputs, const std::string& file) {
    const std::optional<std::string> key = key_of(request);
    if (!key) return false;
    const Result<std::string> model = save_model(headers, request.target);
    if (!model) return false;
    std::string files, rest;
    for (const auto& one : inputs.found) add(files, one.first), add(files, one.second);
    add(rest, *key);
    add(rest, files);
    rest += *model;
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
