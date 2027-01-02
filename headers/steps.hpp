// The steps of a client that knows no C++, read and typed once for every program that does them: client.cpp writes them as LLVM IR, vm.cpp does them at
// once. Every address, size, name and call in them comes from liblinkrule's answers about the headers, by its C interface (linkrule.h) alone.
//
//   # a comment. Words end at spaces; `...` is one word, too. A name of a function is the reader's, with its parameters if there are several:
//   # `sf::Vector2<int>::length` or `compress(Bytef *, uLongf *, const Bytef *, uLong)`
//   room NAME TYPE [COUNT]       memory with zeros for so many of a type of the headers, or of bool char int long i64 u64 float double ptr
//   set PLACE VALUE
//   call FUNCTION VALUE...       of a member function, constructor or destructor the first is the object
//   call NAME = FUNCTION VALUE...
//                                behind the last parameter of a function with `...` what C makes of it: float is a double there, a number an int if it fits
//   base [NAME =] FUNCTION VALUE...   in a method: that of the class itself and not the override, as `QObject::event(e)` does
//                                a class with a destructor that is passed by value is gone then, as with f(std::move(x)): it is a room or a result, without an `end`
//   fail FUNCTION VALUE...       it has to throw a std::exception, whose text is printed
//   new NAME TYPE                memory for one from `operator new`, for C++ to delete; its constructor is a call of its own
//   end PLACE                    its destructor
//   print VALUE                  integers as they are, floating point by its bits
//   text VALUE [LENGTH]          the characters there
//   repeat N ... end
//   let NAME = VALUE + VALUE     also - and min; addresses are numbers here
//   copy VALUE VALUE COUNT       bytes, to the first address from the second
//   derive NAME CLASS [CONSTRUCTOR VALUE...] ... end   an object of a class of the client's own, derived from CLASS, which holds only these:
//   method FUNCTION NAME... ... end   the steps of an override and its parameters. `room NAME result` in it is for what it returns, by
//   give VALUE                   the last step
//   callback NAME TYPE PARAMETER... ... end   a function of the client's own, for a TYPE that points to functions; its steps are like those of a method
//                                an object that either got by value is gone behind its last step, whoever ends it for this compiler: no `end` for it
// PLACE: a name, also that of a variable in the library, with .fields and .NUMBER for elements; a pointer or reference is followed. VALUE: a number, "text", null, sizeof:TYPE, a constant of the headers, a PLACE, &PLACE, or &CLASS::FUNCTION for a pointer to a member.
#pragma once
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <stdexcept>

#include "headers/arguments.hpp"
#include "linkrule/linkrule.h"

namespace steps {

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

// A number or an address in an object of type info.
template <class Value> struct InfoField {
    const lr_type_info_field& is;
    Value to; // what its symbol stands for, if it has one
};

// Without what people and our own spelling write differently.
inline std::string plain(std::string s) {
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
    // What needs a wrapper, in the order of the first reading, and where: the second may come to a method at any time and more than once.
    std::vector<lr_wrapper_item> wrapped;
    std::map<std::pair<const lr_function_id*, bool>, size_t> numbers;
    // What the steps mean by a name, looked for once: big libraries have some ten thousand declarations.
    std::vector<std::string> names; // of the declarations, plain()
    std::map<std::string, const lr_declaration*> functions;
    std::map<std::string, const lr_record_id*> without_constructor;
    std::map<std::string, lr_qual_type> types;
    std::map<std::string, std::string> spelled;
};

template <class Machine> class Steps {
public:
    Steps(lr_session* session, const lr_headers& headers, Made& made, Machine& machine) : s_(session), declarations_(list(headers.declarations, headers.declaration_count)), made_(made), m_(machine) {
        const bool first = made_.names.empty();
        for (const lr_declaration& d : declarations_) {
            const std::string name = d.name;
            if (first) made_.names.push_back(plain(name));
            for (const lr_constant& k : list(d.constants, d.constant_count)) constants_[name.substr(0, scope_end(name)) + k.name] = constants_[name + "::" + k.name] = constants_[k.name] = k.value;
            if (d.kind == LR_DECLARATION_VARIABLE && d.value.kind == LR_VALUE_INTEGER) constants_[name] = d.value.integer;
        }
        for (const lr_macro& m : list(headers.macros, headers.macro_count))
            if (m.value.kind == LR_VALUE_INTEGER) constants_[m.name] = m.value.integer;
            else if (m.value.kind == LR_VALUE_STRING) texts_[m.name].assign(m.value.text, m.value.text_length);
    }

    void read(const std::string& text) {
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);) lines_.push_back(words(line));
        run(lines_, 0, lines_.size());
    }

    std::string mistake; // planted, for the self-test
    unsigned printed = 0;    // lines, if it is known here:
    bool in_methods = false; // nobody knows how often the library calls a method that prints

    // After the wrappers are written: which each of them became is only known then, so the steps are read twice.
    const lr_wrappers* wrappers = nullptr;

