// A client that knows no C++: LLVM IR that does the steps of a file with a real library. Every address, size, name and call in it comes from
// liblinkrule's answers about the headers, by its C interface (linkrule.h) alone. headers/real.py compiles it, links it with the library and compares what it prints.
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
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>

#include "headers/arguments.hpp"
#include "linkrule/linkrule.h"
#include "verify/check.hpp"

namespace {

struct Wrong : std::runtime_error {
    using std::runtime_error::runtime_error;
};
template <class T> struct List {
    const T* first;
    size_t count;
    const T* begin() const { return first; }
    const T* end() const { return first + count; }
};
template <class T> List<T> list(const T* first, size_t count) { return {first, count}; }

// ---- add_llvm() of the llvm check takes the C++ structs. They are filled from those of C and nothing else, field by field.

linkrule::Part cxx(const lr_part& p) {
    return {static_cast<linkrule::Part::Place>(p.place), static_cast<linkrule::RegClass>(p.reg_class), p.reg, p.stack_offset, p.value_offset, p.size,
            static_cast<linkrule::Part::Extend>(p.extend), p.extend_to};
}
linkrule::ArgPlan cxx(const lr_arg_plan& a) {
    linkrule::ArgPlan to;
    to.mode = static_cast<linkrule::ArgPlan::Mode>(a.mode);
    for (const lr_part& p : list(a.parts, a.part_count)) to.parts.push_back(cxx(p));
    to.temporary_align = a.temporary_align;
    to.temporary_size = a.temporary_size;
    to.callee_destroys = a.callee_destroys;
    return to;
}
linkrule::CallPlan cxx(const lr_call_plan& p) {
    linkrule::CallPlan to;
    for (const lr_hidden_arg& h : list(p.hidden, p.hidden_count)) to.hidden.push_back({static_cast<linkrule::CallPlan::Hidden>(h.what), cxx(h.part)});
    for (const lr_arg_plan& a : list(p.args, p.arg_count)) to.args.push_back(cxx(a));
    to.result = cxx(p.result);
    to.returns_this = p.returns_this;
    to.stack_size = p.stack_size;
    to.stack_used = p.stack_used;
    to.stack_align = p.stack_align;
    to.callee_pops = p.callee_pops;
    to.set_vector_count = p.set_vector_count;
    return to;
}
linkrule::LlvmValue cxx(const lr_llvm_value& v) {
    return {static_cast<linkrule::LlvmValue::What>(v.what), v.arg, {static_cast<linkrule::LlvmType::Kind>(v.type.kind), v.type.bits}, v.count, v.offset,
            v.size, v.align, static_cast<linkrule::Part::Extend>(v.extend), v.inreg, v.sret, v.byval};
}
linkrule::LlvmCall cxx(const lr_llvm_call& c) {
    linkrule::LlvmCall to;
    to.conv = static_cast<linkrule::LlvmCall::Conv>(c.conv);
    for (const lr_llvm_value& v : list(c.params, c.param_count)) to.params.push_back(cxx(v));
    to.variadic = c.variadic;
    to.fixed = c.fixed;
    for (const lr_llvm_value& v : list(c.result, c.result_count)) to.result.push_back(cxx(v));
    return to;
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

// What the session made for the client, which reads its steps twice.
struct Made {
    std::map<std::string, const lr_derived_class*> classes;
    std::map<std::pair<const lr_record_id*, lr_function_kind>, lr_declaration> structors;
};

class Client {
public:
    Client(lr_session* session, const lr_headers& headers, Made& made) : s_(session), declarations_(list(headers.declarations, headers.declaration_count)), made_(made) {
        for (const lr_declaration& d : declarations_) {
            const std::string name = d.name;
            for (const lr_constant& k : list(d.constants, d.constant_count)) constants_[name.substr(0, scope_end(name)) + k.name] = constants_[name + "::" + k.name] = constants_[k.name] = k.value;
            if (d.kind == LR_DECLARATION_VARIABLE && d.value.kind == LR_VALUE_INTEGER) constants_[name] = d.value.integer;
        }
        for (const lr_macro& m : list(headers.macros, headers.macro_count))
            if (m.value.kind == LR_VALUE_INTEGER) constants_[m.name] = m.value.integer;
            else if (m.value.kind == LR_VALUE_STRING) texts_[m.name].assign(m.value.text, m.value.text_length);
    }

    void read(std::istream& in) {
        std::vector<std::vector<std::string>> lines;
        for (std::string line; std::getline(in, line);) lines.push_back(words(line));
        run(lines, 0, lines.size());
    }

    std::string mistake; // planted, for the self-test
    unsigned printed = 0;    // lines, if it is known here:
    bool in_methods = false; // nobody knows how often the library calls a method that prints
    std::vector<lr_wrapper_item> wrapped;

    // After the wrappers are written: which each of them became is only known then, so the steps are read twice.
    const lr_wrappers* wrappers = nullptr;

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
    // ---- Asking the library

    // What a function gives by its last parameter.
    template <class T, class... Takes, class... Args> T ask(const std::string& what, lr_status (*function)(lr_session*, Takes...), Args... args) const {
        T out;
        if (function(s_, args..., &out) != LR_OK) throw Wrong(what + ": " + lr_message(s_));
        return out;
    }
    const lr_type_view& look(lr_qual_type t) const { return *lr_type(s_, t.type); }
    const lr_record_view& look(const lr_record_id* r) const { return *lr_record(s_, r); }
    const lr_function_view& look(const lr_function_id* f) const { return *lr_function(s_, f); }
    const lr_record_id* class_of(const lr_function_view& f) const { return f.scope ? lr_scope(s_, f.scope)->record : nullptr; }
    lr_qual_type scalar(lr_type_kind kind) const { return {lr_scalar_type(s_, kind), 0}; }
    lr_qual_type pointer(lr_qual_type to) const { return {lr_pointer_type(s_, to), 0}; }
    lr_qual_type type_of(const lr_record_id* r) const { return {lr_record_type(s_, r), 0}; }
    static const lr_declaration& declared(const lr_declaration& d) {
        if (d.status != LR_OK) throw Wrong(std::string(d.name) + ": " + d.message);
        return d;
    }
    const lr_call_plan& plan_of(const lr_function_id* f, lr_structor_variant variant, const std::string& name) const {
        return *ask<const lr_call_plan*>(name, lr_function_call_plan, f, variant, nullptr, 0);
    }
    const lr_llvm_call& llvm_of(const lr_function_view& f, const lr_call_plan& plan, const std::string& name) const {
        return *ask<const lr_llvm_call*>(name, lr_llvm_call_of, f.type.id, &plan);
    }

    struct Place {
        std::string address; // an operand of type ptr
        lr_qual_type type;
        bool constant = false; // no place, but the value itself, of the type
    };
    struct Var {
        std::string address;
        lr_qual_type type;
        uint64_t count;
    };

    // `std::ios_base::in` can be that of a base.
    std::map<std::string, uint64_t>::const_iterator constant(const std::string& word) const {
        auto k = constants_.find(word);
        const size_t last = scope_end(word);
        for (const lr_declaration& d : declarations_) {
            if (k != constants_.end() || last < 3) break;
            if (d.kind != LR_DECLARATION_CLASS || d.status != LR_OK || d.name != word.substr(0, last - 2)) continue;
            for (const lr_base& b : list(look(d.record).bases, look(d.record).base_count))
                for (const lr_declaration& of : declarations_)
                    if (k == constants_.end() && of.kind == LR_DECLARATION_CLASS && of.record == b.record) k = constant(std::string(of.name) + "::" + word.substr(last));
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
        const lr_record_id* const base = look(type_named(lines[from].at(2))).record;
        std::vector<const lr_function_id*> replaced;
        std::vector<size_t> at;
        for (size_t i = from + 1; i < to; ++i) {
            if (lines[i].empty()) continue;
            if (lines[i][0] != "method") throw Wrong("only methods are in a class");
            replaced.push_back(function(lines[i].at(1)).function);
            at.push_back(i);
            i = block_end(lines, i);
        }
        const lr_derived_class*& own = made_.classes[name];
        if (!own) own = ask<const lr_derived_class*>(name, lr_derived_class_of, ("client_" + name).c_str(), base, replaced.data(), replaced.size());
        std::map<const lr_function_id*, size_t> bodies;
        for (size_t i = 0; i < at.size(); ++i) bodies[own->functions[i]] = at[i];
        const lr_virtual_tables& tables = *ask<const lr_virtual_tables*>("the tables of " + name, lr_virtual_tables_of, own->record);
        const lr_size_align size = size_of(type_of(own->record));
        const std::string object = memory(size.size, size.align);
        vars_[name] = {object, type_of(own->record), 1};
        // The base comes first, then our tables over its own.
        call(structor(base, LR_FUNCTION_CONSTRUCTOR), "the constructor of the base", {name}, "", false, true);
        for (const lr_vtable& t : list(tables.vtables, tables.vtable_count)) {
            std::string entries;
            std::vector<lr_vtable_entry> all(t.entries, t.entries + t.entry_count);
            if (mistake == "slots_swapped" && all.size() > 3) std::swap(all[all.size() - 3], all[all.size() - 2]);
            for (const lr_vtable_entry& e : all) {
                std::string entry = "null";
                if (e.kind == LR_ENTRY_VCALL_OFFSET || e.kind == LR_ENTRY_VBASE_OFFSET || e.kind == LR_ENTRY_OFFSET_TO_TOP) {
                    entry = "inttoptr (i64 " + std::to_string(e.value) + " to ptr)";
                } else if (e.kind == LR_ENTRY_FUNCTION && (bodies.count(e.function) || look(e.function).kind == LR_FUNCTION_DESTRUCTOR)) {
                    if (e.this_way_count || e.result_way_count) throw Wrong("a thunk");
                    entry = handler(e, bodies.count(e.function) ? bodies[e.function] : 0, lines);
                } else if (e.kind == LR_ENTRY_FUNCTION) {
                    entry = external(ask<const char*>("what a table holds", lr_vtable_entry_symbol, e.id)); // of a DLL the stub, and of an inline function what the constructor's wrapper brings
                } // no type info: only dynamic_cast and typeid would ask for it
                entries += (entries.empty() ? "ptr " : ", ptr ") + entry;
            }
            const std::string table = "@table" + std::to_string(count_++);
            globals_ += table + " = internal constant [" + std::to_string(t.entry_count) + " x ptr] [" + entries + "]\n";
            say("store ptr getelementptr (i8, ptr " + table + ", i64 " + std::to_string(-t.entries[0].offset) + "), ptr " + moved(object, t.vptr_offset));
        }
    }

    // A function for a table: the one of the llvm check that is called, with our steps in the middle. Line 0: a destructor that does nothing.
    std::string handler(const lr_vtable_entry& e, size_t at, const std::vector<std::vector<std::string>>& lines) {
        const lr_function_view& f = look(e.function);
        const lr_call_plan& plan = plan_of(e.function, e.variant, f.name);
        const lr_llvm_call& how = llvm_of(f, plan, f.name);
        const size_t before = calls_.llvm.size();
        const std::string give = trampoline(f, plan, how), id = give.substr(give.find("_give_") + 6), own = "@client_" + id;
        const std::string asked = "call void @lr_taken()";
        calls_.llvm.replace(calls_.llvm.find(asked, before), asked.size(), "call void " + own + "()");

        std::string outside;
        outside.swap(body_);
        const std::map<std::string, Var> outer = vars_;
        const std::string self = line("load ptr, ptr " + slot("lr_taken_at", 65 * 8));
        if (plan.returns_this) say("store ptr " + self + ", ptr " + slot("lr_taken_at", 69 * 8));
        const Inside before_this = inside_;
        inside_ = {&f, &plan, &how};
        for (size_t i = 0; at && i < f.type.param_count; ++i) {
            const std::string& name = lines[at].at(2 + i);
            const lr_qual_type type = f.type.params[i];
            bool by_address = false, from_addresses = false;
            for (const lr_llvm_value& p : list(how.params, how.param_count)) {
                if (p.arg != i || (p.what != LR_LLVM_ADDRESS && p.what != LR_LLVM_VALUE)) continue;
                by_address |= p.what == LR_LLVM_ADDRESS || p.byval;
                from_addresses |= p.type.kind == LR_LLVM_POINTER;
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
        const lr_call_plan& plan = *inside_.plan;
        const lr_qual_type type = inside_.function->type.result;
        if (mistake == "answer_dropped") {
            const lr_size_align s = size_of(v.type);
            v.address = memory(s.size, s.align); // zeros
        }
        if (plan.result.mode == LR_MODE_POINTER) return put(v, type, line("load ptr, ptr " + slot("lr_taken_at", 64 * 8)));
        if (!inside_.how->result_count) throw Wrong("the method returns nothing");
        const lr_llvm_value& first = inside_.how->result[0];
        const std::string to = first.type.kind == LR_LLVM_POINTER ? slot("lr_taken_at", first.arg * 8) : slot("lr_taken_room", 64 * 64);
        if (is_reference(type)) say("store ptr " + address(v, look(type).element) + ", ptr " + to);
        else put(v, type, to);
    }

    void step(const std::vector<std::string>& w) {
        const std::string& what = w[0];
        if (what == "room") {
            const lr_qual_type type = w.at(2) == "result" && inside_.function ? inside_.function->type.result : type_named(w[2]);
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
            vars_[w.at(1)] = {at, scalar(LR_TYPE_LONG_LONG), 1};
        } else if (what == "copy") {
            const std::string to = as_pointer(value(w.at(1))), from = as_pointer(value(w.at(2)));
            say("call void @llvm.memcpy.p0.p0.i64(ptr " + to + ", ptr " + from + ", i64 " + wide(value(w.at(3))) + ", i1 false)");
        } else if (what == "give") {
            if (!inside_.function) throw Wrong("outside of a method");
            give(value(w.at(1)));
        } else if (what == "end") {
            const Place p = place(w.at(1));
            const lr_record_id* r = look(p.type).record;
            if (!r) throw Wrong("no class");
            const bool own = std::string(look(r).name).compare(0, 7, "client_") == 0 && !look(r).scope; // it has nothing but its base
            if (own) r = look(r).bases[0].record;
            call(structor(r, LR_FUNCTION_DESTRUCTOR), "the destructor", {w[1]}, "", false, own);
        } else if (what == "print") {
            const Place v = value(w.at(1));
            const lr_type_kind k = plain_kind(v.type);
            count_line();
            if (k == LR_TYPE_FLOAT) say("call i32 (ptr, ...) @printf(ptr @.bits, i64 " + line("zext i32 " + load(v, "i32") + " to i64") + ")");
            else if (k == LR_TYPE_DOUBLE) say("call i32 (ptr, ...) @printf(ptr @.bits, i64 " + load(v, "i64") + ")");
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

    lr_size_align size_of(lr_qual_type t) const { return ask<lr_size_align>("a size", lr_layout_of, t); }
    // An enumeration as its integer.
    lr_type_kind plain_kind(lr_qual_type t) const {
        const lr_type_view& v = look(t);
        return v.kind == LR_TYPE_ENUMERATION ? plain_kind(lr_enumeration(s_, v.enumeration)->underlying) : v.kind;
    }
    bool is_reference(lr_qual_type t) const { return look(t).kind == LR_TYPE_LVALUE_REF || look(t).kind == LR_TYPE_RVALUE_REF; }
    bool is_pointer(lr_qual_type t) const { return look(t).kind == LR_TYPE_POINTER || look(t).kind == LR_TYPE_NULLPTR || is_reference(t); }

    lr_qual_type type_named(const std::string& name) {
        static const std::map<std::string, lr_type_kind> simple = {{"char", LR_TYPE_CHAR}, {"int", LR_TYPE_INT}, {"long", LR_TYPE_LONG}, {"i64", LR_TYPE_LONG_LONG},
                                                                   {"u64", LR_TYPE_ULONG_LONG}, {"float", LR_TYPE_FLOAT}, {"double", LR_TYPE_DOUBLE}};
        const auto s = simple.find(name);
        if (s != simple.end()) return scalar(s->second);
        if (name == "ptr") return pointer(scalar(LR_TYPE_VOID));
        for (const lr_declaration& d : declarations_)
            if ((d.kind == LR_DECLARATION_CLASS || d.kind == LR_DECLARATION_TYPEDEF || d.kind == LR_DECLARATION_ENUMERATION) && plain(d.name) == plain(name)) return declared(d).type;
        throw Wrong("no type " + name);
    }

    Place place(const std::string& path) {
        size_t at = std::min(path.find('.'), path.size());
        const auto known = vars_.find(path.substr(0, at));
        const Var v = known == vars_.end() ? library_variable(path.substr(0, at)) : known->second;
        Place p{v.address, v.type};
        if (v.count > 1) p.type = {lr_array_type(s_, p.type, v.count), 0};
        if (is_reference(p.type)) p = {line("load ptr, ptr " + p.address), look(p.type).element}; // it stands for what it leads to
        while (at < path.size()) {
            const size_t next = std::min(path.find('.', at + 1), path.size());
            const std::string name = path.substr(at + 1, next - at - 1);
            at = next;
            if (std::isdigit(static_cast<unsigned char>(name[0]))) { // of an array, or behind a pointer
                const lr_qual_type one = look(p.type).element;
                p = {moved(as_pointer(p), std::stoull(name) * size_of(one).size), one};
                continue;
            }
            if (is_pointer(p.type)) p = {line("load ptr, ptr " + p.address), look(p.type).element};
            if (!look(p.type).record) throw Wrong("no class in front of ." + name);
            if (name == "*") continue;
            uint64_t offset = 0;
            const lr_field* const f = field(look(p.type).record, name, offset);
            if (!f) throw Wrong("no field " + name);
            p = {moved(p.address, offset + (mistake == "field_further" ? size_of(f->type).size : 0)), f->type};
        }
        return p;
    }
    Var library_variable(const std::string& name) {
        for (const lr_declaration& d : declarations_) {
            if (d.kind != LR_DECLARATION_VARIABLE || plain(d.name) != plain(name)) continue;
            const lr_qual_type type = lr_variable(s_, declared(d).variable)->type;
            if (d.symbol != LR_SYMBOL_IN_LIBRARY) throw Wrong(name + " is not in the library, and a client does not wrap variables yet");
            const std::string symbol = ask<const char*>(name, lr_variable_symbol, d.variable);
            return {d.dll_import ? line("load ptr, ptr " + external(symbol, "__imp_")) : external(symbol), type, 1};
        }
        throw Wrong("no variable " + name);
    }
    const lr_field* field(const lr_record_id* of, const std::string& name, uint64_t& offset) {
        const lr_record_view& r = look(of);
        const lr_record_layout& l = *ask<const lr_record_layout*>(r.name, lr_record_layout_of, of);
        for (size_t i = 0; i < r.field_count; ++i) {
            const lr_field& one = r.fields[i];
            const uint64_t at = offset + l.field_bit_offsets[i] / 8;
            if (one.name == name && !one.is_bitfield) return offset = at, &one;
            if (*one.name || !look(one.type).record) continue;
            uint64_t inner = at;
            if (const lr_field* const f = field(look(one.type).record, name, inner)) return offset = inner, f;
        }
        for (size_t i = 0; i < r.base_count; ++i) {
            uint64_t inner = offset + l.base_offsets[i];
            if (const lr_field* const f = field(r.bases[i].record, name, inner)) return offset = inner, f;
        }
        return nullptr;
    }

    Place value(const std::string& word) {
        if (word[0] == '"') return {literal(word.substr(1)), pointer(scalar(LR_TYPE_CHAR)), true};
        if (word == "null") return {"null", pointer(scalar(LR_TYPE_VOID)), true};
        if (word[0] == '&') {
            const Place p = place(word.substr(1));
            return {p.address, pointer(p.type), true};
        }
        if (std::isdigit(static_cast<unsigned char>(word[0])) || (word[0] == '-' && word.size() > 1)) {
            if (word.find_first_of(".") == std::string::npos) return {std::to_string(std::stoll(word, nullptr, 0)), scalar(LR_TYPE_LONG_LONG), true};
            std::ostringstream bits;
            const double d = std::stod(word);
            uint64_t n;
            std::memcpy(&n, &d, sizeof n);
            bits << "0x" << std::hex << std::uppercase;
            bits.width(16);
            bits.fill('0');
            bits << n;
            return {bits.str(), scalar(LR_TYPE_DOUBLE), true};
        }
        if (word.compare(0, 7, "sizeof:") == 0) return {std::to_string(size_of(type_named(word.substr(7))).size), scalar(LR_TYPE_LONG_LONG), true};
        const std::string first = word.substr(0, word.find('.'));
        if (!vars_.count(first)) {
            const auto k = constant(word);
            if (k != constants_.end()) return {std::to_string(static_cast<int64_t>(k->second)), scalar(LR_TYPE_LONG_LONG), true};
            const auto t = texts_.find(word);
            if (t != texts_.end()) return {literal(t->second), pointer(scalar(LR_TYPE_CHAR)), true};
        }
        return place(word);
    }

    std::string load(const Place& v, const std::string& type) {
        if (!v.constant) return line("load " + type + ", ptr " + v.address + ", align 1");
        return type == "i64" && look(v.type).kind == LR_TYPE_DOUBLE ? line("bitcast double " + v.address + " to i64") : v.address;
    }
    // An integer as 64 bits; an address, too.
    std::string wide(const Place& v) {
        if (is_pointer(v.type)) return line("ptrtoint ptr " + as_pointer(v) + " to i64");
        if (v.constant) return v.address;
        const lr_type_kind k = plain_kind(v.type);
        const uint64_t bits = size_of(v.type).size * 8;
        if (k < LR_TYPE_BOOL || k > LR_TYPE_ULONG_LONG) throw Wrong("no integer");
        const std::string n = load(v, "i" + std::to_string(bits));
        const bool sign = k == LR_TYPE_SCHAR || (k == LR_TYPE_CHAR && lr_char_is_signed(s_)) || k == LR_TYPE_SHORT || k == LR_TYPE_INT || k == LR_TYPE_LONG || k == LR_TYPE_LONG_LONG;
        return bits == 64 ? n : line((sign ? "sext i" : "zext i") + std::to_string(bits) + " " + n + " to i64");
    }
    // An array is its address, as in C.
    std::string as_pointer(const Place& v) {
        if (look(v.type).kind == LR_TYPE_ARRAY || v.constant) return v.address;
        if (!is_pointer(v.type)) return line("inttoptr i64 " + wide(v) + " to ptr"); // what `let` made
        return line("load ptr, ptr " + v.address);
    }

    void put(const Place& v, lr_qual_type type, const std::string& to) {
        const lr_type_kind k = plain_kind(type);
        if (is_pointer(type)) return say("store ptr " + as_pointer(v) + ", ptr " + to);
        if (k == LR_TYPE_FLOAT || k == LR_TYPE_DOUBLE) {
            const lr_type_kind from = plain_kind(v.type);
            if (from != LR_TYPE_FLOAT && from != LR_TYPE_DOUBLE) throw Wrong("no floating point number");
            const char* const names[] = {"float", "double"};
            std::string n = load(v, names[from == LR_TYPE_DOUBLE]);
            if (from != k) n = line(std::string(from == LR_TYPE_DOUBLE ? "fptrunc double " : "fpext float ") + n + " to " + names[k == LR_TYPE_DOUBLE]);
            return say(std::string("store ") + names[k == LR_TYPE_DOUBLE] + " " + n + ", ptr " + to + ", align 1");
        }
        const uint64_t size = size_of(type).size;
        if (k >= LR_TYPE_BOOL && k <= LR_TYPE_ULONG_LONG) {
            const std::string n = wide(v), bits = std::to_string(size * 8);
            return say("store i" + bits + " " + (size == 8 ? n : line("trunc i64 " + n + " to i" + bits)) + ", ptr " + to + ", align 1");
        }
        if (v.constant || size_of(v.type).size != size) throw Wrong("a value of another type");
        say("call void @llvm.memcpy.p0.p0.i64(ptr " + to + ", ptr " + v.address + ", i64 " + std::to_string(size) + ", i1 false)");
    }

    // Where a value of this type is, for whoever wants its address: the place itself, or a new one for a number.
    std::string address(const Place& v, lr_qual_type type) {
        const lr_record_id *const from = look(v.type).record, *const wanted = look(type).record;
        if (from && wanted && from != wanted) {
            uint64_t offset = 0;
            if (!base(from, wanted, offset)) throw Wrong("not of this class");
            return moved(v.address, offset);
        }
        if (!v.constant && plain_kind(v.type) == plain_kind(type)) return v.address;
        if (!v.constant && is_pointer(v.type) && !is_pointer(type)) return as_pointer(v); // a reference that a call gave
        const lr_size_align s = size_of(type);
        const std::string at = memory(s.size, s.align);
        put(v, type, at);
        return at;
    }

    bool base(const lr_record_id* of, const lr_record_id* wanted, uint64_t& offset) {
        if (of == wanted) return true;
        const lr_record_view& r = look(of);
        const lr_record_layout& l = *ask<const lr_record_layout*>(r.name, lr_record_layout_of, of);
        for (size_t i = 0; i < r.base_count; ++i) {
            uint64_t inner = offset + l.base_offsets[i];
            if (base(r.bases[i].record, wanted, inner)) return offset = inner, true;
        }
        return false;
    }

    // ---- Calls

    std::string spelled(lr_qual_type type) const {
        const char* name;
        return lr_type_name(s_, type, &name) == LR_OK ? plain(name) : "?"; // a class without a name
    }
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
        for (const lr_declaration& d : declarations_)
            if (d.kind == LR_DECLARATION_TYPEDEF && d.status == LR_OK && plain(d.name) == plain(type)) return spelled(d.type) + behind;
        return plain(type) + behind;
    }

    // `f<int>` is `f<int, 0>`, too: libraries differ in the arguments that have a default.
    static bool is_called(const std::string& name, const std::string& wanted) {
        return name == wanted || (wanted.back() == '>' && name.compare(0, wanted.size() - 1, wanted, 0, wanted.size() - 1) == 0 && name.size() > wanted.size() && name[wanted.size() - 1] == ',');
    }

    const lr_declaration& function(const std::string& name) {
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
        std::vector<const lr_declaration*> found;
        std::string all;
        // `std::string::size`: a class may be named by a typedef.
        const lr_record_id* self = nullptr;
        const std::string last = bare.substr(scope_end(bare));
        for (const lr_declaration& d : declarations_)
            if (d.kind == LR_DECLARATION_TYPEDEF && d.status == LR_OK && look(d.type).record && plain(d.name) + "::" + last == bare) self = look(d.type).record;
        for (const lr_declaration& d : declarations_) {
            if (d.kind != LR_DECLARATION_FUNCTION) continue;
            const lr_function_view* const f = d.status == LR_OK && (self || is_called(plain(d.name), bare)) ? &look(d.function) : nullptr;
            if (!is_called(plain(d.name), bare) && !(self && f && class_of(*f) == self && (f->kind == LR_FUNCTION_CONSTRUCTOR ? look(self).name : f->name) == last)) continue;
            if (!f) {
                all += std::string(" (declined: ") + d.message + ")";
                continue;
            }
            std::string text;
            for (const lr_qual_type& p : list(f->type.params, f->type.param_count)) text += (text.empty() ? "" : ",") + spelled(lr_qual_type{p.type, 0});
            if (f->type.variadic) text += text.empty() ? "..." : ",...";
            text = "(" + text + ")";
            all += " " + text;
            if (params.empty() || text == params) found.push_back(&d);
        }
        if (found.size() == 2) { // as C++ does with an object that is not const
            const auto is_const = [this](const lr_declaration* d) { return (look(d->function).type.this_quals & LR_QUAL_CONST) != 0; };
            if (is_const(found[0]) != is_const(found[1])) found.erase(found.begin() + (is_const(found[0]) ? 0 : 1));
        }
        if (all.empty()) // what the steps may have meant
            for (const lr_declaration& d : declarations_)
                if (d.kind == LR_DECLARATION_FUNCTION && plain(d.name).compare(0, bare.find('<', scope_end(bare)), bare, 0, bare.find('<', scope_end(bare))) == 0) all += std::string(" ") + d.name + ";";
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

    std::string walked(std::string at, const List<lr_pointer_step>& way) {
        for (const lr_pointer_step& s : way) {
            if (s.kind == LR_STEP_ADD) {
                at = line("getelementptr i8, ptr " + at + ", i64 " + std::to_string(s.offset));
                continue;
            }
            const std::string from = s.kind == LR_STEP_ADD_LOADED ? line("load ptr, ptr " + at) : at, type = "i" + std::to_string(s.size * 8);
            std::string n = line("load " + type + ", ptr " + line("getelementptr i8, ptr " + from + ", i64 " + std::to_string(s.offset)));
            if (s.size != 8) n = line("sext " + type + " " + n + " to i64");
            if (s.kind == LR_STEP_SUB_STORED) n = line("sub i64 0, " + n);
            at = line("getelementptr i8, ptr " + at + ", i64 " + n);
        }
        return at;
    }

    static std::string slot(const char* room, uint64_t offset) { return "getelementptr (i8, ptr @" + std::string(room) + ", i64 " + std::to_string(offset) + ")"; }

    // The function through the trampoline of the llvm check, which takes everything from two rooms.
    std::string trampoline(const lr_function_view& f, const lr_call_plan& plan, const lr_llvm_call& how) {
        const std::string id = "s" + std::to_string(trampolines_++);
        verify::add_llvm(id, cxx(plan), f.type.param_count, cxx(how), calls_);
        return "@lr_give_" + id;
    }

    std::string external(const std::string& symbol, const char* prefix = "") {
        const std::string name = "@\"\\01" + std::string(prefix) + symbol + "\"";
        if (declared_.insert(name).second) globals_ += *prefix ? name + " = external global ptr\n" : "declare void " + name + "()\n";
        return name;
    }

    // The destructor, or the constructor without parameters: that of the headers, or the one that nobody wrote.
    const lr_declaration& structor(const lr_record_id* r, lr_function_kind kind) {
        for (const lr_declaration& d : declarations_)
            if (d.kind == LR_DECLARATION_FUNCTION && d.status == LR_OK && look(d.function).kind == kind && class_of(look(d.function)) == r && !look(d.function).type.param_count) return d;
        lr_declaration& d = made_.structors[{r, kind}];
        if (!d.function) {
            d.function = ask<const lr_function_id*>(look(r).name, lr_unwritten_structor, r, kind);
            d.symbol = LR_SYMBOL_IN_USERS;
        }
        return d;
    }

    void call(const std::string& name, const std::vector<std::string>& words, const std::string& result, bool fails) {
        const lr_record_id* const r = without_constructor(name);
        call(r ? structor(r, LR_FUNCTION_CONSTRUCTOR) : function(name), name, words, result, fails);
    }
    // The class, if this names a constructor and nobody wrote any.
    const lr_record_id* without_constructor(const std::string& name) const {
        const lr_record_id* r = nullptr;
        for (const lr_declaration& d : declarations_)
            if (d.kind == LR_DECLARATION_CLASS && d.status == LR_OK && plain(std::string(d.name) + "::" + look(d.record).name) == plain(name)) r = d.record;
        for (const lr_declaration& d : declarations_)
            if (r && d.kind == LR_DECLARATION_FUNCTION && d.status == LR_OK && look(d.function).kind == LR_FUNCTION_CONSTRUCTOR && class_of(look(d.function)) == r) return nullptr;
        return r;
    }
    void call(const lr_declaration& d, const std::string& name, const std::vector<std::string>& words, const std::string& result, bool fails,
              bool part = false) {
        const lr_function_view& f = look(d.function);
        const bool structs = f.kind == LR_FUNCTION_CONSTRUCTOR || f.kind == LR_FUNCTION_DESTRUCTOR;
        const bool on_object = structs || f.kind == LR_FUNCTION_METHOD || f.kind == LR_FUNCTION_CONVERSION;
        if (words.size() != f.type.param_count + on_object) throw Wrong(name + " takes " + std::to_string(f.type.param_count + on_object) + " values");
        // First all values: working one out may need the memory of another call.
        const lr_function_id* made = d.function;
        lr_result_layout room = {};
        if (fails || d.symbol != LR_SYMBOL_IN_LIBRARY) {
            const auto known = numbers_.emplace(std::make_pair(d.function, part), wrapped.size());
            if (known.second) wrapped.push_back({d.function, nullptr, nullptr, part ? LR_WAY_CALLS_FOR_PART : LR_WAY_CALLS});
            const size_t number = known.first->second;
            if (!wrappers) { // the first time, only what they are is asked for
                if (!result.empty()) vars_[result] = {memory(1, 1), f.type.result, 1};
                return;
            }
            if (number >= wrappers->item_count) throw Wrong("other wrappers than the first time");
            const lr_wrapper& w = wrappers->items[number];
            if (w.status != LR_OK) throw Wrong(name + ": " + w.message);
            made = w.function;
            room = w.result;
        }
        const bool wraps = made != d.function;
        lr_structor_call structor = {LR_COMPLETE, 0, -1, false};
        if (!wraps && structs) {
            structor = ask<lr_structor_call>(name, lr_structor_call_of, class_of(f), f.kind, part ? LR_ROLE_BASE : LR_ROLE_COMPLETE);
            if (structor.leaves_virtual_bases) throw Wrong(name + " leaves the virtual bases to the caller, which a client does not do yet");
        }
        const size_t before = wraps ? 1 + on_object : 0; // parameters of a wrapper that are not the function's
        const lr_function_type& type = look(made).type;
        const lr_call_plan& plan = plan_of(made, structor.variant, name);
        const lr_llvm_call& how = llvm_of(look(made), plan, name);
        const std::string self = on_object ? address(value(words[0]), type_of(class_of(f))) : "";
        std::string out;
        if (wraps) {
            out = memory(room.size, room.align);
            const auto give = [&](size_t at, const std::string& address) { // an address that is a plain parameter
                for (const lr_llvm_value& p : list(how.params, how.param_count))
                    if (p.arg == at) say("store ptr " + address + ", ptr " + (p.type.kind == LR_LLVM_POINTER ? slot("lr_given_at", at * 8) : slot("lr_given_room", at * 64)));
            };
            give(0, out);
            if (on_object) give(1, self);
        } else {
            if (on_object) say("store ptr " + moved(self, static_cast<uint64_t>(structor.this_offset)) + ", ptr " + slot("lr_given_at", 65 * 8));
            if (structor.most_derived >= 0) say("store i64 " + std::to_string(structor.most_derived) + ", ptr " + slot("lr_given_at", 67 * 8));
            if (plan.result.mode == LR_MODE_POINTER) {
                const lr_size_align s = size_of(type.result);
                out = memory(s.size, std::max<uint64_t>(s.align, plan.result.temporary_align));
                say("store ptr " + out + ", ptr " + slot("lr_given_at", 64 * 8));
            }
        }
        for (size_t i = 0; i < f.type.param_count; ++i) {
            const Place v = value(words[i + on_object]);
            const lr_qual_type wanted = f.type.params[i], passed = type.params[i + before];
            const size_t at = i + before;
            bool by_address = is_reference(wanted) || (is_pointer(passed) && !is_pointer(wanted));
            bool from_addresses = false; // which room the trampoline takes it from
            for (const lr_llvm_value& p : list(how.params, how.param_count)) {
                if (p.arg != at || (p.what != LR_LLVM_ADDRESS && p.what != LR_LLVM_VALUE)) continue;
                by_address |= p.what == LR_LLVM_ADDRESS || p.byval;
                from_addresses |= p.type.kind == LR_LLVM_POINTER;
            }
            const std::string to = from_addresses ? slot("lr_given_at", at * 8) : slot("lr_given_room", at * 64);
            if (by_address) say("store ptr " + address(v, is_reference(wanted) ? look(wanted).element : wanted) + ", ptr " + to);
            else put(v, mistake == "float_widened" && plain_kind(passed) == LR_TYPE_FLOAT ? scalar(LR_TYPE_DOUBLE) : passed, to);
        }
        std::string target;
        if (f.is_virtual && !wraps && !structs) { // by the object's table, as C++ does
            const lr_virtual_call& v = *ask<const lr_virtual_call*>(name, lr_virtual_call_of, class_of(f), made, LR_COMPLETE);
            target = line("load ptr, ptr " + moved(line("load ptr, ptr " + walked(self, list(v.to_vptr, v.to_vptr_count))), static_cast<uint64_t>(v.slot)));
            say("store ptr " + walked(self, list(v.to_this, v.to_this_count)) + ", ptr " + slot("lr_given_at", 65 * 8));
        } else {
            const std::string symbol = ask<const char*>(name, lr_function_symbol, made, structor.variant);
            target = d.dll_import && !wraps ? line("load ptr, ptr " + external(symbol, "__imp_")) : external(symbol);
        }
        say("call void " + trampoline(look(made), plan, how) + "(ptr " + target + ")");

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
            out = moved(out, mistake == "result_misplaced" && plain_kind(f.type.result) < LR_TYPE_NULLPTR ? room.state_offset : room.value_offset);
        } else if (plan.returns_this || plan.result.mode == LR_MODE_IGNORE) {
            out.clear();
        } else if (plan.result.mode == LR_MODE_DIRECT && !result.empty()) {
            const lr_size_align s = size_of(type.result);
            out = memory(s.size, s.align);
            const bool pointer = how.result_count == 1 && how.result[0].type.kind == LR_LLVM_POINTER;
            say("call void @llvm.memcpy.p0.p0.i64(ptr " + out + ", ptr " + (pointer ? slot("lr_given_at", how.result[0].arg * 8) : slot("lr_given_room", 64 * 64)) + ", i64 " +
                std::to_string(s.size) + ", i1 false)");
        }
        if (result.empty()) return;
        if (look(f.type.result).kind == LR_TYPE_VOID) throw Wrong(name + " returns nothing");
        vars_[result] = {out, f.type.result, 1};
    }

    lr_session* const s_;
    const List<lr_declaration> declarations_;
    Made& made_;
    std::map<std::string, uint64_t> constants_;
    std::map<std::string, std::string> texts_;
    std::map<std::string, Var> vars_;
    std::set<std::string> declared_;
    std::map<std::pair<const lr_function_id*, bool>, size_t> numbers_; // in `wrapped`
    struct Inside { // the method whose steps these are
        const lr_function_view* function;
        const lr_call_plan* plan;
        const lr_llvm_call* how;
    } inside_ = {nullptr, nullptr, nullptr};
    std::string handlers_;
    verify::Program calls_;
    std::string globals_ = "declare void @llvm.memcpy.p0.p0.i64(ptr, ptr, i64, i1)\ndeclare i64 @llvm.umin.i64(i64, i64)\n", body_;
    unsigned count_ = 0, trampolines_ = 0;
    size_t line_ = 0;
};

std::vector<const char*> texts(const std::vector<std::string>& all) {
    std::vector<const char*> to;
    for (const std::string& s : all) to.push_back(s.c_str());
    return to;
}

} // namespace

int main(int argc, char** argv) {
    linkrule::Arguments arguments;
    if (const int wrong = arguments.take(argc, argv, {"--steps", "--out", "--mistake", "--saved"})) return wrong > 0 ? wrong : 0;
    const linkrule::HeaderRequest& asked = arguments.request;
    lr_target target = LR_TARGET_INIT;
    target.arch = static_cast<lr_arch>(asked.target.arch);
    target.os = static_cast<lr_os>(asked.target.os);
    target.env = static_cast<lr_env>(asked.target.env);
    target.compiler = static_cast<lr_compiler>(asked.target.compiler);
    target.compiler_major = asked.target.compiler_major;
    target.compiler_minor = asked.target.compiler_minor;
    target.cxx_std = asked.target.cxx_std;
    lr_session* session;
    if (lr_open(&target, &session) != LR_OK) return std::cerr << lr_message(nullptr) << "\n", 2;
    const std::unique_ptr<lr_session, void (*)(lr_session*)> closes(session, lr_close);

    const std::vector<const char*> names = texts(asked.headers), includes = texts(asked.include_paths), library = texts(asked.cxx_library_paths),
                                   system = texts(asked.system_include_paths), defines = texts(asked.defines), flags = texts(asked.flags);
    lr_header_request request = LR_HEADER_REQUEST_INIT;
    request.headers = names.data(), request.header_count = names.size();
    request.include_paths = includes.data(), request.include_path_count = includes.size();
    request.cxx_library_paths = library.data(), request.cxx_library_path_count = library.size();
    request.system_include_paths = system.data(), request.system_include_path_count = system.size();
    request.defines = defines.data(), request.define_count = defines.size();
    request.flags = flags.data(), request.flag_count = flags.size();
    request.code = asked.code.c_str();
    request.c = asked.c;
    request.c_std = asked.c_std;
    request.macros = true;
    const lr_headers* headers;
    if (lr_read_headers(session, &request, arguments.texts["--saved"].c_str(), &headers) != LR_OK) return std::cerr << lr_message(session) << "\n", 1;
    const std::string out = arguments.texts["--out"];
    std::ifstream file(arguments.texts["--steps"]);
    std::stringstream steps;
    steps << file.rdbuf();
    try {
        Made made;
        Client first(session, *headers, made);
        std::istringstream once(steps.str()), again(steps.str());
        first.read(once);
        const lr_wrapper_request wanted = {"lr", names.data(), names.size(), first.wrapped.data(), first.wrapped.size(), nullptr};
        const lr_wrappers* text = nullptr;
        if (!first.wrapped.empty()) {
            if (lr_write_wrappers(session, &wanted, &text) != LR_OK) throw Wrong(std::string("wrappers: ") + lr_message(session));
            std::ofstream(out + ".cpp", std::ios::binary).write(text->source, static_cast<std::streamsize>(text->source_length));
        }
        Client client(session, *headers, made);
        client.mistake = arguments.texts["--mistake"];
        const lr_wrappers none = {};
        client.wrappers = text ? text : &none;
        client.read(again);
        std::ofstream(out + ".ll", std::ios::binary) << client.ir();
        std::cout << "{\"lines\": " << (client.in_methods ? "null" : std::to_string(client.printed)) << ", \"wrappers\": " << client.wrapped.size() << "}\n";
    } catch (const std::exception& e) {
        return std::cerr << e.what() << "\n", 1;
    }
    return 0;
}
