// The Itanium C++ ABI, 5.1 "External Names (a.k.a. Mangling)". Section numbers below are from that document.
#include <algorithm>
#include <iterator>
#include <set>

#include "src/names.hpp"
#include "src/records.hpp"

namespace linkrule {

namespace {
const char* scalar_code(TypeKind kind) { // 5.1.5.2
    switch (kind) {
    case TypeKind::Void: return "v";
    case TypeKind::Bool: return "b";
    case TypeKind::Char: return "c";
    case TypeKind::SChar: return "a";
    case TypeKind::UChar: return "h";
    case TypeKind::WChar: return "w";
    case TypeKind::Char8: return "Du";
    case TypeKind::Char16: return "Ds";
    case TypeKind::Char32: return "Di";
    case TypeKind::Short: return "s";
    case TypeKind::UShort: return "t";
    case TypeKind::Int: return "i";
    case TypeKind::UInt: return "j";
    case TypeKind::Long: return "l";
    case TypeKind::ULong: return "m";
    case TypeKind::LongLong: return "x";
    case TypeKind::ULongLong: return "y";
    case TypeKind::Int128: return "n";
    case TypeKind::UInt128: return "o";
    case TypeKind::Float16: return "DF16_";
    case TypeKind::Float: return "f";
    case TypeKind::Double: return "d";
    case TypeKind::LongDouble: return "e";
    case TypeKind::Float128: return "g";
    case TypeKind::NullPtr: return "Dn";
    default: return nullptr;
    }
}

const char* operator_code(Operator op, bool unary) { // 5.1.4.1
    switch (op) {
    case Operator::None: break;
    case Operator::New: return "nw";
    case Operator::NewArray: return "na";
    case Operator::Delete: return "dl";
    case Operator::DeleteArray: return "da";
    case Operator::Plus: return unary ? "ps" : "pl";
    case Operator::Minus: return unary ? "ng" : "mi";
    case Operator::Star: return unary ? "de" : "ml";
    case Operator::Amp: return unary ? "ad" : "an";
    case Operator::Slash: return "dv";
    case Operator::Percent: return "rm";
    case Operator::Caret: return "eo";
    case Operator::Pipe: return "or";
    case Operator::Tilde: return "co";
    case Operator::Exclaim: return "nt";
    case Operator::Equal: return "aS";
    case Operator::Less: return "lt";
    case Operator::Greater: return "gt";
    case Operator::PlusEqual: return "pL";
    case Operator::MinusEqual: return "mI";
    case Operator::StarEqual: return "mL";
    case Operator::SlashEqual: return "dV";
    case Operator::PercentEqual: return "rM";
    case Operator::CaretEqual: return "eO";
    case Operator::AmpEqual: return "aN";
    case Operator::PipeEqual: return "oR";
    case Operator::LessLess: return "ls";
    case Operator::GreaterGreater: return "rs";
    case Operator::LessLessEqual: return "lS";
    case Operator::GreaterGreaterEqual: return "rS";
    case Operator::EqualEqual: return "eq";
    case Operator::ExclaimEqual: return "ne";
    case Operator::LessEqual: return "le";
    case Operator::GreaterEqual: return "ge";
    case Operator::Spaceship: return "ss";
    case Operator::AmpAmp: return "aa";
    case Operator::PipePipe: return "oo";
    case Operator::PlusPlus: return "pp";
    case Operator::MinusMinus: return "mm";
    case Operator::Comma: return "cm";
    case Operator::ArrowStar: return "pm";
    case Operator::Arrow: return "pt";
    case Operator::Call: return "cl";
    case Operator::Subscript: return "ix";
    case Operator::Coawait: return "aw";
    }
    return "";
}

// Whether `args` starts with char and continues with std::NAME<char> for each of `rest`.
bool is_char_and(const std::vector<TemplateArg>& args, const std::vector<std::string>& rest) {
    const auto is_char = [](const TemplateArg& a) {
        return a.kind == TemplateArg::TypeArg && a.type.type && a.type.type->kind == TypeKind::Char && !a.type.quals;
    };
    if (args.size() != rest.size() + 1 || !is_char(args[0])) return false;
    for (size_t i = 0; i < rest.size(); ++i) {
        const TemplateArg& a = args[i + 1];
        if (a.kind != TemplateArg::TypeArg || a.type.quals || !a.type.type || a.type.type->kind != TypeKind::Record)
            return false;
        const Record& r = *a.type.type->record;
        if (r.name != rest[i] || !is_std(r.scope) || r.template_args.size() != 1 || !is_char(r.template_args[0]))
            return false;
    }
    return true;
}

const Scope* enclosing_function(const Scope* s) {
    while (s && s->kind != ScopeKind::Function) s = s->parent;
    return s;
}

// A raw encoder writes everything out in full. That text identifies a component, so it is the key of the
// substitutions, and it also shows which ABI tags a name already contains.
class Itanium : public NameWriter {
public:
    explicit Itanium(Records& all, bool raw = false) : all_(all), abi_(all.abi()), raw_(raw), derive_(!raw) {}

