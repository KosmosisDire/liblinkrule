// linkrule-bind: from the headers of a library, its compiler and what was built to all that a program without C++ needs. docs/ahead-of-time.md says what
// it takes and makes.
#include "headers/bind.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <mutex>
#include <thread>

#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include "headers/saved.hpp"
#include "linkrule/abi.hpp"
#include "linkrule/wrappers.hpp"
#include "src/records.hpp"
#include "verify/answers.hpp"

using namespace linkrule;

namespace {

const char kUsage[] = R"(linkrule-bind --out DIR --header NAME... [--library FILE...] [more] -- COMPILER FLAG...

  --header NAME    as behind #include. Several, in this order
  --library FILE   what was built: .lib, .a, .so or .dylib; of a DLL its import library. None for a library of headers alone
  --link WORD      what it needs besides, as the linker takes it: another library, -lz, user32.lib
  --code TEXT      C++ behind the headers: which templates to make, where no signature in them says so
  --own PART       only what is declared in files with this in their path. Without it: what is below the folders of -I
  --name NAME      of the files that are made; "wrappers" without it
  --unit NAME      what the symbols of all wrappers begin with; "lr" without it
  --c              the headers are C
  --jobs N         compilers at one time; 4 without it
  --part N         wrappers in one file; 400 without it. The list is the same with any
  --harmless FLAG  a flag behind -- that this program does not know, and that changes nothing in the interface of the library
  --answers        for a check of linkrule itself: writes all that the core says about the headers beside the model, for linkrule-open-model
  --accept-unverified  go on with a compiler that nobody has compared with the answers
Behind -- the compiler of the library, with the flags that programs use with it: cl /MD /EHsc /std:c++17 /I include
)";

struct Options {
    std::string out, name = "wrappers", unit = "lr", code;
    std::vector<std::string> headers, libraries, link, own, harmless, compiler;
    bool c = false, accept_unverified = false, answers = false;
    unsigned jobs = 4, part = 400;
};

int fail(const std::string& why) {
    std::cerr << "linkrule-bind: " << why << "\n";
    return 1;
}

// 0, or the exit code; -1: done.
int take(int argc, char** argv, Options& o) {
    std::map<std::string, std::string*> one = {{"--out", &o.out}, {"--name", &o.name}, {"--unit", &o.unit}, {"--code", &o.code}};
    std::map<std::string, std::vector<std::string>*> many = {{"--header", &o.headers}, {"--library", &o.libraries}, {"--link", &o.link}, {"--own", &o.own}, {"--harmless", &o.harmless}};
    for (int i = 1; i < argc; ++i) {
        const std::string word = argv[i];
        if (word == "--help") return std::cout << kUsage, -1;
        if (word == "--") {
            o.compiler.assign(argv + i + 1, argv + argc);
            break;
        }
        if (word == "--c" || word == "--accept-unverified" || word == "--answers") {
            (word == "--c" ? o.c : word == "--answers" ? o.answers : o.accept_unverified) = true;
            continue;
        }
        if (!one.count(word) && !many.count(word) && word != "--jobs" && word != "--part") return fail("unknown argument " + word + "\n" + kUsage), 2;
        if (++i == argc) return fail(word + " needs a value"), 2;
        if (one.count(word)) *one[word] = argv[i];
        else if (many.count(word)) many[word]->push_back(argv[i]);
        else (word == "--jobs" ? o.jobs : o.part) = static_cast<unsigned>(std::max(1, std::atoi(argv[i])));
    }
    if (o.out.empty() || o.headers.empty() || o.compiler.empty()) return fail(std::string("--out, --header and the compiler behind -- are needed\n") + kUsage), 2;
    return 0;
}

std::string content(const std::string& file) {
    const auto read = llvm::MemoryBuffer::getFile(file, /*IsText=*/false, /*RequiresNullTerminator=*/false);
    return read ? (*read)->getBuffer().str() : std::string();
}
bool write(const std::string& file, const std::string& text) {
    std::error_code wrong;
    llvm::raw_fd_ostream out(file, wrong);
    if (wrong) return false;
    out << text;
    out.close();
    return !out.has_error();
}
std::string short_hash(const std::string& text) { return llvm::toHex(hash_of(text.data(), text.size()), /*LowerCase=*/true).substr(0, 32); }
std::string state_of(const std::string& file) { // changes when the file does
    llvm::sys::fs::file_status s;
    if (llvm::sys::fs::status(file, s)) return file + " -\n";
    return file + " " + std::to_string(s.getSize()) + " " + std::to_string(s.getLastModificationTime().time_since_epoch().count()) + "\n";
}

// Does `work` for 0 to count - 1, several at one time.
void each(size_t count, unsigned jobs, const std::function<void(size_t)>& work) {
    std::mutex lock;
    size_t next = 0;
    const auto some = [&] {
        for (;;) {
            size_t mine;
            {
                std::lock_guard<std::mutex> hold(lock);
                if (next == count) return;
                mine = next++;
            }
            work(mine);
        }
    };
    std::vector<std::thread> threads;
    for (unsigned i = 1; i < jobs && i < count; ++i) threads.emplace_back(some);
    some();
    for (std::thread& t : threads) t.join();
}

const char kInHeaders[] = "in the library's headers: "; // the body of what was asked for, as C++ would make it, too

