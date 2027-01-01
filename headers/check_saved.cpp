// Whether a model that went through a file is the same, and whether a file that does not hold any more is seen.
#include <atomic>
#include <filesystem>
#include <fstream>
#include <thread>

#include "headers/check.hpp"

namespace linkrule {

namespace {

// What the core answers about everything in the headers, one text for each declaration.
std::vector<std::string> answers_about(const Abi& abi, const Headers& headers) {
    const Session session(abi);
    std::vector<std::string> all;
    for (const Declaration& d : headers.declarations) {
        std::string text = d.name + ": ";
        const auto say = [&](const auto& answer, const auto& how) { text += (answer ? how(*answer) : answer.error().message) + "; "; };
        const auto name = [](const std::string& s) { return s; };
        const auto size = [](const SizeAlign& s) { return std::to_string(s.size) + "/" + std::to_string(s.align); };
        if (!d.model) {
            text += d.model.error().message;
        } else if (d.kind == Declaration::Class && d.model->record->complete) {
            const Record& r = *d.model->record;
            say(layout_of(session, d.model->type), size);
            say(record_layout(session, r), [](const RecordLayout& l) {
                std::string s = std::to_string(l.data_size);
                for (const auto& at : l.field_bit_offsets) s += " " + std::to_string(at);
                for (const auto& at : l.base_offsets) s += " " + std::to_string(at);
                return s;
            });
            const Result<RecordTraits> traits = record_traits(session, r);
            say(traits, [](const RecordTraits& t) { return std::to_string(t.trivial_for_calls) + std::to_string(t.dynamic) + std::to_string(t.abstract); });
            if (traits && traits->dynamic) say(virtual_tables(session, r), [&](const VirtualTables& t) {
                std::string s;
                for (const Vtable& one : t.vtables) {
                    const Result<std::string> symbol = symbol_name(session, one.symbol);
                    s += (symbol ? *symbol : symbol.error().message) + " " + std::to_string(one.entries.size()) + " ";
                }
                return s;
            });
        } else if (d.kind == Declaration::Function) {
            say(symbol_name(session, *d.model->function, StructorVariant::Complete), name);
            say(call_plan(session, *d.model->function, StructorVariant::Complete, {}), [](const CallPlan& p) { return std::to_string(p.args.size()); });
        } else if (d.kind == Declaration::Variable) {
            say(symbol_name(session, *d.model->variable), name);
        } else if (d.kind == Declaration::Typedef || d.kind == Declaration::Enumeration) {
            say(layout_of(session, d.model->type), size);
        }
        all.push_back(text);
    }
    return all;
}

} // namespace

std::vector<std::string> through_a_file(const Abi& abi, const Headers& headers, const std::string& mistake) {
    std::vector<std::string> problems;
    Context context;
    const std::string bytes = bytes_of(headers);
    const std::optional<Headers> loaded = headers_from(context, bytes);
    if (!loaded) return {"the saved model cannot be loaded"};
    if (mistake == "lost_in_the_file")
        for (const Declaration& d : loaded->declarations)
            if (d.model && d.model->record && d.model->record->fields.size() > 1) const_cast<Record*>(d.model->record)->fields.pop_back();
    if (bytes_of(*loaded) != bytes) problems.push_back("the loaded model, saved again, is another one");
    const std::vector<std::string> before = answers_about(abi, headers), after = answers_about(abi, *loaded);
    if (before.size() != after.size()) return {"saved " + std::to_string(before.size()) + " declarations and loaded " + std::to_string(after.size())};
    for (size_t i = 0; i < before.size() && problems.size() < 10; ++i)
        if (before[i] != after[i]) problems.push_back("saved: " + before[i] + "  loaded: " + after[i]);
    return problems;
}

std::vector<std::string> when_files_change(const std::string& folder, const std::string& reader, const std::string& mistake) {
    namespace fs = std::filesystem;
    std::vector<std::string> problems;
    const fs::path in = fs::absolute(folder);
    fs::remove_all(in / "first"), fs::remove_all(in / "second");
    fs::create_directories(in / "first"), fs::create_directories(in / "second");
    const auto write = [&](const char* name, const std::string& text) { std::ofstream(in / name, std::ios::binary) << text; };
    const std::string lib = "#include \"inner.hpp\"\n#if __has_include(\"extra.hpp\")\nint extra();\n#endif\nstruct S : B { virtual ~S(); int i; };\n"
                            "template <class T> struct Box { T t; };\nnamespace n { Box<S*> f(const S&, int (*)(B)); }\n";
    const std::string inner = "struct B { long long a; char c : 3; };\n";
    write("second/lib.hpp", lib), write("second/inner.hpp", inner);
    HeaderRequest request;
    request.target = *parse_target("x86_64-linux-gnu");
    request.target.compiler = Compiler::Clang, request.target.compiler_major = 18;
    request.include_paths = {(in / "first").string(), (in / "second").string()};
    request.headers = {"lib.hpp"};
    const std::string file = (in / "the.model").string();
    fs::remove(file);

    Context context;
    Inputs inputs;
    const Result<Headers> read = read_headers(context, request, nullptr, &inputs);
    if (!read || read->has_errors()) return {"the headers cannot be read"};
    for (auto one = inputs.found.begin(); one != inputs.found.end();) { // the mistakes
        const bool missing = one->second == Inputs::kMissing;
        one = (missing && mistake == "forgotten_places") || (!missing && mistake == "forgotten_headers") ? inputs.found.erase(one) : std::next(one);
    }
    problems = through_a_file(*make_abi(request.target), *read, mistake);
    const std::string right = bytes_of(*read);
    if (!save(*read, request, inputs, file)) return {"cannot write " + file};
    const auto expect = [&](bool holds, const std::string& when, const HeaderRequest& asked) {
        Context other;
        const std::optional<Headers> loaded = load(other, mistake == "forgotten_request" ? request : asked, file);
        if (bool(loaded) != holds) problems.push_back((holds ? "read again, though " : "taken from the file, though ") + when);
        else if (loaded && bytes_of(*loaded) != right) problems.push_back("another model, though " + when);
    };
    expect(true, "nothing changed", request);
    write("second/inner.hpp", "struct B { long long a; char c : 4; };\n"); // as long as before
    expect(false, "a header changed", request);
    write("second/inner.hpp", inner);
    expect(true, "the header is as before", request);
    write("first/lib.hpp", lib);
    expect(false, "the header is now in the folder before", request);
    fs::remove(in / "first/lib.hpp");
    write("first/extra.hpp", "");
    expect(false, "there is now what __has_include asked for", request);
    fs::remove(in / "first/extra.hpp");
    fs::rename(in / "second/inner.hpp", in / "second/moved.hpp");
    expect(false, "a header is gone", request);
    fs::rename(in / "second/moved.hpp", in / "second/inner.hpp");
    expect(true, "everything is as before", request);
    const std::vector<std::pair<const char*, std::function<void(HeaderRequest&)>>> changes = {
        {"another standard", [](HeaderRequest& r) { r.target.cxx_std = 20; }},
        {"another compiler version", [](HeaderRequest& r) { ++r.target.compiler_major; }},
        {"a compiler flag", [](HeaderRequest& r) { r.target.flags.permissive = Flag::On; }},
        {"a define", [](HeaderRequest& r) { r.defines.push_back("X"); }},
        {"code behind the headers", [](HeaderRequest& r) { r.code = "int x;"; }},
        {"macros", [](HeaderRequest& r) { r.macros = true; }},
        {"another order of folders", [](HeaderRequest& r) { std::swap(r.include_paths[0], r.include_paths[1]); }},
    };
    for (const auto& change : changes) {
        HeaderRequest other = request;
        change.second(other);
        expect(false, std::string("asked with ") + change.first, other);
    }
    const fs::path here = fs::current_path();
    fs::current_path(in / "first");
    expect(false, "asked from another folder, where #include looks first", request);
    fs::current_path(here);
    expect(true, "asked from the same folder again", request);

    // A damaged file. Any byte of it, and every length.
    const auto content = [&] {
        std::ifstream f(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    };
    const std::string whole = content();
    // One that another reader has made, with the right hash in front.
    if (reader != kReader) problems.push_back("this program was built from other sources than these");
    const size_t front = whole.find('\n') + 1, size = hash_of("", 0).size(), at = whole.find(kReader, front + size);
    if (at == std::string::npos) return {"the file does not say which reader made it"};
    std::string rest = whole.substr(front + size);
    if (mistake != "forgotten_reader") rest[at - front - size] = rest[at - front - size] == '0' ? '1' : '0';
    write("the.model", whole.substr(0, front) + hash_of(rest.data(), rest.size()) + rest);
    expect(false, "another reader made it", request);
    for (size_t i = 0; i < whole.size(); i += i < 128 ? 1 : 97) {
        std::string damaged = whole;
        damaged[i] = static_cast<char>(damaged[i] ^ 1);
        write("the.model", damaged);
        expect(false, "byte " + std::to_string(i) + " is another", request);
        write("the.model", whole.substr(0, i));
        expect(false, "it ends at byte " + std::to_string(i), request);
    }
    // The same behind the hash, where only the numbers are looked at: any answer, but no crash.
    for (size_t i = 0; i < right.size(); ++i)
        for (const int bits : {1, 128, 255}) {
            std::string damaged = right;
            damaged[i] = static_cast<char>(damaged[i] ^ bits);
            Context other;
            headers_from(other, damaged);
        }
    write("the.model", "");
    Context other;
    const Result<Headers> repaired = read_headers(other, request, file);
    if (!repaired || bytes_of(*repaired) != right || !repaired->messages.empty()) problems.push_back("a damaged file is not replaced");
    expect(true, "the damaged file was replaced", request);

    // Many that write and load the same file at once: each gets a whole one or none.
    std::atomic<unsigned> wrong(0), unsaved(0), taken(0);
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([&] {
            for (int i = 0; i < 25; ++i) {
                unsaved += !save(*read, request, inputs, file);
                Context own;
                const std::optional<Headers> loaded = load(own, request, file);
                taken += bool(loaded);
                wrong += loaded && bytes_of(*loaded) != right;
            }
        });
    for (std::thread& t : threads) t.join();
    if (wrong) problems.push_back(std::to_string(wrong) + " models are wrong when several write at once");
    if (!taken) problems.push_back("no model could be loaded while several wrote");
    if (unsaved) problems.push_back(std::to_string(unsaved) + " times it was not written when several did");
    expect(true, "several wrote it at once", request);
    for (const auto& left : fs::directory_iterator(in))
        if (left.path().filename().string().rfind("the.model.", 0) == 0) problems.push_back("left behind: " + left.path().filename().string());
    return problems;
}

} // namespace linkrule
