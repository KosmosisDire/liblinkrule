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
//   print VALUE                  integers as they are, floating point by its bits
//   text VALUE [LENGTH]          the characters there
//   repeat N ... end
// PLACE: a name with .fields and .NUMBER for elements; a pointer or reference is followed. VALUE: a number, "text", null, sizeof:TYPE, a constant of the headers, a PLACE, or &PLACE.
#include <cctype>
#include <cstring>
#include <fstream>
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
        if (s.compare(i, 2, "::") == 0 && (i == 0 || !(std::isalnum(static_cast<unsigned char>(s[i - 1])) || s[i - 1] == '_' || s[i - 1] == '>' || s[i - 1] == ' '))) {
            ++i;
            continue;
        }
        out += s[i];
    }
    return out;
}

class Client {
public:
    Client(Context& context, const Headers& headers, const Abi& abi) : c_(context), headers_(headers), abi_(abi) {
        for (const Declaration& d : headers.declarations) {
            for (const Declaration::Constant& k : d.constants) constants_[d.name.substr(0, scope_end(d.name)) + k.name] = constants_[k.name] = k.value;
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

    unsigned printed = 0;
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
        return prelude + "declare i32 @printf(ptr, ...)\ndeclare void @exit(i32)\n@.int = private constant [6 x i8] c\"%lld\\0A\\00\"\n@.bits = private constant [9 x i8] c\"%016llx\\0A\\00\"\n"
               "@.text = private constant [6 x i8] c\"%.*s\\0A\\00\"\n@.threw = private constant [27 x i8] c\"threw in step %d: %.*s\\0A\\00\\00\\00\\00\"\n" +
               globals_ + calls_.llvm + "define i32 @main() {\n" + body_ + "  ret i32 0\n}\n";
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

    static size_t scope_end(const std::string& name) {
        const size_t at = name.rfind("::");
        return at == std::string::npos ? 0 : at + 2;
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
                size_t end = i + 1, depth = 1;
                for (; end < to; ++end)
                    if (!lines[end].empty() && (lines[end][0] == "repeat" ? ++depth : lines[end][0] == "end" ? --depth : 1) == 0) break;
                for (int n = std::stoi(lines[i].at(1)); n > 0; --n) run(lines, i + 1, end);
                i = end;
                continue;
            }
            line_ = i + 1;
            try {
                step(lines[i]);
            } catch (const std::exception& e) {
                throw Wrong("step in line " + std::to_string(line_) + ": " + e.what());
            }
        }
    }

    void step(const std::vector<std::string>& w) {
        const std::string& what = w[0];
        if (what == "room") {
            const QualType type = type_named(w.at(1 + 1));
            const uint64_t count = w.size() > 3 ? std::stoull(w[3]) : 1;
            vars_[w[1]] = {memory(size_of(type).size * count, size_of(type).align), type, count};
        } else if (what == "set") {
            const Place to = place(w.at(1));
            put(value(w.at(2)), to.type, to.address);
        } else if (what == "call" || what == "fail") {
            const bool named = w.size() > 2 && w[2] == "=";
            call(w.at(named ? 3 : 1), std::vector<std::string>(w.begin() + (named ? 4 : 2), w.end()), named ? w[1] : "", what == "fail");
        } else if (what == "print") {
            const Place v = value(w.at(1));
            const TypeKind k = plain_kind(v.type);
            ++printed;
            if (k == TypeKind::Float) say("call i32 (ptr, ...) @printf(ptr @.bits, i64 " + line("zext i32 " + load(v, "i32") + " to i64") + ")");
            else if (k == TypeKind::Double) say("call i32 (ptr, ...) @printf(ptr @.bits, i64 " + load(v, "i64") + ")");
            else say("call i32 (ptr, ...) @printf(ptr @.int, i64 " + wide(v) + ")");
        } else if (what == "text") {
            const std::string at = as_pointer(value(w.at(1)));
            const std::string length = w.size() > 2 ? line("trunc i64 " + wide(value(w[2])) + " to i32") : "-1";
            ++printed;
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
    void say(const std::string& code) { body_ += "  " + code + "\n"; }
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
        Records all(abi_);
        const auto l = need(all.size_of(t), "a size");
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
        const auto v = vars_.find(path.substr(0, at));
        if (v == vars_.end()) throw Wrong("no variable " + path.substr(0, at));
        Place p{v->second.address, v->second.type};
        if (v->second.count > 1) p.type = c_.array(p.type, v->second.count);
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
            p = {moved(p.address, offset), f->type};
        }
        return p;
    }
    const Field* field(const Record& r, const std::string& name, uint64_t& offset) {
        const RecordLayout l = need(record_layout(abi_, r), r.name);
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
            const auto k = constants_.find(word);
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
        const bool sign = k == TypeKind::SChar || k == TypeKind::Char || k == TypeKind::Short || k == TypeKind::Int || k == TypeKind::Long || k == TypeKind::LongLong;
        return bits == 64 ? n : line((sign ? "sext i" : "zext i") + std::to_string(bits) + " " + n + " to i64");
    }
    // An array is its address, as in C.
    std::string as_pointer(const Place& v) {
        if (v.type.type->kind == TypeKind::Array || v.constant) return v.address;
        if (!is_pointer(v.type)) throw Wrong("no pointer");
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
        if (!v.constant && plain_kind(v.type) == plain_kind(type)) return v.address;
        if (!v.constant && is_pointer(v.type) && !is_pointer(type)) return as_pointer(v); // a reference that a call gave
        const SizeAlign s = size_of(type);
        const std::string at = memory(s.size, s.align);
        put(v, type, at);
        return at;
    }