// One line of the list. What a line says is in docs/ahead-of-time.md.
struct Line {
    size_t index;     // of the declaration in the model
    std::string kind; // that of the declaration, or for what no header declares which function of the class it is
    std::string name, at;
    std::string how, why;
    std::string symbol;
    WrapperItem item{static_cast<const Function*>(nullptr)};
    bool suspect = false;        // a compiler refused a file with this wrapper, and named it. Only its own compile says whether it is the one
    bool wrapped = false;        // also what has a symbol, if it can throw: a language that no exception may pass calls the wrapper
    size_t part = 0;
    std::string wrapper, linked; // the wrapper as its source says it, and its symbol: a Mac's has one more '_'
    const Line* same = nullptr;  // the one that has the wrapper, if it is the same C++ for both: two templates that only a constraint tells apart
    void leave_out(const std::string& now, const std::string& reason) {
        wrapped = false;
        if (how == "wrapper") how = now, why = reason;
        else why = "its wrapper: " + now + ": " + reason;
    }
};

struct Part {
    std::string file;
    std::vector<Line*> lines;
    std::string object, failed;
};

class Binding {
public:
    Binding(const Options& options, bind::Compiler& compiler) : o_(options), compiler_(compiler), work_(options.out + "/work") {}

    int make() {
        HeaderRequest request = compiler_.request();
        request.headers = o_.headers;
        request.code = o_.code;
        request.macros = true;
        const std::string self = llvm::sys::fs::getMainExecutable(nullptr, nullptr);
        const std::string beside = llvm::sys::path::parent_path(llvm::sys::path::parent_path(self)).str() + "/share/linkrule/clang"; // cmake/install.cmake
        if (llvm::sys::fs::exists(beside + "/include/stddef.h")) request.clang_headers = beside;
        request.target.accept_unverified = o_.accept_unverified;
        const std::string saved = work_ + "/headers.saved";
        if (o_.answers) llvm::sys::fs::remove(saved); // the answers are to come from the headers
        const Result<Headers> read = read_headers(context_, request, saved);
        if (!read) return fail(read.error().message);
        for (const Message& m : read->messages) std::cerr << (m.is_error ? "error: " : "warning: ") << m.text << "\n";
        if (read->has_errors()) return fail("the headers have errors, so nothing is made from them");
        const Result<Abi> abi = make_abi(request.target);
        if (!abi) return fail(abi.error().message);
        std::string tool = kReader;
        tool += state_of(self);
        headers_key_ = short_hash(tool + compiler_.identity() + content(saved)); // which has the hash of every header

        std::string asked = headers_key_ + o_.unit + "\n" + o_.name + "\n" + std::to_string(o_.part) + (o_.accept_unverified ? "1" : "0");
        for (const auto* list : {&o_.own, &o_.libraries, &o_.link}) {
            asked += "\n";
            for (const std::string& f : *list) asked += state_of(f);
        }
        const std::string done = content(work_ + "/done");
        if (!o_.answers && llvm::StringRef(done).starts_with(short_hash(asked) + "\n") && made_is_there(done)) return std::cout << done.substr(done.find("\n\n") + 2) << "nothing has changed\n", 0;
        if (const int wrong = take_away()) return wrong;
        if (const std::string why = without_own(*read); !why.empty()) return fail(why);

        for (const std::string& f : o_.libraries)
            if (const Result<bool> found = bind::add_symbols(f, library_); !found) return fail(found.error().message);
        bind::Symbols run_time;
        for (const std::string& f : compiler_.run_time())
            if (const Result<bool> found = bind::add_symbols(f, run_time); !found) return fail(found.error().message);
        for (const std::string& s : run_time.in_static)
            if (library_.in_static.insert(s).second) perhaps_.insert(s);
        const Session session(*abi);
        session_ = &session;
        decide(*read);
        const Result<std::string> model = save_model(*read, request.target);
        if (!model) return fail(model.error().message);
        if (!write(o_.out + "/" + o_.name + ".model", *model)) return fail("cannot write into " + o_.out);
        if (o_.answers) verify::write_with_answers(o_.out + "/" + o_.name + ".model", session, context_, *read);
        made_.push_back(o_.out + "/" + o_.name + ".model");
        if (const int wrong = o_.c ? 0 : compile()) return wrong;
        if (const int wrong = link()) return wrong;
        if (const int wrong = tell()) return wrong;
        std::string files;
        for (const std::string& f : made_) files += state_of(f);
        write(work_ + "/done", short_hash(asked) + "\n" + files + "\n" + told_);
        std::cout << told_;
        return 0;
    }

    // What this command makes: whatever a run ends with, nothing of an earlier one stands beside it.
    int take_away() const {
        const auto gone = bind::take_away({work_ + "/done", o_.out + "/" + o_.name + ".model", o_.out + "/list.txt", o_.out + "/" + compiler_.loadable(o_.name), o_.out + "/" + compiler_.archive(o_.name + "-static")});
        return gone ? 0 : fail(gone.error().message);
    }

private:
    const Options& o_;
    bind::Compiler& compiler_;
    const std::string work_;
    Context context_;
    const Session* session_ = nullptr;
    std::mutex asking_; // a session is for one thread at a time
    bind::Symbols library_;
    std::string headers_key_, told_;
    std::vector<std::string> made_;
    std::vector<std::unique_ptr<Line>> lines_;
    std::vector<Part> parts_;
    std::map<const Record*, std::vector<const Function*>> structors_; // that somebody wrote
    std::vector<std::string> first_objects_, tables_;
    std::set<std::string> of_run_time_;
    std::set<std::string> perhaps_; // in a static part of the run time, which the linker may not take
    std::map<std::string, bool> own_;
    std::set<std::string> own_parts_; // those of --own that a file has
    std::mutex failing_;
    std::string computer_; // what went wrong that no wrapper is to blame for
    std::map<std::string, std::string> refused_; // wrappers that the compiler does not take, by themselves, and why
    std::string first_; // the file with all headers

