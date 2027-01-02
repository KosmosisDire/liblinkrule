#include "linkrule/wrappers.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "records.hpp"
#include "spelling.hpp"

namespace linkrule {

namespace {
SpellingPlace place(const Abi& abi) {
    // Clang 7 does not see the definition that an explicit instantiation makes of a friend with `auto`.
    const Target& t = abi.target;
    const bool old = (t.compiler == Compiler::Clang && t.compiler_major < 8) || (t.compiler == Compiler::AppleClang && t.compiler_major < 11);
    return SpellingPlace{"linkrule_text::", "LINKRULE_", false, t.cxx_std >= 17, t.cxx_std >= 14 && !old ? SpellingPlace::ByAlias : SpellingPlace::Refused};
}

std::string text_of(uint64_t n) { return std::to_string(n); }

bool is_identifier(const std::string& s) {
    return !s.empty() && !std::isdigit(static_cast<unsigned char>(s[0])) &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) { return c < 128 && (std::isalnum(c) || c == '_'); });
}

// Integers up to 64 bits, float and double: what C has on every target.
bool is_simple(TypeKind kind) {
    return (kind >= TypeKind::Bool && kind <= TypeKind::ULongLong) || kind == TypeKind::Float || kind == TypeKind::Double;
}

// Whether a value of the type can be made from another one, which its owner no longer needs unless it is `constant`.
struct Taking {
    bool possible = true;
    bool by_copy = false; // the move is deleted, so it has to be asked for a copy
};
Result<Taking> taking(const Session& session, QualType type, bool constant) {
    Taking t;
    if (type.type->kind != TypeKind::Record) return t;
    const Result<RecordTraits> traits = traits_of(session.records(), *type.type->record);
    if (!traits) return traits.error();
    typedef RecordTraits::Member Member;
    const bool copy = traits->copy_ctor.state == Member::Usable;
    t.by_copy = traits->move_ctor.state == Member::Deleted && copy;
    t.possible = !traits->abstract && (copy || (!constant && traits->move_ctor.state == Member::Usable));
    return t;
}

// One wrapper. The first error wins.
class Writer {
public:
    Writer(const Session& session, Context& context, const std::string& unit, const WrapperItem& item)
        : session_(session), abi_(session.abi()), c_(context), unit_(unit), item_(item), speller_(place(abi_)) {}

    const std::map<std::string, std::string>& hidden() const { return speller_.hidden(); }

    Result<Wrapper> write(std::string& source) {
        signature_.result = c_.scalar(TypeKind::Void);
        add("out", c_.pointer(c_.scalar(TypeKind::Void)));
        if (item_.way == WrapperItem::Defines || item_.way == WrapperItem::DefinesOwn)
            return item_.function ? implemented(source) : invalid("there is no function to implement");
        std::string call;
        if (item_.function) call = function(*item_.function);
        else if (item_.variable) call = variable(*item_.variable);
        else fail(invalid("there is nothing to wrap"));
        if (!error_.message.empty()) return error_;
        Wrapper w;
        lay_out(w.result);

        std::string body = asserts_ + "    char* const at = static_cast<char*>(out);\n";
        const ResultLayout& r = w.result;
        const std::string state = state_type(r);
        const auto literal = [&](int64_t n) { return state_text(state, n); };
        body += "    " + state + " state = " + literal(r.value_state) + ";\n    LINKRULE_TRY {\n";
        const std::string room = "::new (static_cast<void*>(at + " + text_of(r.value_offset) + ")) ";
        if (!result_.type) body += "        " + call + ";\n";
        else if (is_reference(result_))
            body += "        " + room + "Address(linkrule_text::address<Value>(" + call + "));\n";
        else body += "        " + room + "Value(" + call + ");\n";
        body += "    }\n    LINKRULE_CATCH(" + unit_ + "_failed, state, " + literal(r.exception_state) + ", " + literal(r.other_state) +
                ", at + " + text_of(r.text_offset) + ", at + " + text_of(r.length_offset) + ")\n";
        body += "    ::std::memcpy(at + " + text_of(r.state_offset) + ", &state, sizeof state);\n";
        w.function = c_function(identity_ + call);
        return finish(w, "\nextern \"C\" LINKRULE_EXPORT " + c_head(*w.function) + " {\n" + body + "}\n", source);
    }

private:
    // The function that C can call or define. Its symbol is one of what is wrapped alone, so that it does not change with the layout.
    const Function* c_function(const std::string& wrapped) {
        Function& f = *c_.new_function();
        f.extern_c = true;
        f.type = c_.function(signature_)->function;
        f.name = unit_ + "_" + name_ + "_" + hash_of(wrapped);
        return &f;
    }