    // Writes the name as compilers do that have not seen yet what functions with a deduced result return, other than `known`.
    void before_returns(const Function* known) {
        shared_.before_returns = true;
        shared_.known = known;
    }

    void text(const std::string& s) {
        out_ += s;
        special_ = true;
    }

    void type(QualType t) {
        if (!t.type) return fail(invalid("a type is missing"));
        const Type& base = *t.type;
        if (base.kind == TypeKind::Array && t.quals) { // qualifiers of an array belong to its elements
            const QualType element(base.element.type, base.element.quals | t.quals);
            return component([&](Itanium& e) { e.array(base, element); });
        }
        if (t.quals)
            return component([&](Itanium& e) {
                e.quals(t.quals);
                e.type(QualType(t.type));
            });
        if (const char* code = scalar_code(base.kind)) {
            if (base.kind != TypeKind::LongDouble || !abi_.facts.long_double_is_float128) {
                out_ += code;
                return;
            }
            out_ += "g";
            return mark_key(); // still another type than __float128
        }
        switch (base.kind) {
        case TypeKind::Record: return entity(base.record->scope, [&](Itanium& e) { e.prefix(*base.record); });
        case TypeKind::Enum: return entity(base.enumeration->scope, [&](Itanium& e) { e.prefix(*base.enumeration); });
        case TypeKind::Pointer: return component([&](Itanium& e) { e.wrapped("P", base.element); });
        case TypeKind::LValueRef: return component([&](Itanium& e) { e.wrapped("R", base.element); });
        case TypeKind::RValueRef: return component([&](Itanium& e) { e.wrapped("O", base.element); });
        case TypeKind::Complex: return component([&](Itanium& e) { e.wrapped("C", base.element); });
        case TypeKind::Atomic: // a vendor's qualifier, but one that belongs to the type
            if (!abi_.facts.max_padded_atomic) return fail(unsupported("_Atomic, which this compiler does not have in C++"));
            return component([&](Itanium& e) { e.wrapped("U7_Atomic", base.element); });
        case TypeKind::PackExpansion:
            if (!has_param(0)) return;
            return component([&](Itanium& e) { e.wrapped("Dp", base.element); });
        case TypeKind::Vector:
            return component([&](Itanium& e) { e.wrapped("Dv" + std::to_string(base.count) + "_", base.element); });
        case TypeKind::Array: return component([&](Itanium& e) { e.array(base, base.element); });
        case TypeKind::FunctionProto: return component([&](Itanium& e) { e.function_type(*base.function); });
        case TypeKind::MemberPointer:
            return component([&](Itanium& e) {
                e.out_ += "M";
                e.entity(base.member_of->scope, [&](Itanium& i) { i.prefix(*base.member_of); });
                if (!base.element.type || base.element.type->kind != TypeKind::FunctionProto) return e.type(base.element);
                // 5.1.8: a member function's type is another component than the same type of an ordinary function or
                // of another class's member, so it takes a number that nothing ever refers to.
                e.function_type(*base.element.type->function);
                if (!e.raw_) e.substitutions_.push_back(std::string());
            });
        case TypeKind::Auto:
        case TypeKind::DecltypeAuto: {
            const char* const code = base.kind == TypeKind::Auto ? "Da" : "Dc";
            if (abi_.facts.auto_is_component) return component([&](Itanium& e) { e.out_ += code; });
            out_ += code;
            return;
        }
        case TypeKind::TemplateParam: return component([&](Itanium& e) { e.template_param(base.count); });
        default: return fail(unsupported("Itanium names of this kind of type"));
        }
    }