    bool made_is_there(const std::string& done) const {
        llvm::StringRef files = llvm::StringRef(done).split('\n').second.split("\n\n").first;
        for (auto both = files.split('\n'); !both.first.empty(); both = both.second.split('\n'))
            if (state_of(both.first.rsplit(' ').first.rsplit(' ').first.str()) != both.first.str() + "\n") return false;
        return true;
    }

    bool is_own(const std::string& file) {
        if (file == "code") return false; // that of --code
        const auto known = own_.emplace(file, false);
        if (!known.second) return known.first->second;
        const std::string from = llvm::sys::path::convert_to_slash(file);
        for (const std::string& part : o_.own)
            if (from.find(part) != std::string::npos) own_parts_.insert(part), known.first->second = true;
        if (o_.own.empty())
            for (const std::string& folder : compiler_.request().include_paths) known.first->second |= bind::is_within(file, folder);
        return known.first->second;
    }
    // Nothing may be lost without a word: each header, or each --own, has something of its own. Empty, or what is wrong.
    std::string without_own(const Headers& read) {
        const std::string advice = ". The library's own files are those below the folders of its compiler's words, or those that --own PART names";
        bool any = false;
        for (const Declaration& d : read.declarations) any |= is_own(d.file);
        for (const std::string& f : files_read(work_ + "/headers.saved")) is_own(f); // one with macros alone declares nothing, and nothing of it is lost
        for (const std::string& part : o_.own)
            if (!own_parts_.count(part)) return "no file that was read has '" + part + "' in its path, which --own names";
        for (const std::string& h : o_.headers) {
            const std::string bare = h[0] == '<' || h[0] == '"' ? h.substr(1, h.size() - 2) : h;
            bool found = !o_.own.empty();
            for (const std::string& folder : compiler_.request().include_paths) found |= !llvm::sys::path::is_absolute(bare) && llvm::sys::fs::exists(folder + "/" + bare);
            if (!found && !is_own(bare)) return "the header " + bare + " is not one of the library's own" + advice;
        }
        return any ? "" : "the headers declare nothing that is the library's own" + advice;
    }

    Line& line(size_t index, const std::string& kind, const Declaration& d) {
        lines_.emplace_back(new Line);
        Line& l = *lines_.back();
        l.index = index, l.kind = kind, l.name = d.name;
        l.at = llvm::sys::path::convert_to_slash(d.file) + ":" + std::to_string(d.line);
        return l;
    }

    // The library need not have it: what uses the headers does.
    static bool in_users(Symbol s) { return s == Symbol::InUsers || s == Symbol::InEverybody || s == Symbol::InEachFile; }