    std::string c_head(const Function& f) {
        std::string params;
        for (size_t i = 0; i < signature_.params.size(); ++i)
            params += (i ? ", " : "") + spell(signature_.params[i]) + " " + names_[i];
        return "void " + f.name + "(" + params + ") noexcept";
    }

    Result<Wrapper> finish(const Wrapper& w, const std::string& text, std::string& source) {
        const Result<std::string> all = speller_.finish(text);
        if (!all) return all.error();
        if (!error_.message.empty()) return error_;
        source = *all;
        return w;
    }

    // ---- The other way: a C++ function that calls the C function, which the language defines, and returns or throws what it says.
    Result<Wrapper> implemented(std::string& source) {
        const Function& f = *item_.function;
        const bool own = item_.way == WrapperItem::DefinesOwn;
        if (!f.type) return invalid("the function has no type");
        if (f.kind == FunctionKind::Constructor)
            return unsupported("implementing a constructor: C++ has made the bases and fields before its body begins");
        if (f.type->is_noexcept || f.kind == FunctionKind::Destructor)
            return invalid("a destructor or noexcept function cannot throw: implement it directly, as call_plan() says");
        if (f.type->variadic) return unsupported("a function with `...`: which arguments it gets is not known");
        if (f.is_deleted) return invalid("the function is deleted");
        if (f.is_template) return unsupported("implementing a specialization of a template");
        if (!own && f.symbol == Symbol::InEachFile) return unsupported("implementing a function that each source file has for itself");
        if (!own && f.friend_of) return unsupported("implementing a friend that only its class declares");
        const bool on_object = f.kind == FunctionKind::Method || f.kind == FunctionKind::Conversion;
        const Record* self = f.scope && f.scope->kind == ScopeKind::Record ? f.scope->record : nullptr;
        if (!own && !self && (on_object || f.kind == FunctionKind::StaticMethod)) return invalid("a member function outside of a class");
        for (const Scope* s = own ? nullptr : f.scope; s; s = s->parent)
            if (s->kind == ScopeKind::Record && s->record && s->record->is_template) return unsupported("implementing a member of a class template");
        name_ = is_identifier(f.name) ? f.name : f.op != Operator::None ? "operator" : "function";

        // As it is defined: what is const about a parameter itself is no part of the type.
        FunctionType type = *f.type;
        for (QualType& p : type.params) {
            if (!p.type) return invalid("a type is missing");
            p.quals = QualNone;
        }
        const std::string result = speller_.result_and_convention(type), qualifiers = Speller::qualifiers(type);
        const std::string params = speller_.params(type, [](QualType) { return true; }) + qualifiers;
        std::string in_front, wrapped = result, head; // `wrapped` is what the symbol is made of
        if (own) {
            Speller scope(place(abi_)); // the language's class, which C++ need not be able to say
            wrapped += scope.scope(f.scope) + name_ + params;
            Function& mine = *c_.new_function();
            mine.name = unit_ + "_" + name_ + "_" + hash_of(wrapped) + "_cpp";
            mine.type = f.type;
            if (on_object) {
                Record& r = *c_.new_record();
                r.name = mine.name;
                r.complete = true;
                self = &r;
                mine.name = "call";
                mine.kind = FunctionKind::Method;
                mine.scope = c_.scope_of(self);
                in_front = "struct LINKRULE_EXPORT " + r.name + " { " + result + "call" + params + "; };\n";
                head = result + r.name + "::call" + params;
            } else {
                in_front = "LINKRULE_EXPORT " + result + mine.name + params + ";\n";
                head = result + mine.name + params;
            }
            defined_ = &mine;
        } else {
            const std::string scope = speller_.scope(f.scope), name = speller_.function_name(f, type.result);
            wrapped += scope + name + params;
            if (scope == "::") { // GCC wants no :: in front of what it defines there, so what the headers say is asked before
                in_front = "static_assert(sizeof(static_cast<" + spell(c_.pointer(c_.function(type))) + ">(&::" + name + ")) != 0, \"\");\n";
                head = result + name + params;
            } else { // without the first ::, which would belong to the result in front of it
                head = (f.kind == FunctionKind::Conversion ? "" : result) + scope.substr(2) + name + params;
            }
            defined_ = &f;
        }

        std::string args = "at";
        if (on_object) {
            // The text's own class means nothing to the language.
            add("self", c_.pointer(QualType(own ? c_.scalar(TypeKind::Void) : c_.record(self), type.this_quals)));
            args += ", this";
        }
        for (size_t i = 0; i < type.params.size(); ++i) {
            const QualType p = type.params[i];
            const std::string name = "p" + std::to_string(i);
            const Passed how = passed(p);
            add(name, how.type);
            if (how.way == Passed::AsInteger) args += ", static_cast<" + spell(how.type) + ">(" + name + ")";
            else if (how.way == Passed::AsItIs) args += ", " + name;
            else args += ", ::std::addressof(" + name + ")";
            if (how.way == Passed::ByAddress) name_type("A" + std::to_string(i), p, false);
        }
        value(type.result);
        bool by_copy = false;
        if (result_.type && !is_reference(result_)) {
            const Result<Taking> take = taking(session_, result_, false);
            if (!take) return take.error();
            if (!take->possible) return unsupported("implementing a function whose result can be neither moved nor copied");
            by_copy = take->by_copy;
        }

        Wrapper w;
        lay_out(w.result);
        w.function = c_function(wrapped);
        w.defined = defined_;
        const ResultLayout& r = w.result;
        const std::string state = state_type(r);
        const auto literal = [&](int64_t n) { return state_text(state, n); };
        std::string body = asserts_ + "    alignas(" + text_of(r.align) + ") char at[" + text_of(r.size) + "];\n";
        body += "    " + w.function->name + "(" + args + ");\n    " + state + " state;\n";
        body += "    ::std::memcpy(&state, at + " + text_of(r.state_offset) + ", sizeof state);\n";
        body += "    if (state != " + literal(r.value_state) + ")\n        " + unit_ + "_throw(state == " + literal(r.exception_state) + " || state == " +
                literal(r.other_state) + " ? at + " + text_of(r.text_offset) + " : nullptr, state == " + literal(r.exception_state) + ");\n";
        const std::string there = "at + " + text_of(r.value_offset);
        if (result_.type && is_reference(result_)) {
            body += "    Address value;\n    ::std::memcpy(&value, " + there + ", sizeof value);\n    return static_cast<Value>(*value);\n";
        } else if (result_.type) {
            body += "    const linkrule_text::Ended<Value> value = {static_cast<Value*>(static_cast<void*>(" + there + "))};\n";
            body += std::string("    return static_cast<") + (by_copy ? "const Value&" : "Value&&") + ">(*value.at);\n";
        }
        return finish(w, "\nextern \"C\" " + c_head(*w.function) + ";\n" + in_front + head + " {\n" + body + "}\n", source);
    }

