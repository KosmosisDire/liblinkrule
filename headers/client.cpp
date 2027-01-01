// A client that knows no C++: LLVM IR that does the steps of a file with a real library. Every address, size, name and call in it comes from
// liblinkrule's answers about the headers. headers/real.py compiles it, links it with the library and compares what it prints.
//
//   # a comment. Words end at spaces; `...` is one word, too. A name of a function is the reader's, with its parameters if there are several:
//   # `sf::Vector2<int>::length` or `compress(Bytef *, uLongf *, const Bytef *, uLong)`
//   room NAME TYPE [COUNT]       memory with zeros for so many of a type of the headers, or of char int long i64 u64 float double ptr
//   set PLACE VALUE
//   call FUNCTION VALUE...       of a member function, constructor or destructor the first is the object
//   call NAME = FUNCTION VALUE...
//   fail FUNCTION VALUE...       it has to throw a std::exception, whose text is printed
//   end PLACE                    its destructor
//   print VALUE                  integers as they are, floating point by its bits
//   text VALUE [LENGTH]          the characters there
//   repeat N ... end
//   let NAME = VALUE + VALUE     also - and min; addresses are numbers here
//   copy VALUE VALUE COUNT       bytes, to the first address from the second
//   derive NAME CLASS ... end    an object of a class of the client's own, derived from CLASS, which holds only these:
//   method FUNCTION NAME... ... end   the steps of an override and its parameters. `room NAME result` in it is for what it returns, by
//   give VALUE                   the last step
// PLACE: a name, also that of a variable in the library, with .fields and .NUMBER for elements; a pointer or reference is followed. VALUE: a number, "text", null, sizeof:TYPE, a constant of the headers, a PLACE, or &PLACE.
#include <cctype>
#include <cstring>
#include <fstream>
#include <list>
#include <set>
#include <sstream>
#include <stdexcept>

#include "headers/arguments.hpp"
#include "linkrule/abi.hpp"
#include "linkrule/wrappers.hpp"
#include "src/records.hpp"
#include "src/spelling.hpp"
#include "verify/check.hpp"

using namespace linkrule;

namespace {

struct Wrong : std::runtime_error {
    using std::runtime_error::runtime_error;
};
template <class T> const T& need(const Result<T>& r, const std::string& what) {
    if (!r) throw Wrong(what + ": " + r.error().message);
    return *r;
}

std::string quoted(const std::string& s) {
    static const char digits[] = "0123456789ABCDEF";
    std::string out;
    for (const unsigned char c : s) {
        if (c < 32 || c > 126 || c == '"' || c == '\\') out += std::string("\\") + digits[c >> 4] + digits[c & 15];
        else out += static_cast<char>(c);
    }
    return "\"" + out + "\"";
}

// Without what people and our own spelling write differently.
std::string plain(std::string s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == ' ') continue;
        if (s.compare(i, 2, "::") == 0 && (i == 0 || !(std::isalnum(static_cast<unsigned char>(s[i - 1])) || s[i - 1] == '_' || s[i - 1] == '>'))) {
            ++i;
            continue;
        }
        if (s.compare(i, 5, "__1::") == 0 && out.size() >= 5 && out.compare(out.size() - 5, 5, "std::") == 0) { // libc++'s inline namespace
            i += 4;
            continue;
        }
        out += s[i];
    }
    return out;
}

class Client {
public:
    Client(Context& context, const Headers& headers, const Session& session) : c_(context), headers_(headers), session_(session), abi_(session.abi()) {
        for (const Declaration& d : headers.declarations) {
            for (const Declaration::Constant& k : d.constants) constants_[d.name.substr(0, scope_end(d.name)) + k.name] = constants_[d.name + "::" + k.name] = constants_[k.name] = k.value;
            if (d.kind == Declaration::Variable && d.value.kind == Value::Integer) constants_[d.name] = d.value.integer;
        }
        for (const Macro& m : headers.macros)
            if (m.value.kind == Value::Integer) constants_[m.name] = m.value.integer;
            else if (m.value.kind == Value::String) texts_[m.name] = m.value.text;
    }

    void read(std::istream& in) {
        std::vector<std::vector<std::string>> lines;
        for (std::string line; std::getline(in, line);) lines.push_back(words(line));
        run(lines, 0, lines.size());
    }

    std::string mistake; // planted, for the self-test
    unsigned printed = 0;    // lines, if it is known here:
    bool in_methods = false; // nobody knows how often the library calls a method that prints
    std::vector<WrapperItem> wrapped;

    // After the wrappers are written: which each of them became is only known then, so the steps are read twice.
    const Wrappers* wrappers = nullptr;

    std::string ir() const {
        std::string prelude = verify::llvm_prelude();
        for (size_t at; (at = prelude.find("external global")) != std::string::npos;) {
            prelude.replace(at, 15, "global");
            const size_t end = prelude.find(']', at);
            prelude.insert(end + 1, " zeroinitializer");
        }
        const std::string taken = "declare void @lr_taken()";
        prelude.replace(prelude.find(taken), taken.size(), "define void @lr_taken() {\n  ret void\n}");
        return prelude + "declare i32 @printf(ptr, ...)\ndeclare i32 @fflush(ptr)\ndeclare void @exit(i32)\n@.int = private constant [6 x i8] c\"%lld\\0A\\00\"\n@.bits = private constant [9 x i8] c\"%016llx\\0A\\00\"\n"
               "@.text = private constant [6 x i8] c\"%.*s\\0A\\00\"\n@.threw = private constant [27 x i8] c\"threw in step %d: %.*s\\0A\\00\\00\\00\\00\"\n" +
               globals_ + calls_.llvm + handlers_ + "define i32 @main() {\n" + body_ + "  ret i32 0\n}\n";
    }

private:
    struct Place {
        std::string address; // an operand of type ptr
        QualType type;
        bool constant = false; // no place, but the value itself, of the type
    };
    struct Var {
        std::string address;
        QualType type;
        uint64_t count;
    };