    // <encoding>, 5.1.2. `derive_tags` adds the ABI tags that the result type implies.
    void encoding(const Function& f, StructorVariant variant, bool in_local_name = false) {
        if (!f.type) return fail(invalid("a function has no type"));
        if (has_plain_name(abi_.facts, f)) return source_name(f.name);
        if (!written(f))
            return fail(unsupported("the signature of this function cannot be expressed as it is written; give its link_name"));
        // Clang adds @@ and the size of the parameters behind such a name, and other suffixes on 32-bit Windows.
        if (f.type->conv == CallConv::Vectorcall || (abi_.facts.pointer_size == 4 && (f.type->conv == CallConv::Stdcall ||
                                                                                      f.type->conv == CallConv::Fastcall)))
            return fail(unsupported("this calling convention in an Itanium name"));
        if (abi_.facts.implied_tags_unclear && f.deduced_result && f.kind == FunctionKind::Conversion)
            return fail(unsupported("a conversion to a deduced type, which GCC before 7 gives the tags of the real one"));
        const FunctionType& signature = *written(f);
        // GCC's abi_tag documentation: a tag in the type of a function or variable that shows up nowhere else in the
        // name is added to it. That is what marks functions returning std::string.
        std::vector<std::string> implied;
        bool plain_signature = false;
        // A name with its result in it shows the tags already, except where Clang looks at the text (see from_type).
        const bool unknown_result = shared_.before_returns && f.deduced_result && (abi_.facts.functions_named_early || (in_local_name && &f != shared_.known));
        if (derive_ && !unknown_result && (!writes_result(f) || !abi_.facts.tags_by_declaration)) {
            const FromType from = from_type(f, signature);
            check_implied(from, special_ || in_local_name || f.kind == FunctionKind::Conversion || enclosing_function(f.scope));
            // Clang looks for them in every function but has no place for them in a template inside a scope.
            if (abi_.facts.tags_by_declaration || !f.is_template || !is_nested(f.scope)) implied = from.tags;
            // Observed: when the result has tags at all, Clang leaves implied ones out of names in the parameters.
            plain_signature = from.tagged != 0 && !abi_.facts.tags_by_declaration;
        }
        encoding_with(f, signature, variant, in_local_name, implied, plain_signature);
    }

    void encoding(const Variable& v) {
        if (v.extern_c) return source_name(v.name);
        variable_name(v);
    }
    // For the names of what belongs to a variable.
    void name(const Variable& v) {
        if (abi_.facts.c_variables_keep_scope) return variable_name(v);
        encoding(v);
    }
    void name(const Record& r) {
        entity(r.scope, [&](Itanium& e) { e.prefix(r); });
    }
    void construction_base(const Record& r) {
        const auto write = [&](Itanium& e) { e.prefix(r); };
        const std::string key = raw(write);
        if (abi_.facts.construction_base == ConstructionBase::Unknown &&
            std::find(substitutions_.begin(), substitutions_.end(), key) != substitutions_.end())
            fail(unsupported("a base that is also in the name of the class, with a version of this compiler that was not seen"));
        entity(r.scope, write, abi_.facts.construction_base == ConstructionBase::InFull);
    }

private:
    void variable_name(const Variable& v) {
        const Inside outside(*this, nullptr);
        FromType from;
        if (derive_) from = from_type(v.type, has_linkage(v.scope), [&](Itanium& e) { e.encoding(v); });
        check_implied(from, enclosing_function(v.scope) != nullptr);
        local_part(v.scope);
        const bool nested = is_nested(v.scope);
        if (nested) out_ += "N";
        prefix(v.scope);
        if ((from.internal && abi_.facts.linkage_in_names && is_constant(v.type)) || marked_internal(v.scope)) out_ += "L";
        source_name(v.name);
        tags(v.abi_tags, from.tags);
        if (nested) out_ += "E";
    }

    Records& all_;
    const Abi& abi_;
    const bool raw_;
    // What holds for the whole name, so also in the encoders for its parts.
    struct Shared {
        bool before_returns = false;
        const Function* known = nullptr;
        std::set<const Function*> results; // that are being looked at: a deduced one can be a class in the function
    };
    Shared shared_;
    bool derive_; // whether to add the ABI tags that types imply
    std::vector<std::string> substitutions_;
    std::set<std::string> used_tags_;    // the ABI tags of everything in the name
    std::set<std::string> written_tags_; // without those of namespaces
    bool tagged_template_ = false; // a class template with ABI tags is
    bool special_ = false; // the name of something that the compiler makes by itself
    bool in_full_ = false; // the next component is written out even if it was seen before
    bool internal_ = false; // something in an anonymous namespace is part of it