    void fail(const Error& error) {
        if (error_.message.empty()) error_ = error;
    }
    std::string spell(QualType type) { return speller_.type(type); }

    void add(const std::string& name, QualType type) {
        signature_.params.push_back(type);
        names_.push_back(name);
    }

    // A name for a type, and that the compiler has the same idea of it. Without an answer there is nothing to compare, and a name that is
    // not `used` elsewhere would be one too many for some warnings.
    Result<SizeAlign> name_type(const std::string& name, QualType type, bool used) {
        const Result<SizeAlign> size = session_.records().size_of(type);
        if (size || used) asserts_ += "    typedef " + spell(type) + " " + name + ";\n";
        if (size) {
            // What stands beside a char shows the alignment, which alignof of a scalar does not on every target. Nothing can hold an
            // abstract class, and of a class alignof is right.
            bool abstract = false;
            if (type.type->kind == TypeKind::Record) {
                const Result<RecordTraits> traits = traits_of(session_.records(), *type.type->record);
                abstract = traits && traits->abstract;
            }
            asserts_ += "    static_assert(sizeof(" + name + ") == " + text_of(size->size) + " && " +
                        (abstract ? "alignof(" + name + ") == " + text_of(size->align)
                                  : "sizeof(linkrule_text::Beside<" + name + ">) == " + text_of(size->size + size->align)) +
                        ", \"liblinkrule was asked about another library or compiler\");\n";
        }
        return size;
    }