    // `std::ios_base::in` can be that of a base.
    std::map<std::string, uint64_t>::const_iterator constant(const std::string& word) const {
        auto k = constants_.find(word);
        const size_t last = scope_end(word);
        for (const Declaration& d : headers_.declarations) {
            if (k != constants_.end() || last < 3) break;
            if (d.kind != Declaration::Class || !d.model || d.name != word.substr(0, last - 2)) continue;
            for (const Base& b : d.model->record->bases)
                for (const Declaration& of : headers_.declarations)
                    if (k == constants_.end() && of.kind == Declaration::Class && of.model && of.model->record == b.record) k = constant(of.name + "::" + word.substr(last));
        }
        return k;
    }

    static size_t scope_end(const std::string& name) {
        int depth = 0; // the arguments of templates have scopes of their own
        for (size_t i = name.size(); i-- > 1;) {
            const size_t before = name.find_last_not_of("<>=-", i); // operator<, operator->
            const bool op = before != std::string::npos && before >= 7 && name.compare(before - 7, 8, "operator") == 0;
            if (name[i] == '>' && !op) ++depth;
            else if (name[i] == '<' && !op && depth) --depth;
            else if (name[i] == ':' && name[i - 1] == ':' && !depth) return i + 1;
        }
        return 0;
    }

    static std::vector<std::string> words(const std::string& line) {
        std::vector<std::string> all;
        for (size_t i = 0; i < line.size();) {
            if (line[i] == ' ' || line[i] == '\r') { ++i; continue; }
            if (line[i] == '#') break;
            if (line[i] == '`') {
                const size_t end = line.find('`', i + 1);
                all.push_back(line.substr(i + 1, end - i - 1));
                i = end == std::string::npos ? line.size() : end + 1;
            } else if (line[i] == '"') {
                std::string s = "\"";
                for (++i; i < line.size() && line[i] != '"'; ++i) {
                    if (line[i] == '\\' && i + 1 < line.size()) s += line[++i] == 'n' ? '\n' : line[i];
                    else s += line[i];
                }
                ++i;
                all.push_back(s);
            } else {
                const size_t end = std::min(line.find(' ', i), line.size());
                std::string word = line.substr(i, end - i);
                if (!word.empty() && word.back() == '\r') word.pop_back();
                all.push_back(word);
                i = end;
            }
        }
        return all;
    }

    void run(const std::vector<std::vector<std::string>>& lines, size_t from, size_t to) {
        for (size_t i = from; i < to; ++i) {
            if (lines[i].empty()) continue;
            if (lines[i][0] == "repeat") {
                const size_t end = block_end(lines, i);
                for (int n = std::stoi(lines[i].at(1)); n > 0; --n) run(lines, i + 1, end);
                i = end;
                continue;
            }
            line_ = i + 1;
            try {
                if (lines[i][0] == "derive") {
                    const size_t end = block_end(lines, i);
                    derive(lines, i, end);
                    i = end;
                } else {
                    step(lines[i]);
                }
            } catch (const Wrong& e) {
                if (std::string(e.what()).compare(0, 12, "step in line") == 0) throw; // of a method
                throw Wrong("step in line " + std::to_string(line_) + ": " + e.what());
            } catch (const std::exception& e) {
                throw Wrong("step in line " + std::to_string(line_) + ": " + e.what());
            }
        }
    }

    void count_line() {
        ++printed;
        in_methods |= inside_.function != nullptr;
    }

    // To the `end` of the block that begins at `from`.
    static size_t block_end(const std::vector<std::vector<std::string>>& lines, size_t from) {
        size_t depth = 1;
        for (size_t i = from + 1; i < lines.size(); ++i) {
            if (lines[i].empty()) continue;
            const std::string& w = lines[i][0];
            if (w == "repeat" || w == "derive" || w == "method") ++depth;
            else if (w == "end" && lines[i].size() == 1 && --depth == 0) return i;
        }
        throw Wrong("a block without an end");
    }

    // ---- Classes of the client's own

    void derive(const std::vector<std::vector<std::string>>& lines, size_t from, size_t to) {
        const std::string& name = lines[from].at(1);
        const Record& base = *type_named(lines[from].at(2)).type->record;
        Record& r = *c_.new_record();
        r.name = "client_" + name;
        r.tag = Tag::Class;
        r.complete = true;
        Base b;
        b.record = &base;
        r.bases.push_back(b);
        std::map<const Function*, size_t> bodies;
        for (size_t i = from + 1; i < to; ++i) {
            if (lines[i].empty()) continue;
            if (lines[i][0] != "method") throw Wrong("only methods are in a class");
            Function& f = *c_.new_function();
            f = *function(lines[i].at(1)).model->function;
            f.scope = c_.scope_of(&r);
            f.is_pure = f.is_inline = false;
            f.is_virtual = true;
            r.methods.push_back(&f);
            bodies[&f] = i;
            i = block_end(lines, i);
        }
        const VirtualTables& tables = kept_.emplace_back(need(virtual_tables(session_, r), "the tables of " + name));
        const SizeAlign size = size_of(c_.record(&r));
        const std::string object = memory(size.size, size.align);
        vars_[name] = {object, c_.record(&r), 1};
        // The base comes first, then our tables over its own.
        const Declaration* const constructor = structor(base, FunctionKind::Constructor);
        call(constructor ? *constructor : unwritten(base, FunctionKind::Constructor), "the constructor of the base", {name}, "", false, true);
        for (const Vtable& t : tables.vtables) {
            std::string entries;
            std::vector<VtableEntry> all = t.entries;
            if (mistake == "slots_swapped" && all.size() > 3) std::swap(all[all.size() - 3], all[all.size() - 2]);
            for (const VtableEntry& e : all) {
                std::string entry = "null";
                if (e.kind == VtableEntry::VcallOffset || e.kind == VtableEntry::VbaseOffset || e.kind == VtableEntry::OffsetToTop) {
                    entry = "inttoptr (i64 " + std::to_string(e.value) + " to ptr)";
                } else if (e.kind == VtableEntry::Function && (bodies.count(e.function) || e.function->kind == FunctionKind::Destructor)) {
                    if (!e.this_way.empty() || !e.result_way.empty()) throw Wrong("a thunk");
                    entry = handler(e, bodies.count(e.function) ? bodies[e.function] : 0, lines);
                } else if (e.kind == VtableEntry::Function) {
                    const std::string symbol = need(symbol_name(session_, e), "what a table holds");
                    entry = external(symbol); // of a DLL the stub, and of an inline function what the constructor's wrapper brings
                } // no type info: only dynamic_cast and typeid would ask for it
                entries += (entries.empty() ? "ptr " : ", ptr ") + entry;
            }
            const std::string table = "@table" + std::to_string(count_++);
            globals_ += table + " = internal constant [" + std::to_string(t.entries.size()) + " x ptr] [" + entries + "]\n";
            say("store ptr getelementptr (i8, ptr " + table + ", i64 " + std::to_string(-t.entries.front().offset) + "), ptr " + moved(object, t.vptr_offset));
        }
    }