    // An encoder for a part of this name.
    Itanium inner(bool raw) const {
        Itanium e(all_, raw);
        e.shared_ = shared_;
        e.template_ = template_;
        return e;
    }
    // Makes a component different from one that is written the same.
    void mark_key() {
        if (raw_) out_ += "#"; // which is in no name
    }
    template <class Write> std::string raw(Write write) {
        Itanium e = inner(true);
        write(e);
        absorb(e);
        return e.out_;
    }

    // 5.1.10: a component seen before is replaced by S_, S0_, S1_ ... in base 36. This is the only place that knows.
    bool substituted(const std::string& key) {
        const auto found = std::find(substitutions_.begin(), substitutions_.end(), key);
        if (found == substitutions_.end()) return false;
        out_ += "S" + itanium_sequence(static_cast<size_t>(found - substitutions_.begin())) + "_";
        return true;
    }
    template <class Write> void component(Write write) {
        if (raw_) return write(*this);
        const std::string key = raw(write);
        const bool in_full = in_full_;
        in_full_ = false;
        if (!in_full && substituted(key)) return;
        write(*this);
        substitutions_.push_back(key);
    }

    // What the type of a declaration adds to its name.
    struct FromType {
        std::vector<std::string> tags;
        bool tagged_template = false; // in the type, or in a name that the type's tags could be added to
        size_t tagged = 0;     // how many the type has, also those that the name already has
        bool internal = false; // it can only be used in the same source file
    };
    template <class Write> FromType from_type(QualType type, bool linkage, Write write) {
        const bool raw = abi_.facts.tags_by_declaration;
        Itanium of_type = inner(raw), of_name = inner(raw);
        if (!raw) of_type.substitutions_ = of_name.substitutions_ = substitutions_;
        of_type.derive_ = of_name.derive_ = false;
        of_type.type(type);
        write(of_name);
        absorb(of_type);
        absorb(of_name);
        FromType from;
        from.tagged = of_type.used_tags_.size();
        from.tagged_template = of_type.tagged_template_ || (from.tagged && of_name.tagged_template_);
        from.internal = of_type.internal_ || of_name.internal_;
        if ((linkage && !from.internal) || !abi_.facts.linkage_in_names)
            std::set_difference(of_type.used_tags_.begin(), of_type.used_tags_.end(), of_name.used_tags_.begin(),
                                of_name.used_tags_.end(), std::back_inserter(from.tags));
        return from;
    }
    void check_implied(const FromType& from, bool special) {
        if (abi_.facts.implied_tags_unclear && (from.tagged > 1 || from.tagged_template || (from.tagged && special)))
            fail(unsupported("the ABI tags that this type implies, which GCC before 7 writes in some places and not in others"));
    }
    FromType from_type(const Function& f, const FunctionType& signature) {
        // Clang takes the result with the template arguments filled in, which can have tags that the pattern has not.
        const QualType result = abi_.facts.tags_by_declaration ? signature.result : f.type->result;
        const Inside inside(*this, abi_.facts.tags_by_declaration && f.is_template ? &f : nullptr);
        return from_type(result, has_linkage(f.scope), [&](Itanium& e) {
            e.encoding_with(f, signature, StructorVariant::Complete, false, {});
        });
    }
    // What is inside a function can only be the same in two files if the function is inline.
    static bool has_linkage(const Scope* scope) {
        const Scope* s = enclosing_function(scope);
        return !s || (s->function && (s->function->is_inline || s->function->is_template));
    }
    // Whether a name in this scope says that it is internal: in an anonymous namespace, but not in a class there.
    bool marked_internal(const Scope* s) const {
        if (!abi_.facts.anonymous_names_marked) return false;
        for (; s && (s->kind == ScopeKind::Namespace || s->kind == ScopeKind::InlineNamespace); s = s->parent)
            if (s->name.empty()) return true;
        return false;
    }
    bool is_constant(QualType t) const {
        unsigned quals = t.quals;
        for (; t.type && t.type->kind == TypeKind::Array; quals |= t.quals) t = t.type->element;
        return (quals & QualConst) && (!(quals & QualVolatile) || abi_.facts.volatile_constants_marked);
    }