    static std::string state_type(const ResultLayout& r) {
        return r.state_size == 1 ? "unsigned char" : r.state_size == 2 ? "unsigned short" : r.state_size == 4 ? "unsigned int" : "unsigned long long";
    }
    static std::string state_text(const std::string& type, int64_t n) {
        return "static_cast<" + type + ">(" + text_of(static_cast<uint64_t>(n)) + "ull)";
    }

    // How C has a parameter of C++, in both directions.
    struct Passed {
        enum Way { AsItIs, AsInteger, AsReference, ByAddress } way;
        QualType type; // for C
    };
    Passed passed(QualType type) {
        const Type& t = *type.type;
        if (is_reference(type)) return {Passed::AsReference, c_.pointer(t.element)};
        if (is_simple(t.kind) || t.kind == TypeKind::Pointer) return {Passed::AsItIs, type};
        if (t.kind == TypeKind::Enum && t.enumeration->underlying.type && is_simple(t.enumeration->underlying.type->kind))
            return {Passed::AsInteger, t.enumeration->underlying};
        return {Passed::ByAddress, c_.pointer(type)};
    }

    // The parameter of the wrapper, and what C++ gets: always exactly the type of its own parameter.
    std::string argument(QualType type, size_t index) {
        const std::string name = "a" + std::to_string(index);
        if (!type.type) return fail(invalid("a type is missing")), "";
        type.quals = QualNone;
        const Type& t = *type.type;
        if (!is_reference(type) && t.kind != TypeKind::Record) exactly_.push_back("linkrule_text::Exactly<" + spell(type) + ">");
        const Passed how = passed(type);
        add(name, how.type);
        if (how.way == Passed::AsItIs || how.way == Passed::AsInteger) return "static_cast<" + spell(type) + ">(" + name + ")";
        if (how.way == Passed::AsReference) {
            exactly_.push_back(spell(type));
            return "static_cast<" + spell(type) + ">(*" + name + ")";
        }
        const Result<Taking> take = taking(session_, type, false);
        if (!take) return fail(take.error()), "";
        if (!take->possible) return fail(unsupported("a parameter that can be neither moved nor copied")), "";
        name_type("A" + std::to_string(index), type, false);
        const std::string from = spell(take->by_copy ? QualType(c_.lvalue_ref(QualType(&t, QualConst))) : QualType(c_.rvalue_ref(type)));
        if (t.kind == TypeKind::Record) exactly_.push_back(from); // cl wants to move it once more from anything else
        return "static_cast<" + from + ">(*" + name + ")";
    }

    // Why C++ does not surely find this friend by its arguments, or null. It looks into the class of an argument, its bases and the class around it,
    // and for an enumeration into the class around it (Qt's Q_ENUM).
    static const char* unreachable_friend(const Function& f) {
        if (f.is_template) return "a template that only a class declares, as its friend: nobody can say which one is meant";
        for (QualType p : f.type->params) {
            while (p.type && (is_reference(p) || p.type->kind == TypeKind::Pointer)) p = p.type->element;
            if (p.type && p.type->kind == TypeKind::Enum) {
                const Scope* const around = p.type->enumeration->scope;
                if (around && around->kind == ScopeKind::Record && around->record == f.friend_of) return nullptr;
            }
            if (!p.type || p.type->kind != TypeKind::Record) continue;
            const Record& r = *p.type->record;
            std::set<const Record*> looked_at;
            collect_bases(r, looked_at);
            if (r.scope && r.scope->kind == ScopeKind::Record) looked_at.insert(r.scope->record);
            if (looked_at.count(f.friend_of)) return nullptr;
        }
        return "a friend that only its class declares, and that takes neither it, nor a class derived from it, nor a type inside it: C++ has no way to call it";
    }