private:
    typedef typename Machine::Value Value;

    // ---- Asking the library

    const std::string& name_of(const lr_declaration& d) const { return made_.names[static_cast<size_t>(&d - declarations_.first)]; }
    // The answer of the first time.
    template <class T, class Find> static const T& once(std::map<std::string, T>& known, const std::string& name, const Find& find) {
        const auto k = known.find(name);
        return k != known.end() ? k->second : known[name] = find();
    }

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
    const lr_call_plan& plan_of(const lr_function_id* f, lr_structor_variant variant, const std::string& name, const std::vector<lr_qual_type>& variadic = {}) const {
        return *ask<const lr_call_plan*>(name, lr_function_call_plan, f, variant, variadic.data(), variadic.size());
    }

    struct Place {
        Value address;
        lr_qual_type type;
        bool constant = false; // no place, but the value itself, of the type
    };
    struct Var {
        Value address;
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
                if (lines[i][0] == "derive" || lines[i][0] == "callback") {
                    const size_t end = block_end(lines, i);
                    if (lines[i][0] == "derive") derive(lines, i, end);
                    else callback(lines, i);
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
        in_methods |= inside_ != nullptr;
    }

    // To the `end` of the block that begins at `from`.
    static size_t block_end(const std::vector<std::vector<std::string>>& lines, size_t from) {
        size_t depth = 1;
        for (size_t i = from + 1; i < lines.size(); ++i) {
            if (lines[i].empty()) continue;
            const std::string& w = lines[i][0];
            if (w == "repeat" || w == "derive" || w == "method" || w == "callback") ++depth;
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
        const Value object = m_.memory(size.size, size.align);
        vars_[name] = {object, type_of(own->record), 1};
        // The base comes first, then our tables over its own.
        const std::vector<std::string>& head = lines[from];
        std::vector<std::string> values = {name};
        if (head.size() > 4) values.insert(values.end(), head.begin() + 4, head.end());
        call(head.size() > 3 ? function(head[3]) : structor(base, LR_FUNCTION_CONSTRUCTOR), "the constructor of the base", values, "", false, true);
        for (const lr_vtable& t : list(tables.vtables, tables.vtable_count)) {
            std::vector<Value> entries;
            std::vector<lr_vtable_entry> all(t.entries, t.entries + t.entry_count);
            if (mistake == "slots_swapped" && all.size() > 3) std::swap(all[all.size() - 3], all[all.size() - 2]);
            for (const lr_vtable_entry& e : all) {
                if (e.kind == LR_ENTRY_VCALL_OFFSET || e.kind == LR_ENTRY_VBASE_OFFSET || e.kind == LR_ENTRY_OFFSET_TO_TOP) {
                    entries.push_back(m_.offset_entry(e.value));
                } else if (e.kind == LR_ENTRY_FUNCTION && (bodies.count(e.function) || look(e.function).kind == LR_FUNCTION_DESTRUCTOR)) {
                    if (e.result_way_count) throw Wrong("an override with another result"); // the way to `this` is no matter: the steps know the object by its name
                    entries.push_back(handler(e, bodies.count(e.function) ? bodies[e.function] : 0, lines));
                } else if (e.kind == LR_ENTRY_FUNCTION) {
                    entries.push_back(m_.inherited(ask<const char*>("what a table holds", lr_vtable_entry_symbol, e.id), object, t.vptr_offset, e.offset));
                } else if (e.kind == LR_ENTRY_TYPE_INFO) {
                    entries.push_back(type_info(own->record, e));
                } else {
                    entries.push_back(m_.null());
                }
            }
            m_.set_table(entries, static_cast<uint64_t>(-t.entries[0].offset), object, t.vptr_offset);
        }
    }

    // ---- Type info: dynamic_cast, typeid and catch in the library ask for it

    Value type_info(const lr_record_id* own, const lr_vtable_entry& e) {
        if (mistake == "type_info_of_base") { // of that of its base
            const lr_record_view& base = look(look(own).bases[0].record);
            if (base.base_count) return write_type_info(type_of(base.bases[0].record));
        }
        write_type_info(type_of(own));
        return infos_.at(ask<const char*>("what a table holds", lr_vtable_entry_symbol, e.id));
    }
    // All objects of a class, as each C++ file that needs them has them. What is in a table of the class itself.
    Value write_type_info(lr_qual_type type) {
        const lr_type_info& all = *ask<const lr_type_info*>("type info of " + spelled(type), lr_type_info_of, type);
        const auto relative = [](const lr_type_info_field& f) { return f.form == LR_FORM_IMAGE_RELATIVE; };
        const bool in_image = std::any_of(all.objects, all.objects + all.object_count, [&](const lr_type_info_object& o) { return std::any_of(o.fields, o.fields + o.field_count, relative); });
        std::vector<const lr_type_info_object*> ours;
        Value first = m_.null();
        for (const lr_type_info_object& o : list(all.objects, all.object_count)) {
            const std::string name = ask<const char*>("a name", lr_special_symbol_name, &o.symbol);
            if (!infos_.count(name)) {
                uint64_t size = o.text_length + 1;
                for (const lr_type_info_field& f : list(o.fields, o.field_count)) size = std::max<uint64_t>(size, f.offset + f.size + o.text_length + 1);
                bool there = false; // the library's own, which is as good
                infos_[name] = m_.info_room(name, size, in_image, there);
                if (!there) ours.push_back(&o);
            }
            if (&o == all.objects || (o.symbol.kind == LR_SPECIAL_OBJECT_LOCATOR && !o.symbol.path_count)) first = infos_[name];
        }
        for (const lr_type_info_object* o : ours) {
            const std::string name = ask<const char*>("a name", lr_special_symbol_name, &o->symbol);
            std::vector<InfoField<Value>> fields;
            for (const lr_type_info_field& f : list(o->fields, o->field_count)) fields.push_back({f, f.form == LR_FORM_NUMBER ? m_.null() : info_at(f.symbol)});
            m_.write_info(infos_.at(name), name, o->linking == LR_LINKING_INTERNAL, fields, std::string(o->text, o->text_length));
        }
        return first;
    }
    Value info_at(const lr_special_symbol& s) {
        const std::string name = ask<const char*>("a name", lr_special_symbol_name, &s);
        if (s.kind == LR_SPECIAL_VTABLE) return m_.symbol(name, false); // of a class of the C++ library
        if (!infos_.count(name)) write_type_info(s.kind == LR_SPECIAL_TYPE_INFO ? s.type : type_of(s.record)); // of a base
        return infos_.at(name);
    }

    // A function for a table, with our steps in it. Line 0: a destructor that does nothing. The machine says when they are done: a runtime does them
    // each time the library calls.
    Value handler(const lr_vtable_entry& e, size_t at, const std::vector<std::vector<std::string>>& lines) {
        const lr_function_view& f = look(e.function);
        return handler(f, plan_of(e.function, e.variant, f.name), lines, at, 2);
    }
    void callback(const std::vector<std::vector<std::string>>& lines, size_t at) {
        const lr_qual_type type = type_named(lines[at].at(2));
        const lr_function_type* const to = is_pointer(type) ? look(look(type).element).function : nullptr;
        if (!to) throw Wrong(lines[at][2] + " does not point to functions");
        lr_function_view f = {};
        f.name = "the callback";
        f.type = *to;
        const Value room = m_.memory(8, 8);
        m_.store_pointer(handler(f, *ask<const lr_call_plan*>(lines[at][1], lr_type_call_plan, to->id, nullptr, nullptr, 0), lines, at, 3), room);
        vars_[lines[at][1]] = {room, type, 1};
    }
    // `at`: the line before the steps, whose words from `first` on are the names of the parameters; 0 if there are no steps.
    Value handler(const lr_function_view& f, const lr_call_plan& plan, const std::vector<std::vector<std::string>>& lines, size_t at, size_t first) {
        const std::map<std::string, Var> seen = vars_;
        return m_.handler(f, plan, [this, f, &plan, &lines, at, first, seen](typename Machine::Taken& taken) {
            const std::map<std::string, Var> outer = vars_;
            const size_t line = line_;
            const lr_function_view* const before = inside_;
            typename Machine::Taken* const taken_before = taken_;
            vars_ = seen;
            inside_ = &f;
            taken_ = &taken;
            for (size_t i = 0; at && i < f.type.param_count; ++i) {
                const lr_qual_type type = f.type.params[i];
                vars_[lines[at].at(first + i)] = {taken.parameter(i, is_reference(type) ? 8 : size_of(type).size), type, 1};
            }
            if (at) {
                run(lines, at + 1, block_end(lines, at));
                for (size_t i = 0; i < f.type.param_count; ++i)
                    if (const lr_record_id* const r = to_end(f.type.params[i]))
                        if (ends(&plan.args[i], true)) call(structor(r, LR_FUNCTION_DESTRUCTOR), "the destructor", {lines[at][first + i]}, "", false);
            }
            taken_ = taken_before;
            inside_ = before;
            line_ = line;
            vars_ = outer;
        });
    }

    void give(Place v) {
        const lr_qual_type type = inside_->type.result;
        if (mistake == "answer_dropped") {
            const lr_size_align s = size_of(v.type);
            v.address = m_.memory(s.size, s.align); // zeros
        }
        const Value to = taken_->result();
        if (is_reference(type)) m_.store_pointer(address(v, look(type).element), to);
        else put(v, type, to);
    }

    void step(const std::vector<std::string>& w) {
        const std::string& what = w[0];
        if (what == "room") {
            const lr_qual_type type = w.at(2) == "result" && inside_ ? inside_->type.result : type_named(w[2]);
            const uint64_t count = w.size() > 3 ? std::stoull(w[3]) : 1;
            vars_[w[1]] = {m_.memory(size_of(type).size * count, size_of(type).align), type, count};
        } else if (what == "new") {
            const lr_qual_type type = type_named(w.at(2));
            const lr_allocation& a = *ask<const lr_allocation*>("operator new", lr_allocation_of, type, LR_OP_NEW);
            lr_declaration d = {};
            d.function = a.function;
            d.symbol = LR_SYMBOL_IN_LIBRARY; // or in the runtime, which every library is linked with
            std::vector<std::string> values = {std::to_string(a.fixed_size + a.size_per_element)};
            if (look(a.function).type.param_count > 1) values.push_back(std::to_string(a.align));
            call(d, "operator new", values, w.at(1), false);
            vars_[w[1]].type = pointer(type);
        } else if (what == "set") {
            const Place to = place(w.at(1));
            put(value(w.at(2)), to.type, to.address);
        } else if (what == "call" || what == "fail" || what == "base") {
            const bool named = w.size() > 2 && w[2] == "=";
            call(w.at(named ? 3 : 1), std::vector<std::string>(w.begin() + (named ? 4 : 2), w.end()), named ? w[1] : "", what == "fail", what == "base");
        } else if (what == "let") {
            const Value a = wide(value(w.at(3))), b = wide(value(w.at(5)));
            const std::string& op = w[4];
            if (op != "+" && op != "-" && op != "min") throw Wrong("no such operator: " + op);
            const Value n = op == "min" ? m_.min(a, b) : op == "+" ? m_.add(a, b) : m_.subtract(a, b);
            const Value at = m_.memory(8, 8); // a new one, so that the old value could be read
            m_.store(n, 8, at);
            vars_[w.at(1)] = {at, scalar(LR_TYPE_LONG_LONG), 1};
        } else if (what == "copy") {
            const Value to = as_pointer(value(w.at(1))), from = as_pointer(value(w.at(2)));
            m_.copy(to, from, wide(value(w.at(3))));
        } else if (what == "give") {
            if (!inside_) throw Wrong("outside of a method and a callback");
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
            if (k == LR_TYPE_FLOAT) m_.print_bits(m_.widened(load(v, 4), 4, false));
            else if (k == LR_TYPE_DOUBLE) m_.print_bits(load(v, 8));
            else m_.print_number(wide(v));
        } else if (what == "text") {
            const Value at = as_pointer(value(w.at(1)));
            const bool whole = w.size() < 3; // to the zero at its end
            const Value length = whole ? m_.number(-1) : wide(value(w[2]));
            count_line();
            m_.print_text(at, whole, length);
        } else {
            throw Wrong("no such step: " + what);
        }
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
        static const std::map<std::string, lr_type_kind> simple = {{"bool", LR_TYPE_BOOL}, {"char", LR_TYPE_CHAR}, {"int", LR_TYPE_INT}, {"long", LR_TYPE_LONG}, {"i64", LR_TYPE_LONG_LONG},
                                                                   {"u64", LR_TYPE_ULONG_LONG}, {"float", LR_TYPE_FLOAT}, {"double", LR_TYPE_DOUBLE}};
        const auto s = simple.find(name);
        if (s != simple.end()) return scalar(s->second);
        if (name == "ptr") return pointer(scalar(LR_TYPE_VOID));
        return once(made_.types, name, [&] {
            const std::string wanted = plain(name);
            for (const lr_declaration& d : declarations_)
                if ((d.kind == LR_DECLARATION_CLASS || d.kind == LR_DECLARATION_TYPEDEF || d.kind == LR_DECLARATION_ENUMERATION) && name_of(d) == wanted) return declared(d).type;
            throw Wrong("no type " + name);
        });
    }

    Place place(const std::string& path) {
        size_t at = std::min(path.find('.'), path.size());
        const auto known = vars_.find(path.substr(0, at));
        const Var v = known == vars_.end() ? library_variable(path.substr(0, at)) : known->second;
        Place p{v.address, v.type};
        if (v.count > 1) p.type = {lr_array_type(s_, p.type, v.count), 0};
        if (is_reference(p.type)) p = {m_.load_pointer(p.address), look(p.type).element}; // it stands for what it leads to
        while (at < path.size()) {
            const size_t next = std::min(path.find('.', at + 1), path.size());
            const std::string name = path.substr(at + 1, next - at - 1);
            at = next;
            if (std::isdigit(static_cast<unsigned char>(name[0]))) { // of an array, or behind a pointer
                const lr_qual_type one = look(p.type).element;
                p = {m_.moved(as_pointer(p), std::stoull(name) * size_of(one).size), one};
                continue;
            }
            if (is_pointer(p.type)) p = {m_.load_pointer(p.address), look(p.type).element};
            if (!look(p.type).record) throw Wrong("no class in front of ." + name);
            if (name == "*") continue;
            uint64_t offset = 0;
            const lr_field* const f = field(look(p.type).record, name, offset);
            if (!f) throw Wrong("no field " + name);
            p = {m_.moved(p.address, offset + (mistake == "field_further" ? size_of(f->type).size : 0)), f->type};
        }
        return p;
    }
    Var library_variable(const std::string& name) {
        const std::string wanted = plain(name);
        for (const lr_declaration& d : declarations_) {
            if (d.kind != LR_DECLARATION_VARIABLE || name_of(d) != wanted) continue;
            const lr_qual_type type = lr_variable(s_, declared(d).variable)->type;
            if (d.symbol != LR_SYMBOL_IN_LIBRARY) throw Wrong(name + " is not in the library, and a client does not wrap variables yet");
            const std::string symbol = ask<const char*>(name, lr_variable_symbol, d.variable);
            return {m_.symbol(symbol, d.dll_import), type, 1};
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
        if (word[0] == '"') return {m_.literal(word.substr(1)), pointer(scalar(LR_TYPE_CHAR)), true};
        if (word == "null") return {m_.null(), pointer(scalar(LR_TYPE_VOID)), true};
        if (word[0] == '&') {
            if (!vars_.count(word.substr(1, word.find('.') - 1)) && names_function(word.substr(1))) return member_pointer(word.substr(1));
            const Place p = place(word.substr(1));
            return {p.address, pointer(p.type), true};
        }
        if (std::isdigit(static_cast<unsigned char>(word[0])) || (word[0] == '-' && word.size() > 1)) {
            if (word.find_first_of(".") == std::string::npos) return {m_.number(std::stoll(word, nullptr, 0)), scalar(LR_TYPE_LONG_LONG), true};
            return {m_.real(std::stod(word)), scalar(LR_TYPE_DOUBLE), true};
        }
        if (word.compare(0, 7, "sizeof:") == 0) return {m_.number(static_cast<int64_t>(size_of(type_named(word.substr(7))).size)), scalar(LR_TYPE_LONG_LONG), true};
        const std::string first = word.substr(0, word.find('.'));
        if (!vars_.count(first)) {
            const auto k = constant(word);
            if (k != constants_.end()) return {m_.number(static_cast<int64_t>(k->second)), scalar(LR_TYPE_LONG_LONG), true};
            const auto t = texts_.find(word);
            if (t != texts_.end()) return {m_.literal(t->second), pointer(scalar(LR_TYPE_CHAR)), true};
        }
        return place(word);
    }

    bool names_function(const std::string& name) const {
        const std::string bare = plain(name.substr(0, name.back() == ')' ? parameters_at(name) : std::string::npos));
        return std::any_of(declarations_.begin(), declarations_.end(), [&](const lr_declaration& d) { return d.kind == LR_DECLARATION_FUNCTION && name_of(d) == bare; });
    }
    Place member_pointer(const std::string& name) {
        const lr_declaration& d = function(name);
        const lr_function_view& f = look(d.function);
        if (f.kind != LR_FUNCTION_METHOD || d.symbol != LR_SYMBOL_IN_LIBRARY) throw Wrong(name + " is no member function in the library");
        const lr_qual_type type = {lr_member_pointer_type(s_, class_of(f), {lr_function_type_of(s_, &f.type), 0}), 0};
        const lr_member_pointer_layout& l = *ask<const lr_member_pointer_layout*>(name, lr_member_pointer_layout_of, type);
        const lr_member_pointer_value& v = *ask<const lr_member_pointer_value*>(name, lr_member_pointer_to_function, type, d.function);
        if (f.is_virtual) throw Wrong("a pointer to a virtual function, which a client does not make yet");
        const lr_size_align s = size_of(type);
        const Value at = m_.memory(s.size, s.align);
        for (size_t i = 0; i < l.field_count; ++i) {
            const Value to = m_.moved(at, l.fields[i].offset);
            if (l.fields[i].kind == LR_MEMBER_POINTER_FUNCTION) m_.store_pointer(m_.symbol(ask<const char*>(name, lr_member_pointer_symbol, v.id), d.dll_import), to);
            else m_.store(m_.number(v.numbers[i]), l.fields[i].size, to);
        }
        return {at, type};
    }

    // So many bytes of it, as they are.
    Value load(const Place& v, uint64_t size) {
        if (!v.constant) return m_.load(v.address, size);
        return look(v.type).kind == LR_TYPE_DOUBLE ? m_.bits_of(v.address) : v.address;
    }
    // An integer as 64 bits; an address, too.
    Value wide(const Place& v) {
        if (is_pointer(v.type)) return m_.to_number(as_pointer(v));
        if (v.constant) return v.address;
        const lr_type_kind k = plain_kind(v.type);
        const uint64_t size = size_of(v.type).size;
        if (k < LR_TYPE_BOOL || k > LR_TYPE_ULONG_LONG) throw Wrong("no integer");
        const Value n = load(v, size);
        const bool sign = k == LR_TYPE_SCHAR || (k == LR_TYPE_CHAR && lr_char_is_signed(s_)) || k == LR_TYPE_SHORT || k == LR_TYPE_INT || k == LR_TYPE_LONG || k == LR_TYPE_LONG_LONG;
        return m_.widened(n, size, sign);
    }
    // An array is its address, as in C.
    Value as_pointer(const Place& v) {
        if (look(v.type).kind == LR_TYPE_ARRAY || v.constant) return v.address;
        if (!is_pointer(v.type)) return m_.to_pointer(wide(v)); // what `let` made
        return m_.load_pointer(v.address);
    }

    void put(const Place& v, lr_qual_type type, const Value& to) {
        const lr_type_kind k = plain_kind(type);
        if (is_pointer(type)) {
            const Value at = as_pointer(v);
            const lr_record_id *const from = is_pointer(v.type) ? look(look(v.type).element).record : nullptr, *const wanted = look(look(type).element).record;
            uint64_t offset = 0;
            if (!from || !wanted || !base(from, wanted, offset) || !offset) return m_.store_pointer(at, to);
            if (!v.constant) throw Wrong("a pointer to a base elsewhere in the object, which may be null: write &NAME.*");
            return m_.store_pointer(m_.moved(at, offset), to);
        }
        if (k == LR_TYPE_FLOAT || k == LR_TYPE_DOUBLE) {
            const lr_type_kind from = plain_kind(v.type);
            if (from != LR_TYPE_FLOAT && from != LR_TYPE_DOUBLE) throw Wrong("no floating point number");
            const bool is_double = k == LR_TYPE_DOUBLE, was_double = from == LR_TYPE_DOUBLE;
            const Value n = v.constant ? v.address : m_.load_real(v.address, was_double);
            return m_.store_real(is_double == was_double ? n : m_.converted(n, is_double), is_double, to);
        }
        const uint64_t size = size_of(type).size;
        if (k >= LR_TYPE_BOOL && k <= LR_TYPE_ULONG_LONG) return m_.store(wide(v), size, to);
        if (v.constant || size_of(v.type).size != size) throw Wrong("a value of another type");
        m_.copy(to, v.address, m_.number(static_cast<int64_t>(size)));
    }

    // Where a value of this type is, for whoever wants its address: the place itself, or a new one for a number.
    Value address(const Place& v, lr_qual_type type) {
        const lr_record_id *const from = look(v.type).record, *const wanted = look(type).record;
        if (from && wanted && from != wanted) {
            uint64_t offset = 0;
            if (!base(from, wanted, offset)) throw Wrong("not of this class");
            return m_.moved(v.address, offset);
        }
        if (!v.constant && plain_kind(v.type) == plain_kind(type)) return v.address;
        if (!v.constant && is_pointer(v.type) && !is_pointer(type)) return as_pointer(v); // a reference that a call gave
        const lr_size_align s = size_of(type);
        const Value at = m_.memory(s.size, s.align);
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
        return once(made_.spelled, plain(type), [&] {
            const std::string wanted = plain(type);
            for (const lr_declaration& d : declarations_)
                if (d.kind == LR_DECLARATION_TYPEDEF && d.status == LR_OK && name_of(d) == wanted) return spelled(d.type);
            return wanted;
        }) + behind;
    }

    // `f<int>` is `f<int, 0>`, too: libraries differ in the arguments that have a default.
    static bool is_called(const std::string& name, const std::string& wanted) {
        return name == wanted || (wanted.back() == '>' && name.compare(0, wanted.size() - 1, wanted, 0, wanted.size() - 1) == 0 && name.size() > wanted.size() && name[wanted.size() - 1] == ',');
    }

    // Without template arguments. The view has no name for an operator, the declaration has.
    std::string member_name(const lr_declaration& d, const lr_function_view& f) {
        if (f.kind == LR_FUNCTION_CONSTRUCTOR) return look(class_of(f)).name;
        if (*f.name) return f.name;
        std::string name = name_of(d).substr(scope_end(name_of(d)));
        int depth = 0;
        for (size_t i = name.size(); f.is_template && i-- > 0;)
            if (name[i] == '>') ++depth;
            else if (name[i] == '<' && --depth == 0) return name.substr(0, i);
        return name;
    }

    const lr_declaration& function(const std::string& name) {
        return *once(made_.functions, name, [&] { return &find_function(name); });
    }
    const lr_declaration& find_function(const std::string& name) {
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
            if (d.kind == LR_DECLARATION_TYPEDEF && d.status == LR_OK && look(d.type).record && name_of(d) + "::" + last == bare) self = look(d.type).record;
        for (const lr_declaration& d : declarations_) {
            if (d.kind != LR_DECLARATION_FUNCTION) continue;
            const lr_function_view* const f = d.status == LR_OK && (self || is_called(name_of(d), bare)) ? &look(d.function) : nullptr;
            if (!is_called(name_of(d), bare) && !(self && f && class_of(*f) == self && member_name(d, *f) == last)) continue;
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
        // As C++ does with an object that has a name: never one for `&&`, and that without const if there are both.
        const auto moves = [this](const lr_declaration* d) { return look(d->function).type.ref_qual == LR_REF_RVALUE; };
        if (!std::all_of(found.begin(), found.end(), moves)) found.erase(std::remove_if(found.begin(), found.end(), moves), found.end());
        if (found.size() == 2) {
            const auto is_const = [this](const lr_declaration* d) { return (look(d->function).type.this_quals & LR_QUAL_CONST) != 0; };
            if (is_const(found[0]) != is_const(found[1])) found.erase(found.begin() + (is_const(found[0]) ? 0 : 1));
        }
        if (all.empty()) // what the steps may have meant
            for (const lr_declaration& d : declarations_)
                if (d.kind == LR_DECLARATION_FUNCTION && name_of(d).compare(0, bare.find('<', scope_end(bare)), bare, 0, bare.find('<', scope_end(bare))) == 0) all += std::string(" ") + d.name + ";";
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

    Value walked(Value at, const List<lr_pointer_step>& way) {
        for (const lr_pointer_step& s : way) at = m_.step(at, s);
        return at;
    }

    // The destructor, or the constructor without parameters: that of the headers, or the one that nobody wrote.
    const lr_declaration& structor(const lr_record_id* r, lr_function_kind kind) {
        const auto known = made_.structors.find({r, kind});
        if (known != made_.structors.end()) return known->second;
        for (const lr_declaration& d : declarations_)
            if (d.kind == LR_DECLARATION_FUNCTION && d.status == LR_OK && look(d.function).kind == kind && class_of(look(d.function)) == r && !look(d.function).type.param_count)
                return made_.structors[{r, kind}] = d;
        lr_declaration& d = made_.structors[{r, kind}];
        d.function = ask<const lr_function_id*>(look(r).name, lr_unwritten_structor, r, kind);
        d.symbol = LR_SYMBOL_IN_USERS;
        return d;
    }

    void call(const std::string& name, const std::vector<std::string>& words, const std::string& result, bool fails, bool part = false) {
        const lr_record_id* const r = without_constructor(name);
        call(r ? structor(r, LR_FUNCTION_CONSTRUCTOR) : function(name), name, words, result, fails, part);
    }
    // The class, if this names a constructor and nobody wrote any.
    const lr_record_id* without_constructor(const std::string& name) const {
        return once(made_.without_constructor, name, [&] { return find_without_constructor(name); });
    }
    const lr_record_id* find_without_constructor(const std::string& name) const {
        const lr_record_id* r = nullptr;
        const std::string wanted = plain(name);
        for (const lr_declaration& d : declarations_)
            if (d.kind == LR_DECLARATION_CLASS && d.status == LR_OK && (name_of(d) + "::" + look(d.record).name) == wanted) r = d.record;
        for (const lr_declaration& d : declarations_)
            if (r && d.kind == LR_DECLARATION_FUNCTION && d.status == LR_OK && look(d.function).kind == LR_FUNCTION_CONSTRUCTOR && class_of(look(d.function)) == r) return nullptr;
        return r;
    }
    // As which type C passes this for `...`.
    lr_qual_type promoted(const std::string& word, lr_qual_type type) const {
        if (is_reference(type)) type = look(type).element;
        const lr_type_kind k = plain_kind(type);
        if (k == LR_TYPE_FLOAT) return scalar(LR_TYPE_DOUBLE);
        const bool number = std::isdigit(static_cast<unsigned char>(word[0])) || word[0] == '-';
        if (k == LR_TYPE_LONG_LONG && number && std::stoll(word, nullptr, 0) == static_cast<int>(std::stoll(word, nullptr, 0))) return scalar(LR_TYPE_INT);
        return k >= LR_TYPE_BOOL && k <= LR_TYPE_USHORT ? scalar(LR_TYPE_INT) : lr_qual_type{type.type, 0};
    }
    void call(const lr_declaration& d, const std::string& name, const std::vector<std::string>& words, const std::string& result, bool fails,
              bool part = false) {
        const lr_function_view& f = look(d.function);
        const bool structs = f.kind == LR_FUNCTION_CONSTRUCTOR || f.kind == LR_FUNCTION_DESTRUCTOR;
        const bool on_object = structs || f.kind == LR_FUNCTION_METHOD || f.kind == LR_FUNCTION_CONVERSION;
        const size_t named = f.type.param_count + on_object;
        if (words.size() < named || (words.size() > named && !f.type.variadic)) throw Wrong(name + " takes " + std::to_string(named) + " values");
        // First all values: working one out may need the memory of another call.
        const lr_function_id* made = d.function;
        lr_result_layout room = {};
        if (fails || d.symbol != LR_SYMBOL_IN_LIBRARY) {
            if (f.type.variadic) throw Wrong(name + " needs a wrapper, which cannot pass `...` on");
            const auto known = made_.numbers.find({d.function, part});
            if (!wrappers) { // the first time, only what they are is asked for
                if (known == made_.numbers.end()) {
                    made_.numbers[{d.function, part}] = made_.wrapped.size();
                    made_.wrapped.push_back({d.function, nullptr, nullptr, part ? LR_WAY_CALLS_FOR_PART : LR_WAY_CALLS});
                }
                for (const std::string& w : words) value(w); // the symbols of variables
                end_passed(f, words, on_object, nullptr);
                if (!result.empty()) vars_[result] = {m_.memory(1, 1), f.type.result, 1};
                return;
            }
            if (known == made_.numbers.end()) throw Wrong("other wrappers than the first time");
            const lr_wrapper& w = wrappers->items[known->second];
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
        std::vector<lr_qual_type> variadic;
        std::vector<Place> behind;
        for (size_t i = named; i < words.size(); ++i) {
            behind.push_back(value(words[i]));
            variadic.push_back(promoted(words[i], behind.back().type));
        }
        const lr_call_plan& plan = plan_of(made, structor.variant, name, variadic);
        typename Machine::Call one = m_.begin(look(made), plan);
        const Value self = on_object ? address(value(words[0]), type_of(class_of(f))) : m_.null();
        Value out = m_.null();
        if (wraps) {
            out = m_.memory(room.size, room.align);
            m_.store_pointer(out, one.place(0));
            if (on_object) m_.store_pointer(self, one.place(1));
        } else {
            if (on_object) one.self(m_.moved(self, static_cast<uint64_t>(structor.this_offset)));
            if (structor.most_derived >= 0) one.most_derived(structor.most_derived);
            if (plan.result.mode == LR_MODE_POINTER) {
                const lr_size_align s = size_of(type.result);
                out = m_.memory(s.size, std::max<uint64_t>(s.align, plan.result.temporary_align));
                one.result(out);
            }
        }
        for (size_t i = 0; i < f.type.param_count; ++i) {
            const Place v = value(words[i + on_object]);
            const lr_qual_type wanted = f.type.params[i], passed = type.params[i + before];
            const Value to = one.place(i + before);
            if (is_reference(wanted) || (is_pointer(passed) && !is_pointer(wanted)) || one.takes_address(i + before)) m_.store_pointer(address(v, is_reference(wanted) ? look(wanted).element : wanted), to);
            else put(v, mistake == "float_widened" && plain_kind(passed) == LR_TYPE_FLOAT ? scalar(LR_TYPE_DOUBLE) : passed, to);
        }
        for (size_t i = 0; i < behind.size(); ++i) {
            const Value to = one.place(type.param_count + i);
            if (one.takes_address(type.param_count + i)) m_.store_pointer(address(behind[i], variadic[i]), to);
            else put(behind[i], mistake == "not_promoted" && plain_kind(variadic[i]) == LR_TYPE_DOUBLE ? scalar(LR_TYPE_FLOAT) : variadic[i], to);
        }
        if (f.is_virtual && !wraps && !structs && !part) { // by the object's table, as C++ does
            const lr_virtual_call& v = *ask<const lr_virtual_call*>(name, lr_virtual_call_of, class_of(f), made, LR_COMPLETE);
            const Value target = m_.load_pointer(m_.moved(m_.load_pointer(walked(self, list(v.to_vptr, v.to_vptr_count))), static_cast<uint64_t>(v.slot)));
            one.self(walked(self, list(v.to_this, v.to_this_count)));
            one.make(target);
        } else {
            one.make(m_.symbol(ask<const char*>(name, lr_function_symbol, made, structor.variant), d.dll_import && !wraps));
        }

        if (wraps) {
            m_.expect(out, room, fails, line_);
            if (fails) count_line();
            out = m_.moved(out, mistake == "result_misplaced" && plain_kind(f.type.result) < LR_TYPE_NULLPTR ? room.state_offset : room.value_offset);
        } else if (plan.result.mode == LR_MODE_DIRECT && !plan.returns_this && !result.empty()) {
            const lr_size_align s = size_of(type.result);
            out = m_.memory(s.size, s.align);
            one.take_result(out, s.size);
        }
        end_passed(f, words, on_object, wraps ? nullptr : &plan);
        if (result.empty()) return;
        if (look(f.type.result).kind == LR_TYPE_VOID) throw Wrong(name + " returns nothing");
        vars_[result] = {out, f.type.result, 1};
    }

    // The class of a parameter by value that somebody has to end.
    const lr_record_id* to_end(lr_qual_type type) {
        const lr_record_id* const r = look(type).record;
        return r && !ask<lr_record_traits>(look(r).name, lr_record_traits_of, r).dtor.trivial ? r : nullptr;
    }
    // Whether we end it, called or calling: Microsoft's functions do that themselves, for all others the caller does, also of a wrapper (no argument of a plan),
    // which only moves from it.
    bool ends(const lr_arg_plan* arg, bool called) const {
        return (arg && arg->callee_destroys) == called != (arg && mistake == "ended_by_the_other");
    }

    // What was passed by value.
    void end_passed(const lr_function_view& f, const std::vector<std::string>& words, size_t first, const lr_call_plan* plan) {
        for (size_t i = 0; i < f.type.param_count; ++i) {
            const lr_record_id* const r = to_end(f.type.params[i]);
            if (!r) continue;
            const std::string& word = words[i + first];
            const auto v = vars_.find(word);
            if (v == vars_.end() || v->second.count != 1 || look(v->second.type).record != r) throw Wrong(word + " is passed by value and gone then, so it has to be a " + look(r).name + " with a name of its own");
            if (ends(plan ? &plan->args[i] : nullptr, false)) call(structor(r, LR_FUNCTION_DESTRUCTOR), "the destructor", {word}, "", false);
            vars_.erase(word);
        }
    }

    lr_session* const s_;
    const List<lr_declaration> declarations_;
    Made& made_;
    std::map<std::string, uint64_t> constants_;
    std::map<std::string, std::string> texts_;
    std::map<std::string, Var> vars_;
    std::map<std::string, Value> infos_; // objects of type info, by their symbols
    std::vector<std::vector<std::string>> lines_;
    const lr_function_view* inside_ = nullptr; // the method or callback whose steps these are
    typename Machine::Taken* taken_ = nullptr;
    Machine& m_;
    size_t line_ = 0;
};

// What does the steps, by example of one that does nothing: the first reading only finds out which wrappers and symbols they need.
struct Nothing {
    struct Value {}; // an address, or 64 bits
    struct Call {    // place(): where the value of an argument goes, or its address if the plan passes that
        const lr_call_plan& plan;
        Value place(size_t) { return {}; }
        bool takes_address(size_t i) { return plan.args[i].mode == LR_MODE_POINTER; }
        void self(Value) {}
        void most_derived(int) {}
        void result(Value) {}
        void make(Value) {}
        void take_result(Value, uint64_t) {}
    };
    struct Taken { // what a method got
        Value parameter(size_t, uint64_t) { return {}; }
        Value result() { return {}; }
    };
    std::set<std::string> symbols; // that are not imported
    std::set<std::string> perhaps; // what a library can have, too, and then its own is the one to take

    Value null() { return {}; }
    Value number(int64_t) { return {}; }
    Value real(double) { return {}; }
    Value literal(const std::string&) { return {}; }
    Value memory(uint64_t, uint64_t) { return {}; } // zeros
    Value moved(Value, uint64_t) { return {}; }
    Value step(Value, const lr_pointer_step&) { return {}; }
    Value load(Value, uint64_t) { return {}; }
    Value load_pointer(Value) { return {}; }
    Value load_real(Value, bool) { return {}; }
    Value widened(Value, uint64_t, bool) { return {}; }
    Value converted(Value, bool) { return {}; }
    Value bits_of(Value) { return {}; }
    Value to_number(Value) { return {}; }
    Value to_pointer(Value) { return {}; }
    Value add(Value, Value) { return {}; }
    Value subtract(Value, Value) { return {}; }
    Value min(Value, Value) { return {}; }
    void store(Value, uint64_t, Value) {} // so many of its low bytes
    void store_pointer(Value, Value) {}
    void store_real(Value, bool, Value) {}
    void copy(Value, Value, Value) {}
    void print_number(Value) {}
    void print_bits(Value) {}
    void print_text(Value, bool, Value) {}
    Value symbol(const std::string& name, bool imported) {
        if (!imported) symbols.insert(name);
        return {};
    }
    Call begin(const lr_function_view&, const lr_call_plan& plan) { return {plan}; }
    void expect(Value, const lr_result_layout&, bool, size_t) {} // what a wrapper says: a value, or if it `fails` an exception, whose text is printed
    Value offset_entry(int64_t) { return {}; }
    Value inherited(const std::string&, Value, uint64_t, int64_t) { return {}; } // what the base has at this place of its table
    void set_table(const std::vector<Value>&, uint64_t, Value, uint64_t) {}
    // `in_image`: its addresses count from the start of a program or DLL.
    Value info_room(const std::string& name, uint64_t, bool in_image, bool&) {
        if (!in_image) perhaps.insert(name);
        return {};
    }
    void write_info(Value, const std::string&, bool, const std::vector<InfoField<Value>>&, const std::string&) {}
    Value handler(const lr_function_view&, const lr_call_plan&, const std::function<void(Taken&)>& body) {
        Taken taken;
        body(taken);
        return {};
    }
};

inline std::vector<const char*> texts(const std::vector<std::string>& all) {
    std::vector<const char*> to;
    for (const std::string& s : all) to.push_back(s.c_str());
    return to;
}

// The headers, and the wrappers that the steps need.
struct Opened {
    lr_session* session = nullptr;
    const lr_headers* headers = nullptr;
    Made made;
    lr_wrappers wrappers = {};
    std::string text; // the steps
    Nothing first;
    ~Opened() { if (session) lr_close(session); }

    // The headers, read with Clang. 0, or the exit code.
    int read(const linkrule::Arguments& arguments) {
        const linkrule::HeaderRequest& asked = arguments.request;
        lr_target target = LR_TARGET_INIT;
        target.arch = static_cast<lr_arch>(asked.target.arch);
        target.os = static_cast<lr_os>(asked.target.os);
        target.env = static_cast<lr_env>(asked.target.env);
        target.compiler = static_cast<lr_compiler>(asked.target.compiler);
        target.compiler_major = asked.target.compiler_major;
        target.compiler_minor = asked.target.compiler_minor;
        target.cxx_std = asked.target.cxx_std;
        if (lr_open(&target, &session) != LR_OK) return std::cerr << lr_message(nullptr) << "\n", 2;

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
        if (lr_read_headers(session, &request, arguments.texts.at("--saved").c_str(), &headers) != LR_OK) return std::cerr << lr_message(session) << "\n", 1;
        return 0;
    }
    // The same from a model, and nothing else. 0, or the exit code.
    int open(const std::string& model) {
        const std::string bytes = content(model);
        lr_target target;
        if (lr_model_target(bytes.data(), bytes.size(), &target) != LR_OK || lr_open(&target, &session) != LR_OK) return std::cerr << model << ": " << lr_message(nullptr) << "\n", 2;
        if (lr_open_model(session, bytes.data(), bytes.size(), &headers) != LR_OK) return std::cerr << model << ": " << lr_message(session) << "\n", 1;
        return 0;
    }
    // What the steps in this file need of them. `includes` are only for the text of the wrappers.
    void prepare(const std::string& steps, const std::vector<std::string>& includes = {}) {
        text = content(steps);
        Steps<Nothing>(session, *headers, made, first).read(text);
        if (made.wrapped.empty()) return;
        const std::vector<const char*> names = texts(includes);
        const lr_wrapper_request wanted = {"lr", names.data(), names.size(), made.wrapped.data(), made.wrapped.size(), nullptr};
        const lr_wrappers* written;
        if (lr_write_wrappers(session, &wanted, &written) != LR_OK) throw Wrong(std::string("wrappers: ") + lr_message(session));
        wrappers = *written;
    }

private:
    static std::string content(const std::string& path) {
        std::ifstream file(path, std::ios::binary);
        std::stringstream all;
        all << file.rdbuf();
        return all.str();
    }
};

} // namespace steps