    void source_name(const std::string& name) {
        if (name.empty()) return fail(unsupported("the name of something that has none"));
        out_ += std::to_string(name.size()) + name;
    }
    void tags(const std::vector<std::string>& own, const std::vector<std::string>& implied) {
        std::set<std::string> all(own.begin(), own.end());
        all.insert(implied.begin(), implied.end());
        for (const std::string& tag : all) {
            out_ += "B";
            source_name(tag);
            used_tags_.insert(tag);
            written_tags_.insert(tag);
        }
    }
    void quals(unsigned q) {
        if (q & QualUnaligned) fail(unsupported("__unaligned outside Microsoft's ABI"));
        if (q & QualRestrict) out_ += "r";
        if (q & QualVolatile) out_ += "V";
        if (q & QualConst) out_ += "K";
    }
    void ref_qual(RefQual q) {
        if (q == RefQual::LValue) out_ += "R";
        if (q == RefQual::RValue) out_ += "O";
    }
    void wrapped(const std::string& code, QualType element) {
        out_ += code;
        type(element);
    }
    void array(const Type& t, QualType element) {
        out_ += "A" + (t.unsized ? std::string() : std::to_string(t.count)) + "_";
        type(element);
    }
    void template_param(uint64_t index) {
        if (!has_param(index)) return;
        out_ += "T" + (index ? std::to_string(index - 1) : std::string()) + "_";
    }

    void function_type(const FunctionType& f) {
        if (f.this_quals & QualRestrict && !abi_.facts.restrict_in_function_types)
            fail(unsupported("a type of a member function with __restrict: GCC writes the word in some names and not in others"));
        quals(f.this_quals);
        // A vendor qualifier (5.1.5.1), which GCC and Clang write for the conventions of the other system.
        const bool ms = f.conv == CallConv::Win64;
        if (ms || f.conv == CallConv::SysV64) {
            if (ms != abi_.facts.win64_is_default_conv) {
                if (abi_.facts.convs_in_names) out_ += ms ? "U6ms_abi" : "U8sysv_abi";
            } else if (abi_.facts.default_conv_unclear)
                fail(unsupported("the default convention written out: GCC names it or not depending on the rest of the file"));
        } else if (f.conv != CallConv::Default && f.conv != CallConv::Cdecl) {
            fail(unsupported("this calling convention in an Itanium name"));
        }
        if (f.is_noexcept && abi_.facts.noexcept_in_names) out_ += "Do";
        out_ += "F";
        type(f.result);
        parameters(f);
        ref_qual(f.ref_qual);
        out_ += "E";
    }
    void parameters(const FunctionType& f) {
        for (QualType p : f.params) type(QualType(p.type)); // const on a parameter itself is not part of the type
        if (f.variadic) out_ += "z";
        else if (f.params.empty()) out_ += "v";
    }

    // ---- Names, 5.1.3 ----

    // The signature that the name is made from; null when it cannot be expressed.
    static const FunctionType* written(const Function& f) {
        return f.is_template || (f.deduced_result && f.kind == FunctionKind::Conversion) ? f.pattern : f.type;
    }
    static bool writes_result(const Function& f) {
        return f.is_template && f.kind != FunctionKind::Constructor && f.kind != FunctionKind::Destructor &&
               f.kind != FunctionKind::Conversion;
    }
    void encoding_with(const Function& f, const FunctionType& signature, StructorVariant variant, bool in_local_name,
                       const std::vector<std::string>& implied, bool plain_signature = false) {
        const bool member = f.scope && f.scope->kind == ScopeKind::Record;
        const Function* const pattern = f.is_template ? &f : nullptr;
        const auto own_name = [&](Itanium& e) {
            const Inside inside(e, pattern);
            e.function_name(f, signature, variant, in_local_name, implied);
        };
        const Inside outside(*this, nullptr); // its scope and its arguments
        local_part(f.scope);
        const bool nested = is_nested(f.scope);
        if (nested) out_ += "N";
        if (member) {
            quals(f.type->this_quals & ~unsigned(QualRestrict)); // which nobody writes for the function itself
            ref_qual(f.type->ref_qual);
        }
        if (f.is_template) {
            component([&](Itanium& e) { // <template-prefix> or <unscoped-template-name>
                e.prefix(f.scope);
                own_name(e);
                if (!e.raw_) return;
                Itanium overload = inner(true); // another template of the same name is another component
                const Inside inside(overload, pattern);
                overload.function_type(signature);
                e.absorb(overload);
                e.out_ += "#" + overload.out_ + "#";
            });
            template_args(f.template_args, true, abi_.facts.declares_params_of_members || !f.scope || f.scope->kind != ScopeKind::Record);
        } else {
            prefix(f.scope);
            own_name(*this);
        }
        if (nested) out_ += "E";

        const Inside inside(*this, pattern);
        const bool before = derive_;
        derive_ = derive_ && !plain_signature;
        // 5.1.5.3: only templates have their result in the name, and only when it was written.
        if (writes_result(f)) type(signature.result);
        parameters(signature);
        derive_ = before;
    }