    // How each declaration is reached.
    void decide(const Headers& read) {
        std::vector<Line*> wrapped;
        const auto wrap = [&](Line& l, const WrapperItem& item) {
            l.item = item, l.wrapped = true;
            if (l.how.empty()) l.how = "wrapper";
            wrapped.push_back(&l);
        };
        for (const Declaration& d : read.declarations)
            if (const Function* const f = d.model ? d.model->function : nullptr)
                if (f->kind == FunctionKind::Constructor || f->kind == FunctionKind::Destructor) structors_[f->scope->record].push_back(f);
        const auto one = [&](size_t i, const std::string& kind) {
            const Declaration& d = read.declarations[i];
            Line& l = line(i, kind, d);
            if (!d.is_public) {
                l.how = "private";
                const Function* const f = d.model ? d.model->function : nullptr;
                if (!f || f->access != Access::Protected || in_users(f->symbol)) return;
                for (const StructorVariant variant : {StructorVariant::Complete, StructorVariant::Base, StructorVariant::Deleting}) // a class of the language's own can derive, and call it
                    if (const auto symbol = symbol_name(*session_, *f, variant); symbol && library_.has(*symbol)) {
                        tables_.push_back(*symbol);
                        if (l.symbol.empty()) l.symbol = *symbol;
                    }
            }
            else if (d.kind == Declaration::Template) l.how = "template";
            else if (d.kind == Declaration::Variable && d.value.kind != Value::Unknown && (!d.model || d.model->variable->symbol == Symbol::InUsers || d.model->variable->symbol == Symbol::InEachFile)) l.how = "value"; // needs no address
            else if (!d.model) l.how = "declined", l.why = d.model.error().message;
            else if (d.kind == Declaration::Class) {
                const Record& r = *d.model->record;
                if (!r.complete) l.how = "incomplete", l.why = r.template_args.empty() ? "no header that was read defines it" : "nothing of the library itself names it, or no header that was read defines it. If one does: --code \"template class " + d.name + ";\"";
                else if (const auto layout = record_layout(*session_, r)) {
                    l.how = "answered";
                    of_class(i, d, r, wrap);
                } else l.how = "declined", l.why = layout.error().message;
            } else if (d.kind == Declaration::Function || d.kind == Declaration::Variable) {
                const Function* const f = d.model->function;
                const Variable* const v = d.model->variable;
                const Result<std::string> symbol = f ? symbol_name(*session_, *f, StructorVariant::Complete) : symbol_name(*session_, *v);
                const bool is_in_users = in_users(f ? f->symbol : v->symbol);
                const Result<CallPlan> plan = f ? call_plan(*session_, *f, StructorVariant::Complete, {}) : Result<CallPlan>(CallPlan());
                const bool there = symbol && (library_.has(*symbol) || library_.has("__imp_" + *symbol));
                if (symbol) l.symbol = *symbol;
                if (f && f->is_deleted) l.how = "private", l.why = "the function is deleted";
                else if (f && f->is_pure && f->kind != FunctionKind::Destructor) {
                    l.how = plan ? "table" : "declined";
                    if (!plan) l.why = "call: " + plan.error().message;
                    else if (!f->type->is_noexcept && !f->type->variadic) wrap(l, f);
                } else if (v && v->is_thread_local) { // its symbol is no address: each thread has another, which the wrapper returns
                    if (o_.c) l.how = "declined", l.why = "a variable that each thread has for itself, and C gets no wrappers";
                    else wrap(l, v);
                } else if (!is_in_users && symbol && plan && there) {
                    l.how = "symbol";
                    if (f && !o_.c && !f->type->is_noexcept && !f->type->variadic) wrap(l, f);
                } else if (o_.c) l.how = "not in the library", l.why = is_in_users ? "each C file that includes the header makes it for itself" : symbol ? "the library does not have the symbol" : symbol.error().message;
                else wrap(l, f ? WrapperItem(f) : WrapperItem(v)); // C++ calls it, whatever its name is
                if (f && l.how == "symbol" && (f->kind == FunctionKind::Constructor || f->kind == FunctionKind::Destructor)) // for classes of the language's own
                    for (const StructorVariant variant : {StructorVariant::Base, StructorVariant::Deleting})
                        if (const auto more = symbol_name(*session_, *f, variant)) tables_.push_back(*more);
            } else l.how = "answered";
        };
        static const char* const kinds[] = {"class", "enumeration", "typedef", "function", "variable", "template", "other"};
        std::set<const Record*> needed;
        for (size_t i = 0; i < read.declarations.size(); ++i) {
            const Declaration& d = read.declarations[i];
            const bool own = is_own(d.file);
            if (own) one(i, kinds[d.kind]);
            if (!d.is_public || !d.model || !(own || d.file == "code")) continue;
            mention(d.model->type, needed);
            if (d.model->variable) mention(d.model->variable->type, needed);
            if (const Function* const f = d.model->function) {
                mention(f->type->result, needed);
                for (const QualType& p : f->type->params) mention(p, needed);
            }
        }
        // Who calls the library needs these as well: std::string has to be made before it can be passed.
        for (size_t i = 0; !o_.c && i < read.declarations.size(); ++i) {
            const Declaration& d = read.declarations[i];
            if (!d.model || is_own(d.file)) continue;
            const Function* const f = d.model->function;
            const Record* const r = f ? f->scope && f->scope->kind == ScopeKind::Record ? f->scope->record : nullptr : d.kind == Declaration::Class ? d.model->record : nullptr;
            if (needed.count(r)) one(i, std::string(kinds[d.kind]) + " from elsewhere");
        }
        for (size_t at = 0; at < wrapped.size(); at += o_.part) {
            Part p;
            p.file = work_ + "/part-" + std::to_string(parts_.size()) + ".cc";
            p.object = work_ + "/part-" + std::to_string(parts_.size()) + (compiler_.request().target.env == Env::Msvc ? ".obj" : ".o");
            p.lines.assign(wrapped.begin() + static_cast<std::ptrdiff_t>(at), wrapped.begin() + static_cast<std::ptrdiff_t>(std::min(at + o_.part, wrapped.size())));
            for (Line* l : p.lines) l->part = parts_.size();
            parts_.push_back(std::move(p));
            text_of(parts_.back(), parts_.back().lines);
        }
        std::map<std::string, const Line*> names; // one unit for all files, so that a program can tell the name of a wrapper without a list
        for (Line* l : wrapped) {
            if (!l->wrapped) continue;
            const Line* const first = names.emplace(l->wrapper, l).first->second;
            if (first != l) l->same = first, l->wrapped = false;
        }
    }

    // The classes in a type, with what they are made of and derived from.
    static void mention(QualType type, std::set<const Record*>& to) {
        if (!type.type) return;
        const Type& t = *type.type;
        mention(t.element, to);
        if (t.function) {
            mention(t.function->result, to);
            for (const QualType& p : t.function->params) mention(p, to);
        }
        if (t.record) mention(*t.record, to);
    }
    static void mention(const Record& r, std::set<const Record*>& to) {
        if (!to.insert(&r).second) return;
        for (const TemplateArg& a : r.template_args) mention(a.type, to);
        for (const Base& b : r.bases) mention(*b.record, to);
    }

    // What no declaration says: constructors and destructors that nobody wrote, and, for classes of the language's own, those that make or end only this part
    // of an object. And which tables a static library has, as a loaded one gives out only what it is asked for.
    void of_class(size_t index, const Declaration& d, const Record& r, const std::function<void(Line&, const WrapperItem&)>& wrap) {
        if (o_.c) return;
        const Result<RecordTraits> traits = record_traits(*session_, r);
        std::vector<const Function*> structors = structors_[&r];
        for (const FunctionKind kind : {FunctionKind::Constructor, FunctionKind::Destructor}) {
            const Result<const Function*> f = unwritten_structor(*session_, context_, r, kind);
            if (!f) continue;
            structors.push_back(*f);
            const bool trivial = traits && (kind == FunctionKind::Constructor ? traits->default_ctor : traits->dtor).trivial; // need not be called
            if (!trivial && !(traits && traits->abstract && kind == FunctionKind::Constructor)) wrap(line(index, kind == FunctionKind::Constructor ? "unwritten constructor" : "unwritten destructor", d), *f);
        }
        for (const Operator which : {Operator::New, Operator::NewArray, Operator::Delete, Operator::DeleteArray})
            if (const auto memory = allocation(*session_, context_.record(&r), which); memory && memory->owned) // those of a class are declarations
                if (const auto name = symbol_name(*session_, *memory->function, StructorVariant::Complete)) of_run_time_.insert(*name);
        const auto tables = virtual_tables(*session_, r);
        if (!tables || tables->vtables.empty()) return;
        for (const Function* f : structors)
            if (f->access != Access::Private && !f->is_deleted && !f->is_template && !has_virtual_bases(r))
                wrap(line(index, f->kind == FunctionKind::Constructor ? "constructor for a part" : "destructor for a part", d), WrapperItem(f, nullptr, WrapperItem::CallsForPart));
        const auto add = [&](const SpecialSymbol& s) {
            if (const auto name = symbol_name(*session_, s)) tables_.push_back(*name);
        };
        for (const Vtable& t : tables->vtables) {
            add(t.symbol);
            for (const VtableEntry& e : t.entries)
                if (e.kind == VtableEntry::TypeInfo || e.kind == VtableEntry::Function)
                    if (const auto name = symbol_name(*session_, e)) tables_.push_back(*name);
        }
        for (const VbTable& t : tables->vbtables) add(t.symbol);
        for (const ConstructionVtables& t : tables->constructions) add(t.symbol);
    }