    // A function for a table: the one of the llvm check that is called, with our steps in the middle. Line 0: a destructor that does nothing.
    std::string handler(const VtableEntry& e, size_t at, const std::vector<std::vector<std::string>>& lines) {
        const Function& f = *e.function;
        const CallPlan plan = need(call_plan(session_, f, e.variant, {}), f.name);
        const LlvmCall how = need(llvm_call(session_, *f.type, plan), f.name);
        const size_t before = calls_.llvm.size();
        const std::string give = trampoline(*f.type, plan, how), id = give.substr(give.find("_give_") + 6), own = "@client_" + id;
        const std::string asked = "call void @lr_taken()";
        calls_.llvm.replace(calls_.llvm.find(asked, before), asked.size(), "call void " + own + "()");

        std::string outside;
        outside.swap(body_);
        const std::map<std::string, Var> outer = vars_;
        const std::string self = line("load ptr, ptr " + slot("lr_taken_at", 65 * 8));
        if (plan.returns_this) say("store ptr " + self + ", ptr " + slot("lr_taken_at", 69 * 8));
        const Inside before_this = inside_;
        inside_ = {&f, &plan, &how};
        for (size_t i = 0; at && i < f.type->params.size(); ++i) {
            const std::string& name = lines[at].at(2 + i);
            const QualType type = f.type->params[i];
            bool by_address = false, from_addresses = false;
            for (const LlvmValue& p : how.params) {
                if (p.arg != i || (p.what != LlvmValue::Address && p.what != LlvmValue::Value)) continue;
                by_address |= p.what == LlvmValue::Address || p.byval;
                from_addresses |= p.type.kind == LlvmType::Pointer;
            }
            const std::string room = from_addresses ? slot("lr_taken_at", i * 8) : slot("lr_taken_room", i * 64);
            if (by_address) {
                vars_[name] = {line("load ptr, ptr " + room), type, 1};
                continue;
            }
            const uint64_t size = is_reference(type) ? 8 : size_of(type).size; // a later call of the client would use the room again
            const std::string here = memory(size, 16);
            say("call void @llvm.memcpy.p0.p0.i64(ptr " + here + ", ptr " + room + ", i64 " + std::to_string(size) + ", i1 false)");
            vars_[name] = {here, type, 1};
        }
        if (at) run(lines, at + 1, block_end(lines, at));
        inside_ = before_this;
        vars_ = outer;
        handlers_ += "define void " + own + "() {\n" + body_ + "  ret void\n}\n";
        body_.swap(outside);
        return "@lr_take_" + id;
    }

    void give(Place v) {
        const CallPlan& plan = *inside_.plan;
        const QualType type = inside_.function->type->result;
        if (mistake == "answer_dropped") {
            const SizeAlign s = size_of(v.type);
            v.address = memory(s.size, s.align); // zeros
        }
        if (plan.result.mode == ArgPlan::Pointer) return put(v, type, line("load ptr, ptr " + slot("lr_taken_at", 64 * 8)));
        const LlvmValue& first = inside_.how->result.at(0);
        const std::string to = first.type.kind == LlvmType::Pointer ? slot("lr_taken_at", first.arg * 8) : slot("lr_taken_room", 64 * 64);
        if (is_reference(type)) say("store ptr " + address(v, type.type->element) + ", ptr " + to);
        else put(v, type, to);
    }

    void step(const std::vector<std::string>& w) {
        const std::string& what = w[0];
        if (what == "room") {
            const QualType type = w.at(2) == "result" && inside_.function ? inside_.function->type->result : type_named(w[2]);
            const uint64_t count = w.size() > 3 ? std::stoull(w[3]) : 1;
            vars_[w[1]] = {memory(size_of(type).size * count, size_of(type).align), type, count};
        } else if (what == "set") {
            const Place to = place(w.at(1));
            put(value(w.at(2)), to.type, to.address);
        } else if (what == "call" || what == "fail") {
            const bool named = w.size() > 2 && w[2] == "=";
            call(w.at(named ? 3 : 1), std::vector<std::string>(w.begin() + (named ? 4 : 2), w.end()), named ? w[1] : "", what == "fail");
        } else if (what == "let") {
            const std::string a = wide(value(w.at(3))), b = wide(value(w.at(5))), op = w[4];
            if (op != "+" && op != "-" && op != "min") throw Wrong("no such operator: " + op);
            const std::string n = op == "min" ? line("call i64 @llvm.umin.i64(i64 " + a + ", i64 " + b + ")") : line((op == "+" ? "add i64 " : "sub i64 ") + a + ", " + b);
            const std::string at = memory(8, 8); // a new one, so that the old value could be read
            say("store i64 " + n + ", ptr " + at);
            vars_[w.at(1)] = {at, c_.scalar(TypeKind::LongLong), 1};
        } else if (what == "copy") {
            const std::string to = as_pointer(value(w.at(1))), from = as_pointer(value(w.at(2)));
            say("call void @llvm.memcpy.p0.p0.i64(ptr " + to + ", ptr " + from + ", i64 " + wide(value(w.at(3))) + ", i1 false)");
        } else if (what == "give") {
            if (!inside_.function) throw Wrong("outside of a method");
            give(value(w.at(1)));
        } else if (what == "end") {
            const Place p = place(w.at(1));
            if (p.type.type->kind != TypeKind::Record) throw Wrong("no class");
            const Record* r = p.type.type->record;
            const bool own = r->name.compare(0, 7, "client_") == 0 && !r->scope; // it has nothing but its base
            if (own) r = r->bases[0].record;
            call(destructor(*r), "the destructor", {w[1]}, "", false, own);
        } else if (what == "print") {
            const Place v = value(w.at(1));
            const TypeKind k = plain_kind(v.type);
            count_line();
            if (k == TypeKind::Float) say("call i32 (ptr, ...) @printf(ptr @.bits, i64 " + line("zext i32 " + load(v, "i32") + " to i64") + ")");
            else if (k == TypeKind::Double) say("call i32 (ptr, ...) @printf(ptr @.bits, i64 " + load(v, "i64") + ")");
            else say("call i32 (ptr, ...) @printf(ptr @.int, i64 " + wide(v) + ")");
        } else if (what == "text") {
            const std::string at = as_pointer(value(w.at(1)));
            const std::string length = w.size() > 2 ? line("trunc i64 " + wide(value(w[2])) + " to i32") : "-1";
            count_line();
            say("call i32 (ptr, ...) @printf(ptr @.text, i32 " + length + ", ptr " + at + ")");
        } else {
            throw Wrong("no such step: " + what);
        }
    }