    // Whether a name in this scope is written N...E.
    static bool is_nested(const Scope* s) { return s && s->kind != ScopeKind::Function && !is_std(s); }

    // <local-name>, 5.1.7: Z <encoding of the function> E, then the name as it is seen from inside.
    void local_part(const Scope* scope) {
        const Scope* s = enclosing_function(scope);
        if (!s) return;
        if (!s->function) return fail(invalid("a function scope has no function"));
        const std::set<std::string> before = used_tags_;
        out_ += "Z";
        encoding(*s->function, StructorVariant::Complete, true);
        out_ += "E";
        // Which of the function's tags are present for what is inside it.
        used_tags_ = before;
        if (!abi_.facts.tags_by_declaration) {
            used_tags_.insert(written_tags_.begin(), written_tags_.end());
        } else if (!has_plain_name(abi_.facts, *s->function)) {
            const Function& f = *s->function;
            Itanium around = inner(true);
            around.prefix(f.scope);
            used_tags_.insert(around.used_tags_.begin(), around.used_tags_.end());
            used_tags_.insert(f.abi_tags.begin(), f.abi_tags.end());
            if (scope->kind != ScopeKind::Function && f.is_template) { // a class in a template has its arguments too
                Itanium args = inner(true);
                args.template_args(f.template_args);
                used_tags_.insert(args.used_tags_.begin(), args.used_tags_.end());
            }
            if (!f.type || !written(f) || shared_.results.count(&f)) return; // encoding() has reported what is missing
            shared_.results.insert(&f);
            const FromType from = from_type(f, *written(f));
            shared_.results.erase(&f);
            // Without them a class in `f` has none for what is declared with it outside, either.
            if (!(shared_.before_returns && f.deduced_result)) used_tags_.insert(from.tags.begin(), from.tags.end());
            internal_ = internal_ || from.internal;
        }
    }

    // The name of a type or template, which may have been seen before as a prefix. In full: only what it is made of is
    // replaced then, not the whole.
    template <class Write> void entity(const Scope* scope, Write write_prefix, bool in_full = false) {
        if (!raw_ && !in_full && substituted(raw(write_prefix))) return;
        local_part(scope);
        in_full_ = in_full;
        const bool nested = is_nested(scope);
        if (nested) out_ += "N";
        write_prefix(*this);
        in_full_ = false;
        if (nested) out_ += "E";
    }

    void prefix(const Scope* s) {
        if (!s) return;
        switch (s->kind) {
        case ScopeKind::Namespace:
        case ScopeKind::InlineNamespace:
            if (is_std(s)) {
                out_ += "St";
                return;
            }
            return component([&](Itanium& e) {
                e.prefix(s->parent);
                e.source_name(s->name.empty() ? "_GLOBAL__N_1" : s->name);
                // Its tags count as present but are never written.
                e.used_tags_.insert(s->abi_tags.begin(), s->abi_tags.end());
                e.internal_ = e.internal_ || s->name.empty();
            });
        case ScopeKind::Record: return prefix(*s->record);
        case ScopeKind::Enum: return prefix(*s->enumeration);
        case ScopeKind::Function:
            if (raw_) local_part(s); // in front of the whole name already, but part of what identifies it
            return;
        }
    }
    void prefix(const Enum& e) {
        component([&](Itanium& i) {
            i.prefix(e.scope);
            i.source_name(e.name);
            i.tags(e.abi_tags, {});
        });
    }
    void prefix(const Record& r) {
        if (!r.is_template) return template_name(r.scope, r.name, r.abi_tags);
        if (is_std(r.scope)) {
            const char* whole = nullptr;
            if (r.name == "basic_string" && is_char_and(r.template_args, {"char_traits", "allocator"})) whole = "Ss";
            if (is_char_and(r.template_args, {"char_traits"})) {
                if (r.name == "basic_istream") whole = "Si";
                if (r.name == "basic_ostream") whole = "So";
                if (r.name == "basic_iostream") whole = "Sd";
            }
            if (whole) {
                out_ += whole;
                return;
            }
        }
        tagged_template_ = tagged_template_ || !r.abi_tags.empty();
        component([&](Itanium& e) {
            e.template_name(r.scope, r.name, r.abi_tags);
            e.template_args(r.template_args);
        });
    }
    // A class, or a template without its arguments.
    void template_name(const Scope* scope, const std::string& name, const std::vector<std::string>& own_tags,
                       bool as_argument = false) {
        if (is_std(scope) && (name == "allocator" || name == "basic_string")) {
            out_ += name == "allocator" ? "Sa" : "Sb";
            return;
        }
        component([&](Itanium& e) {
            e.prefix(scope);
            e.source_name(name);
            if (as_argument && scope && scope->kind == ScopeKind::Record && abi_.facts.member_template_args_new)
                e.mark_key();
            if (!as_argument) return e.tags(own_tags, {});
            // Its tags do not count as present. The key keeps them: with and without, it is the same template.
            const std::set<std::string> used = e.used_tags_, written = e.written_tags_;
            if (e.raw_ || abi_.facts.tags_on_template_args) e.tags(own_tags, {});
            e.used_tags_ = used;
            e.written_tags_ = written;
        });
    }