    // The text of a part with these lines, whose wrappers then have their names. What cannot be written is declined.
    std::string text_of(const Part& part, const std::vector<Line*>& some) {
        std::lock_guard<std::mutex> hold(asking_);
        std::vector<WrapperItem> items;
        for (const Line* l : some) items.push_back(l->item);
        const Result<Wrappers> text = write_wrappers(*session_, context_, o_.unit, {"headers.hpp"}, items);
        for (size_t i = 0; i < some.size(); ++i) {
            Line& l = *some[i];
            const Result<Wrappers> alone = text && text->items[i] ? Result<Wrappers>(Wrappers()) : write_wrappers(*session_, context_, o_.unit, {"headers.hpp"}, {l.item}); // it may only be there already
            const Result<Wrappers>& its = text && text->items[i] ? text : alone;
            const Result<Wrapper>* const item = !its ? nullptr : &its->items[&its == &text ? i : 0];
            if (!item || !*item) {
                l.leave_out("declined", "wrapper: " + (item ? item->error() : its.error()).message);
                continue;
            }
            const Function& f = *(*item)->function;
            l.wrapper = f.name;
            if (l.linked.empty())
                if (const auto symbol = symbol_name(*session_, f, StructorVariant::Complete)) l.linked = *symbol;
        }
        return text ? (&part == &parts_.front() ? "" : "#define LINKRULE_FREE_ELSEWHERE\n") + text->source : std::string();
    }
    static std::vector<Line*> left_of(const Part& part) {
        std::vector<Line*> left;
        for (Line* l : part.lines)
            if (l->wrapped && !l->suspect) left.push_back(l);
        return left;
    }

    // Which wrapper stands at each line of a text: where it begins, and its name.
    static std::vector<std::pair<unsigned, std::string>> starts_in(llvm::StringRef text) {
        std::vector<std::pair<unsigned, std::string>> starts;
        unsigned number = 0;
        for (auto both = text.split('\n'); !both.first.empty() || !both.second.empty(); both = both.second.split('\n')) {
            ++number;
            if (!both.first.starts_with("extern \"C\" LINKRULE_EXPORT ")) continue;
            const std::string name = both.first.take_until([](char c) { return c == '('; }).rsplit(' ').second.str();
            if (!llvm::StringRef(name).ends_with("_free")) starts.push_back({number, name});
        }
        return starts;
    }

    // Sets suspects aside until the compiler takes the rest. Not again for a text that went through before.
    void compile(Part& part) {
        std::string text = text_of(part, left_of(part));
        const std::string kept = part.file + ".kept";
        if (content(kept) == short_hash(headers_key_ + text) && llvm::sys::fs::exists(part.object)) return;
        llvm::sys::fs::remove(kept);
        std::map<std::string, Line*> by_name;
        for (Line* l : part.lines)
            if (!l->same) by_name[l->wrapper] = l;
        for (bool first = true;; first = false) {
            if (!write(part.file, text)) return void(part.failed = "cannot write " + part.file);
            const bind::Said said = compiler_.compile(part.file, part.object, first_);
            if (said.code == 0) break;
            const bind::Blame blame = bind::blame_in(said);
            if (blame.fault == bind::Fault::Elsewhere) return void(part.failed = compiler_failed(blame.line, part.file));
            if (first) write(part.file + ".said.txt", said.text); // to look at: later ones only repeat some of it
            const auto starts = starts_in(text);
            std::set<Line*> bad;
            for (const bind::Refusal& r : compiler_.refusals(said.text, llvm::sys::path::filename(part.file).str())) {
                const auto behind = std::upper_bound(starts.begin(), starts.end(), r.line, [](unsigned line, const auto& s) { return line < s.first; });
                if (r.line && behind != starts.begin()) bad.insert(by_name.at(std::prev(behind)->second));
            }
            if (bad.empty()) bad = by_halves(part); // the compiler does not say for which one it was: look for those that fail alone
            if (stopped()) return;
            if (bad.empty()) return void(part.failed = part.file + " does not compile, and it is none of its wrappers: " + said.text.substr(0, 900));
            for (Line* l : bad) l->suspect = true;
            text = text_of(part, left_of(part));
        }
        write(kept, short_hash(headers_key_ + text));
    }

    static std::string compiler_failed(const std::string& why, const std::string& file) { return "the compiler did not get through " + file + ", and that says nothing about the library: " + why; }
    // Whether the computer has failed, and then there is no answer about any wrapper: nothing is left out for it, and nothing kept.
    bool stopped() {
        std::lock_guard<std::mutex> hold(failing_);
        return !computer_.empty();
    }