    // ---- The text

    std::string line(const std::string& code) {
        const std::string name = "%v" + std::to_string(count_++);
        body_ += "  " + name + " = " + code + "\n";
        return name;
    }
    void say(const std::string& code) {
        body_ += "  " + code + "\n";
        if (code.find("@printf(") != std::string::npos) body_ += "  call i32 @fflush(ptr null)\n"; // so that a crash later loses no line
    }
    std::string memory(uint64_t size, uint64_t align) {
        const std::string name = "@m" + std::to_string(count_++);
        globals_ += name + " = internal global [" + std::to_string(std::max<uint64_t>(size, 1)) + " x i8] zeroinitializer, align " + std::to_string(std::max<uint64_t>(align, 16)) + "\n";
        return name;
    }
    std::string moved(const std::string& address, uint64_t offset) {
        return offset ? line("getelementptr i8, ptr " + address + ", i64 " + std::to_string(offset)) : address;
    }
    std::string literal(const std::string& text) {
        const std::string name = "@t" + std::to_string(count_++);
        globals_ += name + " = private constant [" + std::to_string(text.size() + 1) + " x i8] c" + quoted(text + std::string(1, '\0')) + "\n";
        return name;
    }

    // ---- Types and values

    struct SizeAlign { uint64_t size, align; };
    SizeAlign size_of(QualType t) const {
        const auto l = need(session_.records().size_of(t), "a size");
        return {l.size, l.align};
    }
    // An enumeration as its integer.
    static TypeKind plain_kind(QualType t) {
        return t.type->kind == TypeKind::Enum ? plain_kind(t.type->enumeration->underlying) : t.type->kind;
    }
    static bool is_pointer(QualType t) { return t.type->kind == TypeKind::Pointer || t.type->kind == TypeKind::NullPtr || is_reference(t); }

    QualType type_named(const std::string& name) {
        static const std::map<std::string, TypeKind> simple = {{"char", TypeKind::Char}, {"int", TypeKind::Int}, {"long", TypeKind::Long}, {"i64", TypeKind::LongLong},
                                                               {"u64", TypeKind::ULongLong}, {"float", TypeKind::Float}, {"double", TypeKind::Double}};
        const auto s = simple.find(name);
        if (s != simple.end()) return c_.scalar(s->second);
        if (name == "ptr") return c_.pointer(c_.scalar(TypeKind::Void));
        for (const Declaration& d : headers_.declarations)
            if ((d.kind == Declaration::Class || d.kind == Declaration::Typedef || d.kind == Declaration::Enumeration) && plain(d.name) == plain(name)) return need(d.model, name).type;
        throw Wrong("no type " + name);
    }

    Place place(const std::string& path) {
        size_t at = std::min(path.find('.'), path.size());
        const auto known = vars_.find(path.substr(0, at));
        const Var v = known == vars_.end() ? library_variable(path.substr(0, at)) : known->second;
        Place p{v.address, v.type};
        if (v.count > 1) p.type = c_.array(p.type, v.count);
        if (is_reference(p.type)) p = {line("load ptr, ptr " + p.address), p.type.type->element}; // it stands for what it leads to
        while (at < path.size()) {
            const size_t next = std::min(path.find('.', at + 1), path.size());
            const std::string name = path.substr(at + 1, next - at - 1);
            at = next;
            if (std::isdigit(static_cast<unsigned char>(name[0]))) { // of an array, or behind a pointer
                const QualType one = p.type.type->element;
                p = {moved(as_pointer(p), std::stoull(name) * size_of(one).size), one};
                continue;
            }
            if (is_pointer(p.type)) p = {line("load ptr, ptr " + p.address), p.type.type->element};
            if (p.type.type->kind != TypeKind::Record) throw Wrong("no class in front of ." + name);
            if (name == "*") continue;
            uint64_t offset = 0;
            const Field* const f = field(*p.type.type->record, name, offset);
            if (!f) throw Wrong("no field " + name);
            p = {moved(p.address, offset + (mistake == "field_further" ? size_of(f->type).size : 0)), f->type};
        }
        return p;
    }
    Var library_variable(const std::string& name) {
        for (const Declaration& d : headers_.declarations) {
            if (d.kind != Declaration::Variable || plain(d.name) != plain(name)) continue;
            const QualType type = need(d.model, name).variable->type;
            if (d.symbol != Declaration::InLibrary) throw Wrong(name + " is not in the library, and a client does not wrap variables yet");
            const std::string symbol = need(symbol_name(session_, *d.model->variable), name);
            return {d.dll_import ? line("load ptr, ptr " + external(symbol, "__imp_")) : external(symbol), type, 1};
        }
        throw Wrong("no variable " + name);
    }
    const Field* field(const Record& r, const std::string& name, uint64_t& offset) {
        const RecordLayout l = need(record_layout(session_, r), r.name);
        for (size_t i = 0; i < r.fields.size(); ++i) {
            const uint64_t at = offset + l.field_bit_offsets[i] / 8;
            if (r.fields[i].name == name && !r.fields[i].is_bitfield) return offset = at, &r.fields[i];
            if (!r.fields[i].name.empty() || r.fields[i].type.type->kind != TypeKind::Record) continue;
            uint64_t inner = at;
            if (const Field* const f = field(*r.fields[i].type.type->record, name, inner)) return offset = inner, f;
        }
        for (size_t i = 0; i < r.bases.size(); ++i) {
            uint64_t inner = offset + l.base_offsets[i];
            if (const Field* const f = field(*r.bases[i].record, name, inner)) return offset = inner, f;
        }
        return nullptr;
    }