    void function_name(const Function& f, const FunctionType& signature, StructorVariant variant, bool in_local_name,
                       const std::vector<std::string>& implied) {
        const bool unified = in_local_name && abi_.facts.unified_structor_locals;
        switch (f.kind) {
        case FunctionKind::Constructor: // 5.1.4.3
            out_ += unified ? "C4" : variant == StructorVariant::Complete ? "C1" : "C2";
            break;
        case FunctionKind::Destructor:
            if (variant == StructorVariant::VectorDeleting)
                return fail(invalid("only the Microsoft ABI has a destructor that deletes arrays"));
            out_ += unified                                    ? "D4"
                    : variant == StructorVariant::Deleting ? "D0"
                    : variant == StructorVariant::Complete ? "D1"
                                                           : "D2";
            break;
        case FunctionKind::Conversion: wrapped("cv", signature.result); break;
        case FunctionKind::Literal:
            out_ += "li";
            source_name(f.name);
            break;
        case FunctionKind::Free:
        case FunctionKind::Method:
        case FunctionKind::StaticMethod:
            if (f.op == Operator::None) {
                if (marked_internal(f.scope)) out_ += "L";
                source_name(f.name);
            } else out_ += operator_code(f.op, signature.params.size() + (f.kind == FunctionKind::Method) == 1);
            break;
        }
        if (f.is_template && !abi_.facts.tags_on_unscoped_templates && !is_nested(f.scope)) return;
        // Implied tags are not part of what identifies it: further on in the same name they can be left out.
        tags(f.abi_tags, raw_ ? std::vector<std::string>() : implied);
    }

    // ---- Template arguments, 5.1.5.9 ----