    // The first error of a file with these wrappers alone, or nothing.
    std::string refused(const Part& part, const std::vector<Line*>& some, const std::string& file) {
        if (stopped()) return "";
        bind::Said said{-1, "cannot write"};
        if (write(file, text_of(part, some))) said = compiler_.compile(file, file + ".o", first_);
        std::string why;
        if (const bind::Blame blame = bind::blame_in(said); blame.fault == bind::Fault::Elsewhere) {
            std::lock_guard<std::mutex> hold(failing_);
            computer_ = compiler_failed(blame.line, file);
        } else if (said.code) {
            const auto all = compiler_.refusals(said.text, llvm::sys::path::filename(file).str());
            why = all.empty() ? blame.line : (all[0].in_source ? "" : kInHeaders) + all[0].error;
        }
        llvm::sys::fs::remove(file), llvm::sys::fs::remove(file + ".o");
        return why;
    }

    std::set<Line*> by_halves(const Part& part) {
        const std::string file = part.file + ".half.cc";
        std::set<Line*> bad;
        if (!refused(part, {}, file).empty()) return bad; // it is none of them
        std::vector<std::vector<Line*>> groups{left_of(part)};
        while (!groups.empty()) {
            const std::vector<Line*> g = groups.back();
            groups.pop_back();
            if (g.empty() || refused(part, g, file).empty()) continue;
            if (g.size() == 1) bad.insert(g[0]);
            else {
                const auto half = g.begin() + static_cast<std::ptrdiff_t>(g.size() / 2);
                groups.emplace_back(g.begin(), half), groups.emplace_back(half, g.end());
            }
        }
        return bad;
    }

    // Compiles these parts, and then each suspect by itself: an error inside a template is given once for a file, for whichever wrapper comes to it
    // first, or for one that only names the class. Who is refused, and why, is then the same whatever else stands in the file.
    int compile(const std::vector<Part*>& parts) {
        const auto all = [&](size_t count, const std::string& what, const std::function<void(size_t)>& work) {
            size_t done = 0;
            std::mutex telling;
            each(count, o_.jobs, [&](size_t i) {
                work(i);
                std::lock_guard<std::mutex> hold(telling);
                std::cout << "[" << ++done << "/" << count << "] " << what << std::endl;
            });
        };
        all(parts.size(), "files compiled", [&](size_t i) { compile(*parts[i]); });
        std::vector<std::pair<Part*, Line*>> suspects;
        for (Part* p : parts)
            for (Line* l : p->lines)
                if (l->suspect) suspects.push_back({p, l});
        std::vector<std::string> why(suspects.size());
        all(suspects.size(), "suspects compiled alone", [&](size_t i) { why[i] = refused(*suspects[i].first, {suspects[i].second}, work_ + "/alone-" + std::to_string(i) + ".cc"); });
        if (stopped()) return fail(computer_);
        for (const Part* p : parts)
            if (!p->failed.empty()) return fail(p->failed);
        std::set<Part*> again;
        for (size_t i = 0; i < suspects.size(); ++i) {
            suspects[i].second->suspect = false;
            if (why[i].empty()) again.insert(suspects[i].first);
            else refuse(*suspects[i].second, why[i]);
        }
        const std::vector<Part*> with_more(again.begin(), again.end());
        all(with_more.size(), "files compiled with those that are good", [&](size_t i) { compile(*with_more[i]); });
        if (stopped()) return fail(computer_);
        for (const Part* p : with_more)
            if (!p->failed.empty()) return fail(p->failed);
        for (Part* p : with_more)
            for (Line* l : p->lines)
                if (l->suspect) l->suspect = false, l->leave_out("does not compile", "compiles alone, and not beside the others of " + p->file); // not in refused_: in other company it can stay
        std::string known = headers_key_ + "\n";
        for (const auto& k : refused_) known += k.first + "\t" + k.second + "\n";
        write(work_ + "/refused.txt", known);
        return 0;
    }
    void refuse(Line& l, const std::string& why) {
        l.leave_out("does not compile", why);
        refused_[l.wrapper] = why;
    }

    int compile() {
        if (parts_.empty()) return 0;
        first_ = work_ + "/headers.hpp";
        std::string text = "#ifndef LR_HEADERS\n#define LR_HEADERS\n"; // once, also where a compiler takes the file twice
        for (const std::string& h : o_.headers) text += "#include " + (h[0] == '<' || h[0] == '"' ? h : "<" + h + ">") + "\n";
        text += "#endif\n";
        const std::string kept = first_ + ".kept";
        first_objects_ = compiler_.first_objects(first_);
        if (content(kept) != headers_key_) {
            llvm::sys::fs::remove(kept);
            write(first_, text);
            const bind::Said said = compiler_.precompile(first_);
            if (said.code) return fail("the library's compiler does not take its headers: " + said.text.substr(0, 1500));
            write(kept, headers_key_);
        }
        // What was refused before, by itself, is refused again: the key changes with the compiler, its words and every header.
        const std::string before = content(work_ + "/refused.txt");
        std::map<std::string, std::string> known;
        if (llvm::StringRef(before).starts_with(headers_key_ + "\n"))
            for (auto both = llvm::StringRef(before).split('\n').second.split('\n'); !both.first.empty(); both = both.second.split('\n')) known.insert({both.first.split('\t').first.str(), both.first.split('\t').second.str()});
        std::vector<Part*> parts;
        for (Part& p : parts_) {
            parts.push_back(&p);
            if (known.empty()) continue;
            text_of(p, left_of(p)); // gives them their names
            for (Line* l : p.lines)
                if (const auto k = known.find(l->wrapper); l->wrapped && !l->same && k != known.end()) refuse(*l, k->second);
        }
        return compile(parts);
    }