    Place value(const std::string& word) {
        if (word[0] == '"') return {literal(word.substr(1)), c_.pointer(c_.scalar(TypeKind::Char)), true};
        if (word == "null") return {"null", c_.pointer(c_.scalar(TypeKind::Void)), true};
        if (word[0] == '&') {
            const Place p = place(word.substr(1));
            return {p.address, c_.pointer(p.type), true};
        }
        if (std::isdigit(static_cast<unsigned char>(word[0])) || (word[0] == '-' && word.size() > 1)) {
            if (word.find_first_of(".") == std::string::npos) return {std::to_string(std::stoll(word, nullptr, 0)), c_.scalar(TypeKind::LongLong), true};
            std::ostringstream bits;
            const double d = std::stod(word);
            uint64_t n;
            std::memcpy(&n, &d, sizeof n);
            bits << "0x" << std::hex << std::uppercase;
            bits.width(16);
            bits.fill('0');
            bits << n;
            return {bits.str(), c_.scalar(TypeKind::Double), true};
        }
        if (word.compare(0, 7, "sizeof:") == 0) return {std::to_string(size_of(type_named(word.substr(7))).size), c_.scalar(TypeKind::LongLong), true};
        const std::string first = word.substr(0, word.find('.'));
        if (!vars_.count(first)) {
            const auto k = constant(word);
            if (k != constants_.end()) return {std::to_string(static_cast<int64_t>(k->second)), c_.scalar(TypeKind::LongLong), true};
            const auto t = texts_.find(word);
            if (t != texts_.end()) return {literal(t->second), c_.pointer(c_.scalar(TypeKind::Char)), true};
        }
        return place(word);
    }

    std::string load(const Place& v, const std::string& type) {
        if (!v.constant) return line("load " + type + ", ptr " + v.address + ", align 1");
        return type == "i64" && v.type.type->kind == TypeKind::Double ? line("bitcast double " + v.address + " to i64") : v.address;
    }
    // An integer as 64 bits; an address, too.
    std::string wide(const Place& v) {
        if (is_pointer(v.type)) return line("ptrtoint ptr " + as_pointer(v) + " to i64");
        if (v.constant) return v.address;
        const TypeKind k = plain_kind(v.type);
        const uint64_t bits = size_of(v.type).size * 8;
        if (k < TypeKind::Bool || k > TypeKind::ULongLong) throw Wrong("no integer");
        const std::string n = load(v, "i" + std::to_string(bits));
        const bool sign = k == TypeKind::SChar || (k == TypeKind::Char && abi_.facts.char_signed) || k == TypeKind::Short || k == TypeKind::Int || k == TypeKind::Long || k == TypeKind::LongLong;
        return bits == 64 ? n : line((sign ? "sext i" : "zext i") + std::to_string(bits) + " " + n + " to i64");
    }
    // An array is its address, as in C.
    std::string as_pointer(const Place& v) {
        if (v.type.type->kind == TypeKind::Array || v.constant) return v.address;
        if (!is_pointer(v.type)) return line("inttoptr i64 " + wide(v) + " to ptr"); // what `let` made
        return line("load ptr, ptr " + v.address);
    }

    void put(const Place& v, QualType type, const std::string& to) {
        const TypeKind k = plain_kind(type);
        if (is_pointer(type)) return say("store ptr " + as_pointer(v) + ", ptr " + to);
        if (k == TypeKind::Float || k == TypeKind::Double) {
            const TypeKind from = plain_kind(v.type);
            if (from != TypeKind::Float && from != TypeKind::Double) throw Wrong("no floating point number");
            const char* const names[] = {"float", "double"};
            std::string n = load(v, names[from == TypeKind::Double]);
            if (from != k) n = line(std::string(from == TypeKind::Double ? "fptrunc double " : "fpext float ") + n + " to " + names[k == TypeKind::Double]);
            return say(std::string("store ") + names[k == TypeKind::Double] + " " + n + ", ptr " + to + ", align 1");
        }
        const uint64_t size = size_of(type).size;
        if (k >= TypeKind::Bool && k <= TypeKind::ULongLong) {
            const std::string n = wide(v), bits = std::to_string(size * 8);
            return say("store i" + bits + " " + (size == 8 ? n : line("trunc i64 " + n + " to i" + bits)) + ", ptr " + to + ", align 1");
        }
        if (v.constant || size_of(v.type).size != size) throw Wrong("a value of another type");
        say("call void @llvm.memcpy.p0.p0.i64(ptr " + to + ", ptr " + v.address + ", i64 " + std::to_string(size) + ", i1 false)");
    }

    // Where a value of this type is, for whoever wants its address: the place itself, or a new one for a number.
    std::string address(const Place& v, QualType type) {
        if (v.type.type->kind == TypeKind::Record && type.type->kind == TypeKind::Record && v.type.type->record != type.type->record) {
            uint64_t offset = 0;
            if (!base(*v.type.type->record, type.type->record, offset)) throw Wrong("not of this class");
            return moved(v.address, offset);
        }
        if (!v.constant && plain_kind(v.type) == plain_kind(type)) return v.address;
        if (!v.constant && is_pointer(v.type) && !is_pointer(type)) return as_pointer(v); // a reference that a call gave
        const SizeAlign s = size_of(type);
        const std::string at = memory(s.size, s.align);
        put(v, type, at);
        return at;
    }