    // ---- Calls

    const Declaration& function(const std::string& name) const {
        const size_t open = name.back() == ')' ? parameters_at(name) : std::string::npos;
        const std::string bare = plain(name.substr(0, open)), params = open == std::string::npos ? "" : plain(name.substr(open));
        std::vector<const Declaration*> found;
        std::string all;
        for (const Declaration& d : headers_.declarations) {
            if (d.kind != Declaration::Function || plain(d.name) != bare) continue;
            if (!d.model) {
                all += " (declined: " + d.model.error().message + ")";
                continue;
            }
            Speller s(SpellingPlace{"", "", true, true});
            FunctionType type = *d.model->function->type;
            for (QualType& p : type.params) p.quals = QualNone;
            const std::string text = plain(s.params(type) + (type.this_quals & QualConst ? "const" : ""));
            all += " " + text;
            if (params.empty() || text == params) found.push_back(&d);
        }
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

    static std::string slot(const char* room, uint64_t offset) { return "getelementptr (i8, ptr @" + std::string(room) + ", i64 " + std::to_string(offset) + ")"; }

    // The function through the trampoline of the llvm check, which takes everything from two rooms.
    std::string trampoline(const FunctionType& type, const CallPlan& plan, const LlvmCall& how) {
        const std::string id = "s" + std::to_string(trampolines_++);
        verify::add_llvm(id, plan, type.params.size(), how, calls_);
        return "@lr_give_" + id;
    }

    void call(const std::string& name, const std::vector<std::string>& words, const std::string& result, bool fails) {
        const Declaration& d = function(name);
        const Function& f = *d.model->function;
        const bool on_object = f.kind == FunctionKind::Constructor || f.kind == FunctionKind::Destructor || f.kind == FunctionKind::Method || f.kind == FunctionKind::Conversion;
        if (words.size() != f.type->params.size() + on_object) throw Wrong(name + " takes " + std::to_string(f.type->params.size() + on_object) + " values");
        // First all values: working one out may need the memory of another call.
        const Function* made = &f;
        ResultLayout room;
        if (fails || d.symbol != Declaration::InLibrary) {
            const size_t number = wrapped.size();
            wrapped.push_back(&f);
            if (!wrappers) { // the first time, only what they are is asked for
                if (!result.empty()) vars_[result] = {memory(1, 1), f.type->result, 1};
                return;
            }
            const Wrapper& w = need(wrappers->items.at(number), name);
            made = w.function;
            room = w.result;
        }
        const bool wraps = made != &f;
        const size_t before = wraps ? 1 + on_object : 0; // parameters of a wrapper that are not the function's
        const FunctionType& type = *made->type;
        const CallPlan plan = need(call_plan(abi_, *made, StructorVariant::Complete, {}), name);
        const LlvmCall how = need(llvm_call(abi_, type, plan), name);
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
            if (on_object) say("store ptr " + self + ", ptr " + slot("lr_given_at", 65 * 8));
            say("store i64 1, ptr " + slot("lr_given_at", 67 * 8)); // the most derived class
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
            else put(v, passed, to);
        }
        std::string target = "@\"\\01" + (d.dll_import && !wraps ? "__imp_" : std::string()) + need(symbol_name(abi_, *made, StructorVariant::Complete), name) + "\"";
        if (declared_.insert(target).second) globals_ += d.dll_import && !wraps ? target + " = external global ptr\n" : "declare void " + target + "()\n";
        if (d.dll_import && !wraps) target = line("load ptr, ptr " + target);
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
            if (fails) thrown("@.text, "), ++printed;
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
    const Abi& abi_;
    std::map<std::string, uint64_t> constants_;
    std::map<std::string, std::string> texts_;
    std::map<std::string, Var> vars_;
    std::set<std::string> declared_;
    verify::Program calls_;
    std::string globals_ = "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\n", body_;
    unsigned count_ = 0, trampolines_ = 0;
    size_t line_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    Arguments arguments;
    if (const int wrong = arguments.take(argc, argv, {"--steps", "--out"})) return wrong > 0 ? wrong : 0;
    arguments.request.macros = true;
    Context context;
    const Result<Headers> headers = read_headers(context, arguments.request);
    if (!headers) return std::cerr << headers.error().message << "\n", 1;
    const Result<Abi> abi = make_abi(arguments.request.target);
    if (!abi) return std::cerr << abi.error().message << "\n", 2;
    const std::string out = arguments.texts["--out"];
    std::ifstream file(arguments.texts["--steps"]);
    std::stringstream steps;
    steps << file.rdbuf();
    try {
        Client first(context, *headers, *abi);
        std::istringstream once(steps.str()), again(steps.str());
        first.read(once);
        const Result<Wrappers> text = write_wrappers(*abi, context, "lr", arguments.request.headers, first.wrapped);
        if (!first.wrapped.empty()) {
            if (!text) throw Wrong("wrappers: " + text.error().message);
            std::ofstream(out + ".cpp", std::ios::binary) << text->source;
        }
        Client client(context, *headers, *abi);
        client.wrappers = &*text;
        client.read(again);
        std::ofstream(out + ".ll", std::ios::binary) << client.ir();
        std::cout << "{\"lines\": " << client.printed << ", \"wrappers\": " << client.wrapped.size() << "}\n";
    } catch (const std::exception& e) {
        return std::cerr << e.what() << "\n", 1;
    }
    return 0;
}