    // `f` of `A<B<int>>::f<C::D>`
    static std::string last_name(const std::string& name) {
        std::string plain;
        int depth = 0;
        for (const char c : name) {
            if (c == '<') ++depth;
            if (!depth) plain += c;
            if (c == '>' && depth) --depth;
        }
        const size_t at = plain.rfind("::");
        return at == std::string::npos ? plain : plain.substr(at + 2);
    }

    // Until it links: what lacks something is left out, and the rest has to come through.
    int link() {
        bind::Uses uses;
        std::map<std::string, Line*> by_linked, by_symbol;
        for (const Part& p : parts_)
            for (Line* l : p.lines) {
                if (!l->linked.empty() && !l->same) by_linked[l->linked] = l;
                if (!l->symbol.empty()) by_symbol[l->symbol] = l;
            }
        for (const Part& p : parts_)
            if (const auto read = uses.add(p.object); !read) return fail(read.error().message);
        // The global new and delete, and what the type info of a class of the language's own begins with. Two C++ libraries can be loaded, and then the one
        // that the .so uses is not what it was linked with, but what the loader gave it: that of the program, if it has one. dlsym() on the .so finds the other, whose type info
        // the first one's dynamic_cast does not understand. Only an address that the .so itself holds is the right one.
        const Target& target = compiler_.request().target;
        if (o_.c) of_run_time_.clear();
        else if (target.env == Env::Msvc) of_run_time_.insert("??_7type_info@@6B@");
        else
            for (const char* name : {"_ZTVN10__cxxabiv117__class_type_infoE", "_ZTVN10__cxxabiv120__si_class_type_infoE", "_ZTVN10__cxxabiv121__vmi_class_type_infoE"})
                of_run_time_.insert((target.os == OS::MacOS || target.os == OS::IOS ? "_" : "") + std::string(name));
        // LLVM has a malloc of its own. link.exe goes on behind the library that needs something, so the wrappers would get the run time's, and then there are two.
        std::vector<std::string> words = o_.link;
        if (compiler_.request().target.env == Env::Msvc)
            for (const std::string& s : uses.lacking())
                if (s.find_first_of("?@") == std::string::npos && library_.in_static.count(s)) words.push_back("/INCLUDE:" + s);
        bool libraries_are_read = false;
        const std::string file = compiler_.loadable(o_.name), archive = compiler_.archive(o_.name + "-static");
        std::string folder, out, wrappers;
        for (;;) {
            const std::vector<std::string> gives = gives_out();
            if (gives.empty()) return 0;
            if (const int wrong = new_folder(folder)) return wrong;
            out = folder + "/" + file, wrappers = folder + "/" + archive;
            // The wrappers stand behind the library: of an inline function that both have, the linker keeps the one that it sees first, and
            // the library goes on with its own, as its makers compiled it: Jolt, built with /fp:fast, computed otherwise with ours.
            std::vector<std::string> files = o_.libraries, objects;
            for (const Part& p : parts_) objects.push_back(p.object);
            objects.insert(objects.end(), first_objects_.begin(), first_objects_.end());
            if (!parts_.empty()) {
                if (const auto written = bind::write_archive(wrappers, objects); !written) return fail(written.error().message);
                files.push_back(wrappers);
            }
            const bind::Said said = compiler_.link(first_objects_, files, words, out, gives, library_.cxx);
            if (said.code == 0) break;
            std::set<Part*> touched;
            const auto leave_out = [&](Line& l, const std::string& how, const std::string& why) {
                l.leave_out(how, why);
                touched.insert(&parts_[l.part]);
            };
            const std::vector<std::string> named = bind::missing_in(said.text);
            const std::set<std::string> missing(named.begin(), named.end());
            size_t loaded = 0; // MinGW's without -static: a program finds them in the run time's own DLL
            for (const std::string& symbol : missing) {
                loaded += of_run_time_.erase(symbol);
                if (perhaps_.erase(symbol)) loaded += library_.in_static.erase(symbol);
            }
            if (loaded) continue;
            const auto look = [&] {
                for (const std::string& symbol : missing) {
                    const std::set<std::string> direct = uses.leading_to(symbol, true);
                    for (const std::string& by : uses.leading_to(symbol)) {
                        const auto found = by_linked.find(by);
                        if (found == by_linked.end() || !found->second->wrapped) continue;
                        Line& l = *found->second;
                        const std::string bare = llvm::StringRef(symbol).starts_with("__imp_") ? symbol.substr(6) : symbol;
                        // Without a symbol of our own for it: then it is what its wrapper calls, and is called like it.
                        const bool itself = l.symbol.empty() ? direct.count(by) && symbol.find(last_name(l.name)) != std::string::npos : bare == l.symbol;
                        if (itself) leave_out(l, "not in the library", "the library does not have the symbol");
                        else leave_out(l, "does not link", (direct.count(by) ? "" : kInHeaders) + ("needs " + symbol));
                    }
                }
            };
            look();
            if (touched.empty() && !missing.empty() && !libraries_are_read) { // it is a function of the library itself that lacks something
                libraries_are_read = true;
                for (const std::string& f : o_.libraries)
                    if (const auto read = uses.add(f); !read) return fail(read.error().message);
                look();
            }
            // cl gives two templates that differ only in a result that is `auto` one symbol, and its linker refuses a file with both.
            const size_t twice = said.text.find("duplicate COMDAT '");
            if (twice != std::string::npos) {
                const std::string symbol = llvm::StringRef(said.text).drop_front(twice + 18).take_until([](char c) { return c == '\''; }).str();
                const auto found = by_symbol.find(symbol);
                if (found != by_symbol.end() && found->second->wrapped) leave_out(*found->second, "does not link", kInHeaders + ("another function has the same symbol: " + symbol));
            }
            // Clang gives a weak function another default in each object, and Microsoft's linker refuses two: what only names it goes, its symbol stays.
            const size_t weak = said.text.find("conflicting weak extern definition for '");
            if (weak != std::string::npos) {
                const std::string symbol = llvm::StringRef(said.text).drop_front(weak + 40).take_until([](char c) { return c == '\''; }).str();
                for (const std::string& by : uses.leading_to(symbol)) {
                    const auto found = by_linked.find(by);
                    if (found != by_linked.end() && found->second->wrapped) leave_out(*found->second, "does not link", kInHeaders + ("a weak function, which this linker takes from one object only: " + symbol));
                }
            }
            if (touched.empty())
                return fail(missing.empty() ? "the wrappers do not link: " + said.text.substr(0, 1500)
                                            : "the wrappers do not link: " + std::to_string(missing.size()) + " symbols are missing that no wrapper asks for, as " + *missing.begin() + ". Is a library missing behind --link?");
            std::vector<Part*> again(touched.begin(), touched.end());
            if (const int wrong = compile(again)) return wrong; // one can have compiled only thanks to another that is gone
            for (const Part* p : again)
                if (const auto read = uses.add(p->object); !read) return fail(read.error().message);
            std::cout << "linked again without " << missing.size() << " symbols that are nowhere" << std::endl;
        }
        made_.push_back(o_.out + "/" + file);
        if (llvm::sys::fs::copy_file(out, made_.back())) return fail("cannot write " + made_.back());
        if (parts_.empty()) return 0;
        made_.push_back(o_.out + "/" + archive);
        if (llvm::sys::fs::rename(wrappers, made_.back())) return fail("cannot write " + made_.back());
        return 0;
    }