    bool base(const Record& r, const Record* wanted, uint64_t& offset) {
        if (&r == wanted) return true;
        const RecordLayout l = need(record_layout(session_, r), r.name);
        for (size_t i = 0; i < r.bases.size(); ++i) {
            uint64_t inner = offset + l.base_offsets[i];
            if (base(*r.bases[i].record, wanted, inner)) return offset = inner, true;
        }
        return false;
    }

    // ---- Calls

    std::string spelled(std::string type) {
        std::string behind;
        for (bool more = true; more;) {
            while (!type.empty() && type.back() == ' ') type.pop_back();
            while (!type.empty() && type.front() == ' ') type.erase(0, 1);
            more = false;
            for (const std::string part : {"&", "*", " const"})
                if (type.size() > part.size() && type.compare(type.size() - part.size(), part.size(), part) == 0) {
                    type.erase(type.size() - part.size());
                    behind = plain(part) + behind;
                    more = true;
                }
        }
        for (const Declaration& d : headers_.declarations)
            if (d.kind == Declaration::Typedef && d.model && plain(d.name) == plain(type)) return plain(Speller(SpellingPlace{"", "", true, true}).type(d.model->type)) + behind;
        return plain(type) + behind;
    }

    // `f<int>` is `f<int, 0>`, too: libraries differ in the arguments that have a default.
    static bool is_called(const std::string& name, const std::string& wanted) {
        return name == wanted || (wanted.back() == '>' && name.compare(0, wanted.size() - 1, wanted, 0, wanted.size() - 1) == 0 && name.size() > wanted.size() && name[wanted.size() - 1] == ',');
    }

    const Declaration& function(const std::string& name) {
        const size_t open = name.back() == ')' ? parameters_at(name) : std::string::npos;
        const std::string bare = plain(name.substr(0, open));
        std::string params;
        if (open != std::string::npos) { // each as we spell it: the steps may use a typedef
            int depth = 0;
            for (size_t i = open + 1, from = i; i < name.size(); ++i) {
                if (name[i] == '<' || name[i] == '(') ++depth;
                if ((name[i] == ',' && !depth) || i + 1 == name.size()) {
                    params += (params.empty() ? "(" : ",") + spelled(name.substr(from, i - from));
                    from = i + 1;
                } else if (name[i] == '>' || name[i] == ')') {
                    --depth;
                }
            }
            params += ")";
        }
        std::vector<const Declaration*> found;
        std::string all;
        // `std::string::size`: a class may be named by a typedef.
        const Record* self = nullptr;
        const std::string last = bare.substr(scope_end(bare));
        for (const Declaration& d : headers_.declarations)
            if (d.kind == Declaration::Typedef && d.model && d.model->type.type->kind == TypeKind::Record && plain(d.name) + "::" + last == bare) self = d.model->type.type->record;
        for (const Declaration& d : headers_.declarations) {
            if (d.kind != Declaration::Function || (!is_called(plain(d.name), bare) && !(self && d.model && d.model->function->scope && d.model->function->scope->record == self && (d.model->function->kind == FunctionKind::Constructor ? self->name : d.model->function->name) == last))) continue;
            if (!d.model) {
                all += " (declined: " + d.model.error().message + ")";
                continue;
            }
            Speller s(SpellingPlace{"", "", true, true});
            FunctionType type = *d.model->function->type;
            for (QualType& p : type.params) p.quals = QualNone;
            const std::string text = plain(s.params(type) + "");
            all += " " + text;
            if (params.empty() || text == params) found.push_back(&d);
        }
        if (found.size() == 2) { // as C++ does with an object that is not const
            const auto is_const = [](const Declaration* d) { return (d->model->function->type->this_quals & QualConst) != 0; };
            if (is_const(found[0]) != is_const(found[1])) found.erase(found.begin() + (is_const(found[0]) ? 0 : 1));
        }
        if (all.empty()) // what the steps may have meant
            for (const Declaration& d : headers_.declarations)
                if (d.kind == Declaration::Function && plain(d.name).compare(0, bare.find('<', scope_end(bare)), bare, 0, bare.find('<', scope_end(bare))) == 0) all += " " + d.name + ";";
        if (found.size() != 1) throw Wrong((found.empty() ? "no function " : "several functions ") + name + ":" + all);
        return *found[0];
    }
    static size_t parameters_at(const std::string& name) {
        int depth = 0;
        for (size_t i = name.size(); i-- > 0;)
            if (name[i] == ')') ++depth;
            else if (name[i] == '(' && --depth == 0) return i;
        return std::string::npos;
    }

    std::string walked(std::string at, const PointerWay& way) {
        for (const PointerStep& s : way) {
            if (s.kind == PointerStep::Add) {
                at = line("getelementptr i8, ptr " + at + ", i64 " + std::to_string(s.offset));
                continue;
            }
            const std::string from = s.kind == PointerStep::AddLoaded ? line("load ptr, ptr " + at) : at, type = "i" + std::to_string(s.size * 8);
            std::string n = line("load " + type + ", ptr " + line("getelementptr i8, ptr " + from + ", i64 " + std::to_string(s.offset)));
            if (s.size != 8) n = line("sext " + type + " " + n + " to i64");
            if (s.kind == PointerStep::SubStored) n = line("sub i64 0, " + n);
            at = line("getelementptr i8, ptr " + at + ", i64 " + n);
        }
        return at;
    }

    static std::string slot(const char* room, uint64_t offset) { return "getelementptr (i8, ptr @" + std::string(room) + ", i64 " + std::to_string(offset) + ")"; }

    // The function through the trampoline of the llvm check, which takes everything from two rooms.
    std::string trampoline(const FunctionType& type, const CallPlan& plan, const LlvmCall& how) {
        const std::string id = "s" + std::to_string(trampolines_++);
        verify::add_llvm(id, plan, type.params.size(), how, calls_);
        return "@lr_give_" + id;
    }