    std::string function(const Function& f) {
        if (!f.type) return fail(invalid("the function has no type")), "";
        if (f.type->variadic) return fail(unsupported("a function with `...`: which arguments it gets is not known")), "";
        const bool part = item_.way == WrapperItem::CallsForPart;
        if (part && f.kind != FunctionKind::Constructor && f.kind != FunctionKind::Destructor) return fail(invalid("only a constructor or destructor is for a part of an object")), "";
        if (f.access != Access::Public && !(part && f.access == Access::Protected)) return fail(unsupported("a function that is not public")), "";
        if (f.is_deleted) return fail(invalid("the function is deleted")), "";
        const bool structor = f.kind == FunctionKind::Constructor || f.kind == FunctionKind::Destructor;
        const bool on_object = structor || f.kind == FunctionKind::Method || f.kind == FunctionKind::Conversion;
        const Record* const self = f.scope && f.scope->kind == ScopeKind::Record ? f.scope->record : nullptr;
        if (!self && (on_object || f.kind == FunctionKind::StaticMethod)) return fail(invalid("a member function outside of a class")), "";
        if (const char* const why = f.friend_of ? unreachable_friend(f) : nullptr) return fail(unsupported(why)), "";
        const std::string& word = structor ? self->name : f.name;
        name_ = is_identifier(word) ? word : f.op != Operator::None ? "operator" : "function";

        FunctionType type = *f.type;
        type.is_noexcept = false; // a pointer to a function that promises it becomes one without
        if (on_object) {
            // First of all, so that a wrong size is said about the class and not about what follows from it.
            identity_ = spell(c_.record(self)) + " ";
            name_type("lr_Self", c_.record(self), structor); // a class may have a member `Self`, which `self->~Self()` would find first
            add("self", c_.pointer(QualType(c_.record(self), type.this_quals)));
        }
        std::string args;
        for (size_t i = 0; i < type.params.size(); ++i) args += (i ? ", " : "") + argument(type.params[i], i);
        if (structor) return whole(f, *self, args);

        result(type.result);
        return callee(f, type, self, on_object) + "(" + args + ")";
    }

    // How a wrapper names the function it calls: by its address as exactly this type, so that no other overload is taken. A friend that only
    // a class declares has no address that C++ can say. It is found by its arguments, as C++ programs call it, and nothing fits better than
    // it does: the arguments have exactly the types of its parameters. That there is such a function is asked as for a constructor.
    std::string callee(const Function& f, const FunctionType& type, const Record* self, bool on_object) {
        if (f.friend_of) {
            const std::string name = speller_.function_name(f, type.result);
            std::string some;
            for (const std::string& a : exactly_) some += (some.empty() ? "" : ", ") + ("linkrule_text::some<" + a + ">()");
            QualType gives = type.result;
            if (gives.type && gives.type->kind != TypeKind::Record) gives.quals = QualNone; // as the result of a call
            asserts_ += "    static_assert(::std::is_same<decltype(" + name + "(" + some + ")), " + spell(gives) +
                        ">::value, \"the class has no friend with exactly these parameters and this result\");\n";
            identity_ += speller_.scope_beside(f.scope) + " friend ";
            return name;
        }
        const std::string name = speller_.scope_beside(f.scope) + speller_.function_name(f, type.result);
        const bool has_args = f.is_template && f.kind != FunctionKind::Conversion;
        const std::string address = "(&" + (has_args ? speller_.with_args(name, f.template_args) : name) + ")";
        const Type* const proto = c_.function(type);
        if (!on_object) return "static_cast<" + spell(c_.pointer(proto)) + ">" + address;
        std::string object = "*self";
        if (type.ref_qual == RefQual::RValue)
            object = "static_cast<" + spell(c_.rvalue_ref(QualType(c_.record(self), type.this_quals))) + ">(*self)";
        return "((" + object + ").*static_cast<" + spell(c_.member_pointer(self, proto)) + ">" + address + ")";
    }

    // The class that a language's own class has as its base, as a part: `Part` is derived from it, and has what C++ wants before there can
    // be an object. Its table is there only until the language stores its own. The compiler has to write all that is in it, so
    // the virtual functions of the base that are inline get their symbols here.
    bool declare_part(const Record& self, const std::string& args, bool constructs) {
        if (has_virtual_bases(self)) return fail(unsupported("a part with virtual bases, which only the whole object constructs")), false;
        std::string inside;
        if (constructs) {
            std::string params;
            for (size_t i = 2; i < names_.size(); ++i) params += (i > 2 ? ", " : "") + spell(signature_.params[i]) + " " + names_[i];
            inside = "        Part(" + params + ") : lr_Self(" + args + ") {}\n";
        }
        if (has_virtual_functions(self)) {
            const Result<VirtualTables> tables = virtual_tables(session_, self);
            if (!tables) return fail(tables.error()), false;
            std::set<std::string> written;
            for (const Vtable& t : tables->vtables)
                for (const VtableEntry& e : t.entries) {
                    if (e.kind != VtableEntry::Pure || e.function->kind == FunctionKind::Destructor) continue;
                    FunctionType type = *e.function->type;
                    const std::string head = (e.function->kind == FunctionKind::Conversion ? "" : speller_.result_and_convention(type)) +
                                             speller_.function_name(*e.function, type.result) + speller_.params(type) + Speller::qualifiers(type);
                    if (written.insert(head).second) inside += "        " + head + " override { ::std::abort(); }\n";
                }
        }
        asserts_ += "    struct Part : lr_Self {\n" + inside + "    };\n    static_assert(sizeof(Part) == sizeof(lr_Self), \"a part has nothing of its own\");\n";
        return true;
    }