    // Where one call of the linker writes, with all that it puts beside: never over what an earlier one wrote, as Windows refuses that while a virus scanner still reads it.
    int new_folder(std::string& folder) const {
        for (size_t i = 0;; ++i) {
            folder = work_ + "/link-" + std::to_string(i);
            llvm::sys::fs::remove_directories(folder); // what cannot go yet goes the next time
            const std::error_code wrong = llvm::sys::fs::create_directory(folder, /*IgnoreExisting=*/false);
            if (!wrong) return 0;
            if (i == 99) return fail(folder + ": " + wrong.message());
        }
    }

    // What a program finds in the library that it loads: the wrappers, and what it asks a static library for.
    std::vector<std::string> gives_out() const {
        std::set<std::string> all;
        for (const auto& l : lines_) {
            if (l->wrapped) all.insert(l->linked);
            if (l->how == "symbol" && library_.in_static.count(l->symbol)) all.insert(l->symbol);
        }
        for (const std::string& t : tables_)
            if (library_.in_static.count(t)) all.insert(t);
        const std::string mac = compiler_.request().target.os == OS::MacOS ? "_" : "";
        if (!parts_.empty()) all.insert(mac + o_.unit + "_free");
        if (!parts_.empty()) all.insert(of_run_time_.begin(), of_run_time_.end());
        return std::vector<std::string>(all.begin(), all.end());
    }

    // The list, and the numbers.
    int tell() {
        std::string list = "declaration\tkind\thow\tsymbol\twrapper\tname\tat\twhy\n";
        std::map<std::string, std::map<std::string, size_t>> counts;
        const auto plain = [](std::string s) {
            for (char& c : s)
                if (c == '\t' || c == '\n' || c == '\r') c = ' ';
            return s;
        };
        for (const auto& l : lines_) {
            if (l->same && l->same->wrapped) l->wrapped = true;
            else if (l->same) l->leave_out(l->same->how, l->same->why);
            ++counts[l->kind][l->how != "wrapper" && l->wrapped ? l->how + " and wrapper" : l->how];
            list += std::to_string(l->index) + "\t" + l->kind + "\t" + l->how + "\t" + l->symbol + "\t" + (l->wrapped ? l->linked : "") + "\t" + plain(l->name) + "\t" + plain(l->at) + "\t" + plain(l->why) + "\n";
        }
        made_.push_back(o_.out + "/list.txt");
        if (!write(made_.back(), list)) return fail("cannot write " + made_.back());
        for (const auto& kind : counts) {
            told_ += kind.first + ":";
            for (const auto& how : kind.second) told_ += " " + std::to_string(how.second) + " " + how.first + (how.first == kind.second.rbegin()->first ? "\n" : ",");
        }
        return 0;
    }
};
} // namespace

int main(int argc, char** argv) {
    Options options;
    if (const int wrong = take(argc, argv, options)) return wrong > 0 ? wrong : 0;
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX); // a compiler that crashes opens no window. What is started inherits it
    _putenv_s("VSLANG", "1033"); // what cl and its linker say is read here
#else
    setenv("LC_ALL", "C", 1);
#endif
    llvm::SmallString<256> out(options.out);
    llvm::sys::fs::make_absolute(out);
    options.out = llvm::sys::path::convert_to_slash(out);
    if (const std::error_code wrong = llvm::sys::fs::create_directories(options.out + "/work")) return fail(options.out + ": " + wrong.message());
    for (std::string& f : options.libraries)
        if (!llvm::sys::fs::exists(f)) return fail("there is no file " + f);
    const auto compiler = bind::Compiler::ask(options.compiler, options.out + "/work", options.c, options.harmless);
    if (!compiler) return fail(compiler.error().message);
    Binding binding(options, **compiler);
    const int wrong = binding.make();
    if (wrong) binding.take_away();
    return wrong;
}