    std::string external(const std::string& symbol, const char* prefix = "") {
        const std::string name = "@\"\\01" + std::string(prefix) + symbol + "\"";
        if (declared_.insert(name).second) globals_ += *prefix ? name + " = external global ptr\n" : "declare void " + name + "()\n";
        return name;
    }

    // The destructor, or the constructor without parameters, that the headers have.
    const Declaration* structor(const Record& r, FunctionKind kind) const {
        for (const Declaration& d : headers_.declarations)
            if (d.kind == Declaration::Function && d.model && d.model->function->kind == kind && d.model->function->scope && d.model->function->scope->record == &r && d.model->function->type->params.empty()) return &d;
        return nullptr;
    }
    // That of the headers, or the one that nobody wrote.
    const Declaration& destructor(const Record& r) {
        const Declaration* const d = structor(r, FunctionKind::Destructor);
        return d ? *d : unwritten(r, FunctionKind::Destructor);
    }
    const Declaration& unwritten(const Record& r, FunctionKind kind) {
        for (const Declaration& d : made_)
            if (d.model->function->scope->record == &r && d.model->function->kind == kind) return d;
        Function& f = *c_.new_function();
        f.kind = kind;
        f.scope = c_.scope_of(&r);
        FunctionType type;
        type.result = c_.scalar(TypeKind::Void);
        f.type = c_.function(type)->function;
        Declaration::Model m;
        m.function = &f;
        made_.push_back(Declaration{Declaration::Function, r.name, "", 0, false, true, false, Declaration::InUsers, {}, {}, {}, m});
        return made_.back();
    }

    void call(const std::string& name, const std::vector<std::string>& words, const std::string& result, bool fails) {
        const Record* const r = without_constructor(name);
        call(r ? unwritten(*r, FunctionKind::Constructor) : function(name), name, words, result, fails);
    }
    // The class, if this names a constructor and nobody wrote any.
    const Record* without_constructor(const std::string& name) const {
        const Record* r = nullptr;
        for (const Declaration& d : headers_.declarations)
            if (d.kind == Declaration::Class && d.model && plain(d.name + "::" + d.model->record->name) == plain(name)) r = d.model->record;
        for (const Declaration& d : headers_.declarations)
            if (r && d.kind == Declaration::Function && d.model && d.model->function->kind == FunctionKind::Constructor && d.model->function->scope->record == r) return nullptr;
        return r;
    }
    void call(const Declaration& d, const std::string& name, const std::vector<std::string>& words, const std::string& result, bool fails,
              bool part = false) {
        const Function& f = *d.model->function;
        const bool on_object = f.kind == FunctionKind::Constructor || f.kind == FunctionKind::Destructor || f.kind == FunctionKind::Method || f.kind == FunctionKind::Conversion;
        if (words.size() != f.type->params.size() + on_object) throw Wrong(name + " takes " + std::to_string(f.type->params.size() + on_object) + " values");
        // First all values: working one out may need the memory of another call.
        const Function* made = &f;
        ResultLayout room;
        if (fails || d.symbol != Declaration::InLibrary) {
            const auto known = numbers_.emplace(std::make_pair(&f, part), wrapped.size());
            if (known.second) wrapped.push_back(WrapperItem(&f, nullptr, part ? WrapperItem::CallsForPart : WrapperItem::Calls));
            const size_t number = known.first->second;
            if (!wrappers) { // the first time, only what they are is asked for
                if (!result.empty()) vars_[result] = {memory(1, 1), f.type->result, 1};
                return;
            }
            const Wrapper& w = need(wrappers->items.at(number), name);
            made = w.function;
            room = w.result;
        }
        const bool wraps = made != &f;
        StructorCall structor;
        if (!wraps && (f.kind == FunctionKind::Constructor || f.kind == FunctionKind::Destructor)) {
            structor = need(structor_call(session_, *f.scope->record, f.kind, part ? ObjectRole::Base : ObjectRole::Complete), name);
            if (structor.leaves_virtual_bases) throw Wrong(name + " leaves the virtual bases to the caller, which a client does not do yet");
        }
        const size_t before = wraps ? 1 + on_object : 0; // parameters of a wrapper that are not the function's
        const FunctionType& type = *made->type;
        const CallPlan plan = need(call_plan(session_, *made, structor.variant, {}), name);
        const LlvmCall how = need(llvm_call(session_, type, plan), name);
        const std::string self = on_object ? address(value(words[0]), c_.record(f.scope->record)) : "";
        std::string out;
        if (wraps) {
            out = memory(room.size, room.align);
            const auto give = [&](size_t at, const std::string& address) { // an address that is a plain parameter
                for (const LlvmValue& p : how.params)
                    if (p.arg == at) say("store ptr " + address + ", ptr " + (p.type.kind == LlvmType::Pointer ? slot("lr_given_at", at * 8) : slot("lr_given_room", at * 64)));
            };
            give(0, out);
            if (on_object) give(1, self);
        } else {
            if (on_object) say("store ptr " + moved(self, static_cast<uint64_t>(structor.this_offset)) + ", ptr " + slot("lr_given_at", 65 * 8));
            if (structor.most_derived >= 0) say("store i64 " + std::to_string(structor.most_derived) + ", ptr " + slot("lr_given_at", 67 * 8));
            if (plan.result.mode == ArgPlan::Pointer) {
                const SizeAlign s = size_of(type.result);
                out = memory(s.size, std::max<uint64_t>(s.align, plan.result.temporary_align));
                say("store ptr " + out + ", ptr " + slot("lr_given_at", 64 * 8));
            }
        }
        for (size_t i = 0; i < f.type->params.size(); ++i) {
            const Place v = value(words[i + on_object]);
            const QualType wanted = f.type->params[i], passed = type.params[i + before];
            const size_t at = i + before;
            bool by_address = is_reference(wanted) || (is_pointer(passed) && !is_pointer(wanted));
            bool from_addresses = false; // which room the trampoline takes it from
            for (const LlvmValue& p : how.params) {
                if (p.arg != at || (p.what != LlvmValue::Address && p.what != LlvmValue::Value)) continue;
                by_address |= p.what == LlvmValue::Address || p.byval;
                from_addresses |= p.type.kind == LlvmType::Pointer;
            }
            const std::string to = from_addresses ? slot("lr_given_at", at * 8) : slot("lr_given_room", at * 64);
            if (by_address) say("store ptr " + address(v, is_reference(wanted) ? wanted.type->element : wanted) + ", ptr " + to);
            else put(v, mistake == "float_widened" && plain_kind(passed) == TypeKind::Float ? c_.scalar(TypeKind::Double) : passed, to);
        }
        std::string target;
        if (f.is_virtual && !wraps && f.kind != FunctionKind::Destructor) { // by the object's table, as C++ does
            const VirtualCall v = need(virtual_call(session_, *f.scope->record, &f), name);
            target = line("load ptr, ptr " + moved(line("load ptr, ptr " + walked(self, v.to_vptr)), static_cast<uint64_t>(v.slot)));
            say("store ptr " + walked(self, v.to_this) + ", ptr " + slot("lr_given_at", 65 * 8));
        } else {
            const std::string symbol = need(symbol_name(session_, *made, structor.variant), name);
            target = d.dll_import && !wraps ? line("load ptr, ptr " + external(symbol, "__imp_")) : external(symbol);
        }
        say("call void " + trampoline(type, plan, how) + "(ptr " + target + ")");

        if (wraps) {
            const std::string state = line("load i32, ptr " + moved(out, room.state_offset));
            const std::string wrong = line("icmp " + std::string(fails ? "ne" : "eq") + " i32 " + state + ", " + std::to_string(fails ? room.exception_state : room.value_state));
            const std::string n = std::to_string(count_++);
            say("br i1 " + wrong + (fails ? ", label %other" : ", label %fine") + n + (fails ? ", label %fine" : ", label %other") + n);
            const auto thrown = [&](const std::string& format) {
                const std::string text = line("load ptr, ptr " + moved(out, room.text_offset)), length = line("load i32, ptr " + moved(out, room.length_offset));
                say("call i32 (ptr, ...) @printf(ptr " + format + "i32 " + length + ", ptr " + text + ")");
            };
            body_ += "other" + n + ":\n";
            if (fails) say("call i32 (ptr, ...) @printf(ptr @.int, i64 -1)");
            else thrown("@.threw, i32 " + std::to_string(line_) + ", ");
            say("call void @exit(i32 3)");
            say("unreachable");
            body_ += "fine" + n + ":\n";
            if (fails) thrown("@.text, "), count_line();
            out = moved(out, room.value_offset);
        } else if (plan.returns_this || plan.result.mode == ArgPlan::Ignore) {
            out.clear();
        } else if (plan.result.mode == ArgPlan::Direct && !result.empty()) {
            const SizeAlign s = size_of(type.result);
            out = memory(s.size, s.align);
            const bool pointer = how.result.size() == 1 && how.result[0].type.kind == LlvmType::Pointer;
            say("call void @llvm.memcpy.p0.p0.i64(ptr " + out + ", ptr " + (pointer ? slot("lr_given_at", how.result[0].arg * 8) : slot("lr_given_room", 64 * 64)) + ", i64 " +
                std::to_string(s.size) + ", i1 false)");
        }
        if (result.empty()) return;
        if (f.type->result.type->kind == TypeKind::Void) throw Wrong(name + " returns nothing");
        vars_[result] = {out, f.type->result, 1};
    }