    // A constructor or destructor.
    std::string whole(const Function& f, const Record& self, const std::string& args) {
        const Result<RecordTraits> traits = traits_of(session_.records(), self);
        if (!traits) return fail(traits.error()), "";
        if (f.kind == FunctionKind::Destructor) {
            if (traits->dtor.state != RecordTraits::Member::Usable)
                return fail(invalid("the destructor of '" + self.name + "' is deleted")), "";
            if (item_.way == WrapperItem::CallsForPart) { // not by the table, which is the language's
                if (!declare_part(self, args, false)) return "";
                identity_ += "Part ";
                return "static_cast<Part*>(self)->Part::~Part()";
            }
            return "static_cast<void>(self), self->~lr_Self()"; // cl calls `self` unused if there is nothing to do
        }
        if (item_.way == WrapperItem::CallsForPart) {
            if (!declare_part(self, args, true)) return "";
            std::string given;
            for (size_t i = 2; i < names_.size(); ++i) given += (i > 2 ? ", " : "") + names_[i];
            identity_ += args + " ";
            return "::new (static_cast<void*>(self)) Part(" + given + ")";
        }
        if (traits->abstract) return fail(invalid("'" + self.name + "' is abstract: it is only a base")), "";
        if (f.is_template) return "::new (static_cast<void*>(self)) lr_Self(" + args + ")"; // C++ has no way to say which: it picks by the types
        std::string exactly;
        for (const std::string& a : exactly_) exactly += (exactly.empty() ? "" : ", ") + a;
        asserts_ += "    static_assert(linkrule_text::Makes<lr_Self>::from<" + exactly +
                    ">(0), \"the class has no constructor with exactly these parameters\");\n";
        return "::new (static_cast<void*>(self)) lr_Self(" + args + ")";
    }

    std::string variable(const Variable& v) {
        if (!v.type.type) return fail(invalid("the variable has no type")), "";
        if (v.access != Access::Public) return fail(unsupported("a variable that is not public")), "";
        name_ = is_identifier(v.name) ? v.name : "variable";
        const std::string name = speller_.scope_beside(v.scope) + v.name;
        if (v.name.empty()) return fail(invalid("the variable has no name")), "";
        asserts_ += "    static_assert(::std::is_same<decltype(" + name + "), " + spell(v.type) +
                    ">::value, \"liblinkrule was told another type\");\n";
        result(is_reference(v.type) ? v.type : QualType(c_.lvalue_ref(v.type)));
        return is_reference(v.type) ? "static_cast<Value>(" + name + ")" : name;
    }

    void result(QualType type) {
        value(type);
        if (!result_.type || is_reference(result_)) return;
        const Result<Taking> take = taking(session_, result_, type.quals & QualConst);
        if (!take) return fail(take.error());
        if (abi_.target.cxx_std >= 17) return; // what a function returns is made in place
        if (!take->possible || take->by_copy) fail(unsupported("a result that can be neither moved nor copied, before C++17"));
    }

    // What the result holds, and its names in the text.
    void value(QualType type) {
        if (!type.type) return fail(invalid("a type is missing"));
        if (type.type->kind == TypeKind::Void) return;
        type.quals = QualNone;
        result_ = type;
        if (is_reference(type)) {
            asserts_ += "    typedef " + spell(type) + " Value;\n";
            asserts_ += "    typedef " + spell(c_.pointer(type.type->element)) + " Address;\n";
            value_ = SizeAlign{abi_.facts.pointer_size, abi_.facts.pointer_size};
            return;
        }
        const Result<SizeAlign> size = name_type("Value", type, true);
        if (!size) return fail(size.error());
        value_ = *size;
    }