    void template_args(const std::vector<TemplateArg>& args, bool of_function = false, bool declares = false) {
        out_ += "I";
        for (const TemplateArg& a : args) {
            if (declares) param_declaration(a);
            template_arg(a, of_function);
        }
        out_ += "E";
    }
    // <template-param-decl>, in front of an argument that does not show its parameter: functions can differ in that alone. A pack
    // is judged by its first element.
    void param_declaration(const TemplateArg& a) {
        const bool pack = a.kind == TemplateArg::Pack, empty = pack && a.pack.empty();
        if (empty ? !abi_.facts.declares_empty_packs : !abi_.facts.declares_unlike_params) return;
        const TemplateArg& one = pack && !empty ? a.pack[0] : a;
        const bool value = one.kind != TemplateArg::TypeArg && one.kind != TemplateArg::Template && one.kind != TemplateArg::Pack;
        if (value && one.unlike_param && !one.deduced_type && !abi_.facts.declares_dependent_types) return;
        if (one.unlike_param)
            return fail(unsupported("a function template with an argument that does not show its parameter, which this compiler writes into the name"));
        if (one.deduced_type) {
            out_ += pack ? "TpTnDa" : "TnDa";
            return;
        }
        if (!empty || !a.type.type) return;
        out_ += "TpTn";
        type(QualType(a.type.type));
    }
    static unsigned dimensions(QualType t) {
        unsigned n = 0;
        for (; t.type && t.type->kind == TypeKind::Array; t = t.type->element) ++n;
        return n;
    }
    void address(const TemplateArg& a, bool of_function) {
        if (!a.type.type || !a.type.type->element.type) return fail(invalid("a template argument has no type"));
        if (!a.function && !a.variable) return fail(invalid("a template argument points to nothing"));
        const bool reference = a.type.type->kind == TypeKind::LValueRef;
        const QualType to = a.type.type->element;
        bool decays = false, converted = false;
        if (abi_.facts.converted_args_written) {
            decays = a.variable && dimensions(to) < dimensions(a.variable->type);
            converted = of_function && !decays &&
                        (a.variable ? !same_type(to, a.variable->type)
                                    : abi_.facts.noexcept_in_names && to.type->function && a.function->type &&
                                          to.type->function->is_noexcept != a.function->type->is_noexcept);
        }
        if (!reference || converted) out_ += "X";
        if (converted) {
            out_ += "cv";
            type(QualType(a.type.type));
        }
        if (!reference) out_ += "ad";
        if (decays) { // the first element of the array, as a subobject
            out_ += "so";
            type(to);
        }
        out_ += "L_Z";
        if (a.function) encoding(*a.function, StructorVariant::Complete);
        else encoding(*a.variable);
        out_ += decays ? "EE" : "E";
        if (!reference || converted) out_ += "E";
    }
    void template_arg(const TemplateArg& a, bool of_function = false) {
        switch (a.kind) {
        case TemplateArg::TypeArg: return type(a.type);
        case TemplateArg::Integral: {
            if (!a.type.type) return fail(invalid("a template argument has no type"));
            const Type* t = a.type.type->kind == TypeKind::Enum ? a.type.type->enumeration->underlying.type : a.type.type;
            const Result<bool> fits = check_integral(all_, a);
            if (!fits) return fail(fits.error());
            out_ += "L";
            type(QualType(a.type.type));
            const bool negative = a.value < 0 && t->kind != TypeKind::ULongLong && t->kind != TypeKind::ULong;
            const uint64_t bits = static_cast<uint64_t>(a.value);
            out_ += (negative ? "n" : "") + std::to_string(negative ? 0 - bits : bits) + "E";
            return;
        }
        case TemplateArg::NullPointer:
            out_ += "L";
            if (!a.type.type || a.type.type->kind == TypeKind::NullPtr) {
                out_ += abi_.facts.nullptr_arg_has_zero ? "Dn0" : "Dn";
            } else {
                type(QualType(a.type.type));
                out_ += "0";
            }
            out_ += "E";
            return;
        case TemplateArg::FunctionAddress:
        case TemplateArg::VariableAddress: return address(a, of_function);
        case TemplateArg::Template:
            tagged_template_ = tagged_template_ || !a.abi_tags.empty();
            return entity(a.scope, [&](Itanium& e) { e.template_name(a.scope, a.name, a.abi_tags, true); });
        case TemplateArg::Pack:
            out_ += "J";
            for (const TemplateArg& p : a.pack) template_arg(p, of_function);
            out_ += "E";
            return;
        case TemplateArg::ParamValue:
            out_ += "X";
            template_param(static_cast<uint64_t>(a.value)); // an expression, so not a component
            out_ += "E";
            return;
        }
    }
};
} // namespace

std::string itanium_sequence(size_t index) {
    std::string digits;
    if (!index) return digits;
    --index;
    do {
        digits.insert(digits.begin(), "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[index % 36]);
        index /= 36;
    } while (index);
    return digits;
}

namespace {
Result<std::string> write(Records& all, const std::vector<NamePiece>& pieces, bool before_returns) {
    Itanium e(all);
    for (const NamePiece& p : pieces) {
        // Clang makes the variables of a function only after all of its body.
        const Scope* around = p.variable ? p.variable->scope : nullptr;
        if (before_returns) e.before_returns(around && around->kind == ScopeKind::Function ? around->function : nullptr);
        switch (p.kind) {
        case NamePiece::Text: e.text(p.text); break;
        case NamePiece::Type: e.type(p.type); break;
        case NamePiece::Function: e.encoding(*p.function, p.variant); break;
        case NamePiece::Variable: e.encoding(*p.variable); break;
        case NamePiece::VariableName: e.name(*p.variable); break;
        case NamePiece::RecordName: e.name(*p.record); break;
        case NamePiece::ConstructionBase: e.construction_base(*p.record); break;
        default: return invalid("this piece of a name only exists in the Microsoft ABI");
        }
    }
    return e.result();
}
} // namespace

Result<std::string> itanium_name(Records& all, const std::vector<NamePiece>& pieces) {
    const Result<std::string> name = write(all, pieces, false);
    if (!name) return name;
    const Result<std::string> early = write(all, pieces, true);
    if (early && *early == *name) return name;
    return unsupported("a deduced result with ABI tags: whether they are in this name depends on what the body does before its return; "
                       "write the result type; for a function or variable a link_name helps, too");
}

} // namespace linkrule