    Context& c_;
    const Headers& headers_;
    const Session& session_;
    const Abi& abi_;
    std::map<std::string, uint64_t> constants_;
    std::map<std::string, std::string> texts_;
    std::map<std::string, Var> vars_;
    std::set<std::string> declared_;
    std::map<std::pair<const Function*, bool>, size_t> numbers_; // in `wrapped`
    std::list<Declaration> made_;
    std::list<VirtualTables> kept_;
    struct Inside { // the method whose steps these are
        const Function* function;
        const CallPlan* plan;
        const LlvmCall* how;
    } inside_ = {nullptr, nullptr, nullptr};
    std::string handlers_;
    verify::Program calls_;
    std::string globals_ = "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\ndeclare i64 @llvm.umin.i64(i64, i64)\n", body_;
    unsigned count_ = 0, trampolines_ = 0;
    size_t line_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    Arguments arguments;
    if (const int wrong = arguments.take(argc, argv, {"--steps", "--out", "--mistake", "--saved"})) return wrong > 0 ? wrong : 0;
    arguments.request.macros = true;
    Context context;
    const Result<Headers> headers = read_headers(context, arguments.request, arguments.texts["--saved"]);
    if (!headers) return std::cerr << headers.error().message << "\n", 1;
    const Result<Abi> abi = make_abi(arguments.request.target);
    if (!abi) return std::cerr << abi.error().message << "\n", 2;
    const Session session(*abi);
    const std::string out = arguments.texts["--out"];
    std::ifstream file(arguments.texts["--steps"]);
    std::stringstream steps;
    steps << file.rdbuf();
    try {
        Client first(context, *headers, session);
        std::istringstream once(steps.str()), again(steps.str());
        first.read(once);
        const Result<Wrappers> text = write_wrappers(session, context, "lr", arguments.request.headers, first.wrapped);
        if (!first.wrapped.empty()) {
            if (!text) throw Wrong("wrappers: " + text.error().message);
            std::ofstream(out + ".cpp", std::ios::binary) << text->source;
        }
        Client client(context, *headers, session);
        client.mistake = arguments.texts["--mistake"];
        client.wrappers = &*text;
        client.read(again);
        std::ofstream(out + ".ll", std::ios::binary) << client.ir();
        std::cout << "{\"lines\": " << (client.in_methods ? "null" : std::to_string(client.printed)) << ", \"wrappers\": " << client.wrapped.size() << "}\n";
    } catch (const std::exception& e) {
        return std::cerr << e.what() << "\n", 1;
    }
    return 0;
}