    void lay_out(ResultLayout& r) {
        const uint64_t pointer = abi_.facts.pointer_size;
        const uint64_t align = std::max<uint64_t>(value_.align, 1);
        if (!item_.result) {
            r.align = std::max(align, pointer);
            r.value_offset = r.text_offset = round_up(r.state_size, r.align);
            r.length_offset = r.text_offset + pointer;
            r.size = round_up(r.value_offset + std::max(value_.size, 2 * pointer), r.align);
            return;
        }
        r = *item_.result;
        const unsigned n = r.state_size;
        if (n != 1 && n != 2 && n != 4 && n != 8) return fail(invalid("the state of a result has 1, 2, 4 or 8 bytes"));
        const auto fits = [&](int64_t v) { return n == 8 || (v >= -(int64_t(1) << (8 * n - 1)) && v < int64_t(1) << 8 * n); };
        const auto same = [&](int64_t a, int64_t b) { return n == 8 ? a == b : ((a ^ b) & ((int64_t(1) << 8 * n) - 1)) == 0; };
        if (!fits(r.value_state) || !fits(r.exception_state) || !fits(r.other_state))
            return fail(invalid("a state does not fit its bytes"));
        if (same(r.value_state, r.exception_state) || same(r.value_state, r.other_state))
            return fail(invalid("a value and an exception have the same state"));
        if (!r.align || r.align & (r.align - 1) || r.align < align || (value_.size && r.value_offset % align) || r.state_offset % n)
            return fail(invalid("the value or the state of a result is not aligned"));
        const auto inside = [&](uint64_t at, uint64_t size) { return at <= r.size && size <= r.size - at; };
        const auto apart = [](uint64_t a, uint64_t size_a, uint64_t b, uint64_t size_b) { return a + size_a <= b || b + size_b <= a; };
        if (!inside(r.state_offset, n) || !inside(r.value_offset, value_.size) || !inside(r.text_offset, pointer) ||
            !inside(r.length_offset, pointer))
            return fail(invalid("a result is larger than its memory"));
        if (!apart(r.state_offset, n, r.value_offset, value_.size) || !apart(r.state_offset, n, r.text_offset, pointer) ||
            !apart(r.state_offset, n, r.length_offset, pointer) || !apart(r.text_offset, pointer, r.length_offset, pointer))
            return fail(invalid("two parts of a result share their memory"));
    }

    const Session& session_;
    const Abi& abi_;
    Context& c_;
    const std::string& unit_;
    const WrapperItem& item_;
    Speller speller_;
    FunctionType signature_;
    std::vector<std::string> names_; // of its parameters
    std::string name_, asserts_;
    std::vector<std::string> exactly_; // the types of its arguments, for a function that has no address
    std::string identity_;           // what the text of the call leaves out
    const Function* defined_ = nullptr; // the other way: the C++ function
    QualType result_;                // none for void
    SizeAlign value_ = SizeAlign{0, 1};
    Error error_ = Error{Errc::Unsupported, ""}; // without a message: none
};
} // namespace

Result<Wrappers> write_wrappers(const Session& session, Context& context, const std::string& unit, const std::vector<std::string>& includes,
                                const std::vector<WrapperItem>& items, const std::string& error) {
    if (!is_identifier(unit)) return invalid("the unit begins every symbol, so it has to be an identifier");
    Wrappers all;
    std::string functions;
    bool implements = false;
    std::set<std::string> symbols;
    std::map<std::string, std::string> hidden;
    for (const WrapperItem& item : items) {
        std::string source;
        Writer writer(session, context, unit, item);
        Result<Wrapper> one = writer.write(source);
        if (one && !symbols.insert(one->function->name).second) one = invalid("the same is wrapped twice");
        else if (one) {
            functions += source;
            implements |= item.way == WrapperItem::Defines || item.way == WrapperItem::DefinesOwn;
            hidden.insert(writer.hidden().begin(), writer.hidden().end());
        }
        all.items.push_back(one);
    }

    std::string& s = all.source;
    for (const std::string& name : includes) s += "#include " + (name[0] == '<' || name[0] == '"' ? name : '"' + name + '"') + "\n";
    s += R"(#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <new>
#include <type_traits>
)";
    if (implements) s += "#include <stdexcept>\n";
    s += R"(#if defined __GNUC__ && !defined __clang__
#pragma GCC diagnostic ignored "-Wuseless-cast" // the casts say which types the call has, also where it has them already
#endif
#ifndef LINKRULE_EXPORT
#define LINKRULE_EXPORT
#endif
)";
    s += "#ifndef LINKRULE_TEXT\n#define LINKRULE_TEXT\n" + spelling_helpers(place(session.abi())) + R"(#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324) // cl says of a class with alignas that it has room at the end
#endif
namespace linkrule_text {
template <class T, class U> struct Same {};
template <class T> struct Same<T, T> { typedef T type; };
// Converts to T and to nothing else that a T would convert to: long is not int.
template <class T> struct Exactly { template <class U, class = typename Same<T, U>::type> operator U() const; };
template <class T> T some();
template <class C> struct Makes {
    template <class... A> static constexpr decltype(::new (static_cast<void*>(nullptr)) C(some<A>()...), true) from(int) { return true; }
    template <class... A> static constexpr bool from(...) { return false; }
};
// Where a reference leads. For a named one GCC 13 warns that it could lead to an argument.
template <class R> inline auto address(R&& r) noexcept -> decltype(::std::addressof(r)) { return ::std::addressof(r); }
// Its size has the alignment that a field gets: cl's alignof(decltype(nullptr)) is 1.
template <class T> struct Beside { char before; T value; };
// Ends what the language made, when it has been moved out or the move has thrown.
template <class T> struct Ended { T* at; ~Ended() { at->~T(); } };
}
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#endif
)";
    if (functions.find("linkrule_text::Vec<") != std::string::npos)
        s += "#ifndef LINKRULE_VECTORS\n#define LINKRULE_VECTORS\n" + vector_helpers(place(session.abi())) + "#endif\n";
    if (!hidden.empty()) s += "#ifndef LINKRULE_HIDDEN\n#define LINKRULE_HIDDEN\n" + hidden_helpers(place(session.abi())) + "#endif\n";
    for (const auto& one : hidden) s += introduce(place(session.abi()), one.first, one.second);
    s += "#ifndef LINKRULE_FREE_ELSEWHERE\nextern \"C\" LINKRULE_EXPORT void " + unit + "_free(void* text) noexcept { ::std::free(text); }\n#endif\n";
    s += "#if defined __cpp_exceptions || defined __EXCEPTIONS || defined _CPPUNWIND\n";
    // One `catch` in each wrapper and the rest here: with cl, a second one takes a third of the room that a small wrapper needs.
    s += "static inline bool " + unit + R"(_failed(char* text_at, char* length_at) noexcept {
    const char* what = nullptr;
    bool is_exception = false;
    try { throw; } // the one that the wrapper has caught, which keeps it
    catch (const ::std::exception& e) { what = e.what(); is_exception = true; }
    catch (...) {}
    ::std::size_t length = what ? ::std::strlen(what) : 0;
    char* const text = what ? static_cast<char*>(::std::malloc(length + 1)) : nullptr;
    if (text) ::std::memcpy(text, what, length + 1);
    else length = 0;
    ::std::memcpy(text_at, &text, sizeof text);
    ::std::memcpy(length_at, &length, sizeof length);
    return is_exception;
}
#define LINKRULE_TRY try
#define LINKRULE_CATCH(failed, state, on_exception, on_other, text_at, length_at) \
    catch (...) { state = failed(text_at, length_at) ? on_exception : on_other; }
#else
#define LINKRULE_TRY
#define LINKRULE_CATCH(failed, state, on_exception, on_other, text_at, length_at)
#endif
)";
    if (implements)
        s += R"(#if !(defined __cpp_exceptions || defined __EXCEPTIONS || defined _CPPUNWIND)
#error "without exceptions an error of the language has nowhere to go: implement these functions directly"
#endif
static_assert(::std::is_constructible<)" + error + R"(, const char*>::value, "what is thrown is made from a text");
#ifndef LINKRULE_FREE_ELSEWHERE
extern "C" LINKRULE_EXPORT char* )" + unit + R"(_alloc(::std::size_t length) noexcept {
    char* const text = length + 1 ? static_cast<char*>(::std::malloc(length + 1)) : nullptr;
    if (text) text[length] = 0;
    return text;
}
#endif
[[noreturn]] static void )" + unit + R"(_throw(const char* text_at, bool with_text) {
    struct Text { char* text; ~Text() { ::std::free(text); } } error = {nullptr};
    if (text_at) ::std::memcpy(&error.text, text_at, sizeof error.text);
    const char* const what = error.text ? error.text : !text_at ? "a result with an unknown state" : with_text ? "an error without a text" : "an exception that is no std::exception";
    throw )" + error + R"((what);
}
)";
    s += functions;
    return all;
}

} // namespace linkrule
