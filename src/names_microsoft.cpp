// The names of the Microsoft C++ ABI. There is no official document: every rule here is what cl.exe was seen to do, and
// clang's MicrosoftMangle.cpp describes the same grammar.
#include <algorithm>
#include <set>

#include "member_pointers.hpp"
#include "names.hpp"

namespace linkrule {

namespace {
const char* scalar_code(TypeKind kind) {
    switch (kind) {
    case TypeKind::Void: return "X";
    case TypeKind::Bool: return "_N";
    case TypeKind::Char: return "D";
    case TypeKind::SChar: return "C";
    case TypeKind::UChar: return "E";
    case TypeKind::WChar: return "_W";
    case TypeKind::Char8: return "_Q";
    case TypeKind::Char16: return "_S";
    case TypeKind::Char32: return "_U";
    case TypeKind::Short: return "F";
    case TypeKind::UShort: return "G";
    case TypeKind::Int: return "H";
    case TypeKind::UInt: return "I";
    case TypeKind::Long: return "J";
    case TypeKind::ULong: return "K";
    case TypeKind::LongLong: return "_J";
    case TypeKind::ULongLong: return "_K";
    case TypeKind::Int128: return "_L";
    case TypeKind::UInt128: return "_M";
    case TypeKind::Float: return "M";
    case TypeKind::Double: return "N";
    case TypeKind::LongDouble: return "O";
    case TypeKind::NullPtr: return "$$T";
    default: return nullptr;
    }
}

const char* operator_code(Operator op) {
    switch (op) {
    case Operator::None: break;
    case Operator::New: return "?2";
    case Operator::Delete: return "?3";
    case Operator::Equal: return "?4";
    case Operator::GreaterGreater: return "?5";
    case Operator::LessLess: return "?6";
    case Operator::Exclaim: return "?7";
    case Operator::EqualEqual: return "?8";
    case Operator::ExclaimEqual: return "?9";
    case Operator::Subscript: return "?A";
    case Operator::Arrow: return "?C";
    case Operator::Star: return "?D";
    case Operator::PlusPlus: return "?E";
    case Operator::MinusMinus: return "?F";
    case Operator::Minus: return "?G";
    case Operator::Plus: return "?H";
    case Operator::Amp: return "?I";
    case Operator::ArrowStar: return "?J";
    case Operator::Slash: return "?K";
    case Operator::Percent: return "?L";
    case Operator::Less: return "?M";
    case Operator::LessEqual: return "?N";
    case Operator::Greater: return "?O";
    case Operator::GreaterEqual: return "?P";
    case Operator::Comma: return "?Q";
    case Operator::Call: return "?R";
    case Operator::Tilde: return "?S";
    case Operator::Caret: return "?T";
    case Operator::Pipe: return "?U";
    case Operator::AmpAmp: return "?V";
    case Operator::PipePipe: return "?W";
    case Operator::StarEqual: return "?X";
    case Operator::PlusEqual: return "?Y";
    case Operator::MinusEqual: return "?Z";
    case Operator::SlashEqual: return "?_0";
    case Operator::PercentEqual: return "?_1";
    case Operator::GreaterGreaterEqual: return "?_2";
    case Operator::LessLessEqual: return "?_3";
    case Operator::AmpEqual: return "?_4";
    case Operator::PipeEqual: return "?_5";
    case Operator::CaretEqual: return "?_6";
    case Operator::NewArray: return "?_U";
    case Operator::DeleteArray: return "?_V";
    case Operator::Coawait: return "?__L";
    case Operator::Spaceship: return "?__M";
    }
    return "";
}

char tag_code(Tag tag) { return tag == Tag::Union ? 'T' : tag == Tag::Struct ? 'U' : 'V'; }
unsigned cv(unsigned quals) { return quals & (QualConst | QualVolatile); } // 0 none, 1 const, 2 volatile, 3 both

// Names and parameters seen before are replaced by one digit: the first ten of each. Every template instance starts
// over. A raw encoder writes everything out in full; that text is what identifies a parameter.
class Microsoft : public NameWriter {
public:
    explicit Microsoft(Records& all, bool raw = false, bool in_template_args = false)
        : all_(all), abi_(all.abi()), raw_(raw), as_written_(!raw && !in_template_args) {}

    void piece(const NamePiece& p) {
        switch (p.kind) {
        case NamePiece::Text: out_ += p.text; break;
        case NamePiece::Type: type(p.type, Drop); break;
        case NamePiece::TypeResult: type(p.type, Result); break;
        case NamePiece::RecordName: name(*p.record); break;
        case NamePiece::Function: encoding(*p.function, p.variant); break;
        case NamePiece::FunctionName: name(*p.function, p.variant); break;
        case NamePiece::Convention: convention(p.function->type->conv); break;
        case NamePiece::FunctionType: type_of(*p.function, p.variant); break;
        case NamePiece::Variable: encoding(*p.variable); break;
        case NamePiece::VariableScope: scope(*p.variable); break;
        case NamePiece::SourceName: compiler_name(p.text); break;
        case NamePiece::ConstructionBase:
        case NamePiece::VariableName: fail(invalid("this piece of a name only exists in the Itanium ABI"));
        }
    }

    enum Where {
        Drop,   // parameters and variables: qualifiers of the type itself are not written, except of pointers
        Mangle, // behind a pointer or reference: always written
        Escape, // template arguments and array elements: written after $$C when there are any
        Result, // written after ? when there are any, and always for classes and enumerations
    };

    void type(QualType t, Where where) {
        if (!t.type) return fail(invalid("a type is missing"));
        const Type& base = *t.type;
        if (base.kind == TypeKind::Array) {
            out_ += where == Mangle ? "A" : where == Drop ? "" : "$$B";
            return array(t);
        }
        if (base.kind == TypeKind::FunctionProto) {
            const bool member = base.function->this_quals || base.function->ref_qual != RefQual::None;
            if (where == Mangle) out_ += "6";
            else out_ += member ? "$$A8@@" : "$$A6";
            restricted(*base.function, false);
            return signature(*base.function, member);
        }
        const bool pointer = base.kind == TypeKind::Pointer || base.kind == TypeKind::MemberPointer;
        const bool reference = is_reference(t);
        const bool tagged = base.kind == TypeKind::Record || base.kind == TypeKind::Enum ||
                            base.kind == TypeKind::Vector || base.kind == TypeKind::Auto ||
                            base.kind == TypeKind::DecltypeAuto;
        const bool unaligned = (t.quals & QualUnaligned) != 0;
        if (unaligned && (base.kind == TypeKind::Auto || base.kind == TypeKind::DecltypeAuto)) return fail(unsupported("a deduced result with __unaligned"));
        if (unaligned && (pointer || reference || where == Drop || where == Result))
            return fail(unsupported("__unaligned on a pointer itself, a parameter or a result: cl and Clang write it at different places or not at all"));
        if (where == Mangle) out_ += pointee_quals(t.quals);
        if (where == Escape && !pointer && (cv(t.quals) || unaligned)) out_ += "$$C" + last_quals(t.quals);
        if (where == Result && ((!pointer && cv(t.quals) && base.kind != TypeKind::Void) || tagged))
            out_ += std::string("?") + "ABCD"[cv(t.quals)];

        if (const char* code = scalar_code(base.kind)) {
            out_ += code;
            return;
        }
        if (pointer || reference) {
            if (base.kind == TypeKind::RValueRef) out_ += "$$Q";
            else out_ += reference ? 'A' : "PQRS"[cv(t.quals)];
            return pointee(base, t.quals);
        }
        switch (base.kind) {
        case TypeKind::Record:
            out_ += tag_code(base.record->tag);
            return name(*base.record);
        case TypeKind::Enum:
            out_ += "W4";
            source_name(base.enumeration->name);
            return scopes(base.enumeration->scope);
        case TypeKind::Vector: return vector(base);
        case TypeKind::Complex: return clang_template("_Complex", base.element, 0);
        case TypeKind::Atomic:
            if (!abi_.facts.max_padded_atomic) return fail(unsupported("_Atomic, which this compiler does not have in C++"));
            return clang_template("_Atomic", base.element, 0);
        case TypeKind::Auto: out_ += "_P"; return;
        case TypeKind::DecltypeAuto: out_ += "_T"; return;
        case TypeKind::TemplateParam:
        case TypeKind::PackExpansion: has_param(base.count); return; // never: names have the real types, not the pattern's
        default: return fail(unsupported("Microsoft names of this kind of type"));
        }
    }

    void name(const Record& r) {
        record_name(r);
        scopes(r.scope);
    }

    void name(const Function& f, StructorVariant variant) {
        if (f.is_template) {
            Microsoft inner(all_, raw_, true);
            inner.out_ = "?$";
            inner.unqualified(f, variant);
            inner.template_args(f.template_args, true);
            absorb(inner);
            out_ += inner.out_ + "@";
        } else {
            unqualified(f, variant);
        }
        scopes(f.scope);
    }

    // What follows the name: a letter for access and virtual, then the type.
    void encoding(const Function& f, StructorVariant variant) {
        name(f, variant);
        const bool in_class = f.scope && f.scope->kind == ScopeKind::Record;
        const bool called_virtually = f.is_virtual && !destroys_virtual_bases(f, variant); // that one never is
        const char* const letters = f.kind == FunctionKind::StaticMethod ? "SKC" : called_virtually ? "UME" : "QIA";
        out_ += in_class ? letters[access(f.access)] : 'Y';
        type_of(f, variant);
    }

    void type_of(const Function& f, StructorVariant variant) {
        if (!f.type) return fail(invalid("a function has no type"));
        const bool has_this = f.scope && f.scope->kind == ScopeKind::Record && f.kind != FunctionKind::StaticMethod;
        restricted(*f.type, !f.is_template);
        if (f.kind == FunctionKind::Constructor || f.kind == FunctionKind::Destructor) {
            this_quals(*f.type);
            convention(f.type->conv);
            // Destructors that the compiler writes itself: (void*, flags) for ??_G and ??_E, () for ??_D.
            if (f.kind == FunctionKind::Destructor && deletes(variant)) out_ += "PEAXI@Z";
            else if (destroys_virtual_bases(f, variant)) out_ += "XXZ";
            else {
                out_ += "@";
                parameters(*f.type);
                out_ += "Z";
            }
            return;
        }
        // noexcept on the function itself is never written, only in the types of pointers to functions.
        if (!f.deduced_result) return signature(*f.type, has_this, false);
        if (has_this) this_quals(*f.type);
        convention(f.type->conv);
        if (!f.pattern || abi_.facts.deduced_results == DeducedResults::Unknown)
            fail(unsupported("this deduced result; give the function's link_name"));
        else if (abi_.facts.deduced_results == DeducedResults::Word) deduced_word(f.pattern->result);
        else if (f.is_template) type(f.pattern->result, Result);
        else out_ += "@";
        parameters(*f.type);
        out_ += "Z";
    }

    void compiler_name(const std::string& name) {
        if (abi_.facts.compiler_names_counted) source_name(name);
        else out_ += name + "@";
    }
    void scope(const Variable& v) { scopes(v.scope, true); }
    void encoding(const Variable& v) {
        source_name(v.name);
        scope(v);
        const bool in_class = v.scope && v.scope->kind == ScopeKind::Record;
        const bool local = v.scope && v.scope->kind == ScopeKind::Function;
        out_ += in_class ? "210"[access(v.access)] : local ? '4' : '3';
        if (!v.type.type) return fail(invalid("a variable has no type"));
        const Type& t = *v.type.type;
        if (t.kind == TypeKind::Array) {
            const unsigned lost = abi_.facts.unaligned_follows_spelling ? QualUnaligned : QualNone; // before it is a pointer
            const QualType element(t.element.type, (t.element.quals | v.type.quals) & ~lost);
            if (!element.type) return fail(invalid("an array has no element type"));
            out_ += "PQRS"[cv(all_quals(element))]; // as a pointer to the first element, but without the E of a pointer
            type(element, Mangle);
            out_ += element.type->kind == TypeKind::Array ? "A" : last_quals(element.quals);
            return;
        }
        type(aligned(v.type), Drop);
        // A pointer ends with the qualifiers of what it points to, anything else with its own.
        const bool member = t.kind == TypeKind::MemberPointer;
        if (member || t.kind == TypeKind::Pointer || is_reference(v.type)) {
            out_ += v.type.quals & QualRestrict ? "EI" : "E";
            const char* const letters = member ? "QRST" : "ABCD";
            out_ += last_quals(abi_.facts.array_quals_in_variables ? all_quals(t.element) : t.element.quals, letters);
            if (member) name(*t.member_of);
        } else {
            out_ += last_quals(v.type.quals);
        }
    }

private:
    Records& all_;
    const Abi& abi_;
    const bool raw_;
    bool as_written_; // whether const on the parameters of a function type is seen: not in a template argument
    std::vector<std::string> names_;  // back-references 0 to 9 of names
    std::vector<std::string> params_; // and of parameters

    // The qualifiers of an array are those of its elements.
    static unsigned all_quals(QualType t) {
        unsigned quals = t.quals;
        for (; t.type && t.type->kind == TypeKind::Array; quals |= t.quals) t = t.type->element;
        return quals;
    }
    // F for __unaligned, then the letter for const and volatile.
    static std::string pointed_quals(unsigned quals, const char* letters = "ABCD") {
        return (quals & QualUnaligned ? "F" : "") + std::string(1, letters[cv(quals)]);
    }
    // The same for what a pointer or reference points to. Clang loses the F when a typedef brings the __unaligned, and from 21 on in more places.
    std::string pointee_quals(unsigned quals, const char* letters = "ABCD") {
        if (quals & QualUnaligned && abi_.facts.unaligned_follows_spelling)
            fail(unsupported("a pointer or reference to __unaligned, which Clang names by how the type is written; give the link_name"));
        return pointed_quals(quals, letters);
    }
    // The same where nothing points to it: at the end of a variable, of array elements and of template arguments. There Clang never writes the F.
    std::string last_quals(unsigned quals, const char* letters = "ABCD") const {
        return pointed_quals(abi_.facts.unaligned_follows_spelling ? quals & ~unsigned(QualUnaligned) : quals, letters);
    }
    // Without the __unaligned that stands elsewhere in the name. On a pointer itself it stays, and is declined.
    static QualType aligned(QualType t) {
        const bool pointer = t.type && (t.type->kind == TypeKind::Pointer || t.type->kind == TypeKind::MemberPointer);
        return pointer ? t : QualType(t.type, t.quals & ~unsigned(QualUnaligned));
    }
    static unsigned access(Access a) { return a == Access::Public ? 0 : a == Access::Protected ? 1 : 2; }

    static bool deletes(StructorVariant v) { return v == StructorVariant::Deleting || v == StructorVariant::VectorDeleting; }
    // Whether it is ??_D, which only a class with virtual bases has, and not ??1.
    bool destroys_virtual_bases(const Function& f, StructorVariant variant) {
        if (f.kind != FunctionKind::Destructor || variant != StructorVariant::Complete || !f.scope || !f.scope->record) return false;
        std::set<const Record*> all;
        collect_bases(*f.scope->record, all);
        for (const Record* r : all)
            if (!r->complete) fail(invalid("the complete destructor of '" + f.scope->record->name + "': '" + r->name + "' is not complete and may have virtual bases"));
        return has_virtual_bases(*f.scope->record);
    }

    // The digit of something seen before, or false after remembering it.
    bool referenced(std::vector<std::string>& seen, const std::string& key) {
        if (raw_) return false;
        const auto found = std::find(seen.begin(), seen.end(), key);
        if (found == seen.end()) return false;
        out_ += static_cast<char>('0' + (found - seen.begin()));
        return true;
    }
    void remember(std::vector<std::string>& seen, const std::string& key) {
        if (!raw_ && seen.size() < 10) seen.push_back(key);
    }

    // ---- Names ----

    void source_name(const std::string& s) {
        if (s.empty()) return fail(unsupported("the name of something that has none"));
        if (referenced(names_, s)) return;
        remember(names_, s);
        out_ += s + "@";
    }

    void record_name(const Record& r) {
        if (!r.is_template) return source_name(r.name);
        template_instance(r.name, r.template_args);
    }
    void template_instance(const std::string& name, const std::vector<TemplateArg>& args) {
        Microsoft inner(all_, raw_, true);
        inner.out_ = "?$";
        inner.source_name(name);
        inner.template_args(args);
        absorb(inner);
        source_name(inner.out_); // an instance is a name like any other, arguments included
    }

    // The scopes from the inside out, and the @ that ends them.
    void scopes(const Scope* s, bool of_variable = false) {
        for (; s; s = s->parent, of_variable = false) {
            switch (s->kind) {
            case ScopeKind::Namespace:
            case ScopeKind::InlineNamespace:
                if (s->name.empty())
                    return fail(unsupported("Microsoft names in an anonymous namespace contain a hash of the source file"));
                source_name(s->name);
                break;
            case ScopeKind::Record: record_name(*s->record); break;
            case ScopeKind::Enum: source_name(s->enumeration->name); break;
            case ScopeKind::Function:
                if (!s->function) return fail(invalid("a function scope has no function"));
                out_ += "?1??"; // block 1, then the function's own symbol
                if (has_plain_name(abi_.facts, *s->function)) {
                    source_name(s->function->name);
                    scopes(abi_.facts.c_scopes_are_plain ? s->function->scope : nullptr);
                    if (abi_.facts.c_scopes_are_plain || of_variable) out_ += "9";
                    else {
                        out_ += "Y";
                        type_of(*s->function, StructorVariant::Base);
                    }
                } else {
                    encoding(*s->function, StructorVariant::Base);
                }
                out_ += "@";
                return;
            }
        }
        out_ += "@";
    }

    void unqualified(const Function& f, StructorVariant variant) {
        switch (f.kind) {
        case FunctionKind::Constructor: out_ += "?0"; return;
        case FunctionKind::Destructor:
            out_ += variant == StructorVariant::Deleting         ? "?_G"
                    : variant == StructorVariant::VectorDeleting ? "?_E"
                    : destroys_virtual_bases(f, variant)         ? "?_D"
                                                                 : "?1";
            return;
        case FunctionKind::Conversion: out_ += "?B"; return;
        case FunctionKind::Literal:
            out_ += "?__K";
            source_name(f.name);
            return;
        case FunctionKind::Free:
        case FunctionKind::Method:
        case FunctionKind::StaticMethod:
            if (f.op == Operator::None) source_name(f.name);
            else out_ += operator_code(f.op);
            return;
        }
    }

    // ---- Types ----

    // After the letter of a pointer or reference: E for 64 bits, I for __restrict, then what it points to.
    void pointee(const Type& t, unsigned own_quals) {
        const std::string marks = own_quals & QualRestrict ? "EI" : "E";
        if (!t.element.type) return fail(invalid("a pointer points to nothing"));
        const bool function = t.element.type->kind == TypeKind::FunctionProto;
        if (t.kind == TypeKind::MemberPointer) {
            if (function) {
                out_ += own_quals & QualRestrict ? "I8" : "8";
                name(*t.member_of);
                restricted(*t.element.type->function, false);
                return signature(*t.element.type->function, true);
            }
            out_ += marks + pointee_quals(t.element.quals, "QRST");
            name(*t.member_of);
            return type(aligned(t.element), Drop);
        }
        if (!function) out_ += marks;
        else if (own_quals & QualRestrict) out_ += "I";
        type(t.element, Mangle);
    }

    void array(QualType t) {
        std::string dimensions;
        unsigned count = 0;
        const unsigned quals = all_quals(t);
        while (t.type && t.type->kind == TypeKind::Array) {
            dimensions += microsoft_number(t.type->count, false);
            ++count;
            t = t.type->element;
        }
        out_ += "Y" + microsoft_number(count, false) + dimensions;
        type(QualType(t.type, quals), Escape);
    }

    void vector(const Type& t) {
        if (!t.element.type) return fail(invalid("a vector has no element type"));
        const TypeKind of = t.element.type->kind;
        const uint64_t bits = t.count * (of == TypeKind::Float ? 32 : 64);
        if (abi_.facts.intel_vectors_in_names && of == TypeKind::LongLong && bits == 64) return artificial("T__m64");
        if (abi_.facts.intel_vectors_in_names && (bits == 128 || bits == 256 || bits == 512)) {
            const std::string intel = "__m" + std::to_string(bits);
            if (of == TypeKind::Float) return artificial("T" + intel);
            if (of == TypeKind::LongLong) return artificial("T" + intel + "i");
            if (of == TypeKind::Double) return artificial("U" + intel + "d");
        }
        clang_template("__vector", t.element, t.count);
    }
    void artificial(const std::string& tag_and_name) {
        out_ += tag_and_name[0];
        source_name(tag_and_name.substr(1));
        out_ += "@";
    }
    // Types that only Clang has are written as templates of a namespace __clang.
    void clang_template(const std::string& name, QualType element, uint64_t count) {
        Microsoft inner(all_, raw_, true);
        inner.out_ = "?$";
        inner.source_name(name);
        inner.type(element, Escape);
        if (count) inner.out_ += "$0" + microsoft_number(count, false);
        absorb(inner);
        out_ += name == "__vector" ? "T" : "U";
        source_name(inner.out_);
        source_name("__clang");
        out_ += "@";
    }

    void convention(CallConv conv) {
        switch (conv) { // 64-bit code has two: the others are accepted and mean the first
        case CallConv::Default:
        case CallConv::Cdecl:
        case CallConv::Stdcall:
        case CallConv::Fastcall:
        case CallConv::Thiscall:
        case CallConv::Win64: out_ += "A"; return;
        case CallConv::Vectorcall:
            if (!abi_.facts.has_vectorcall) fail(unsupported("__vectorcall for this target"));
            out_ += "Q";
            return;
        case CallConv::SysV64: fail(unsupported("sysv_abi in a Microsoft name")); return;
        }
    }
    // cl writes the I of a member function, but not always in a type, and for a template only if the explicit instantiation has the word.
    void restricted(const FunctionType& f, bool is_function) {
        if (f.this_quals & QualRestrict && !is_function && !abi_.facts.restrict_in_function_types)
            fail(unsupported("a type of a member function, or a template of one, with __restrict: cl writes the word in some names and not in others"));
    }
    void this_quals(const FunctionType& f) {
        out_ += "E";
        if (f.this_quals & QualRestrict) out_ += "I";
        if (f.this_quals & QualUnaligned && f.ref_qual != RefQual::None)
            fail(unsupported("a member function with __unaligned and & or &&, whose letters cl and Clang write in different orders"));
        if (f.ref_qual == RefQual::LValue) out_ += "G";
        if (f.ref_qual == RefQual::RValue) out_ += "H";
        out_ += pointed_quals(f.this_quals);
    }
    void signature(const FunctionType& f, bool has_this, bool write_noexcept = true) {
        if (has_this) this_quals(f);
        convention(f.conv);
        type(f.result, Result);
        parameters(f);
        out_ += f.is_noexcept && write_noexcept && abi_.facts.noexcept_in_names ? "_E" : "Z";
    }
    // A * or & that stands with auto is not in it, nor const behind one.
    void deduced_word(QualType t) {
        out_ += std::string("?") + "ABCD"[cv(t.quals)];
        while (t.type && t.type->element.type) t = t.type->element;
        if (t.quals & QualUnaligned) return fail(unsupported("a deduced result with __unaligned"));
        const bool plain = t.type && t.type->kind == TypeKind::Auto;
        out_ += "?";
        source_name(plain ? "<auto>" : "<decltype-auto>"); // counted among the names, as if it were a class
        out_ += "@";
    }
    void parameters(const FunctionType& f) {
        if (f.params.empty() && !f.variadic) {
            out_ += "X";
            return;
        }
        for (QualType p : f.params) parameter(p);
        out_ += f.variadic ? "Z" : "@";
    }
    void parameter(QualType t) {
        // Types that only differ in const on a parameter of a function they point to are the same type, though they
        // are written differently: the raw form leaves it out, so the second one refers to the first.
        if (!as_written_) t.quals = abi_.facts.restrict_tells_params ? t.quals & QualRestrict : 0;
        if (raw_) return type(t, Drop);
        Microsoft full(all_, true);
        full.type(t, Drop);
        absorb(full);
        // const on the parameter itself does tell two apart, even where it is not written.
        const std::string key = full.out_ + "ABCD"[cv(t.quals)];
        if (referenced(params_, key)) return;
        const size_t before = out_.size();
        type(t, Drop);
        if (out_.size() - before > 1) remember(params_, key);
    }

    // ---- Template arguments ----

    void template_args(const std::vector<TemplateArg>& args, bool of_function = false) {
        for (size_t i = 0; i < args.size(); ++i) {
            if (i && args[i].kind == TemplateArg::Pack && args[i - 1].kind == TemplateArg::Pack) out_ += "$$Z";
            template_arg(args[i], of_function);
        }
    }
    // A field of the class, also one in an unnamed struct or union in it, and where it is.
    static const Field* field_named(Records& all, const Record& r, const std::string& name, uint64_t& offset) {
        const linkrule::Result<ClassLayout>& layout = all.layout(r);
        for (size_t i = 0; layout && i < r.fields.size(); ++i) {
            const Field& f = r.fields[i];
            const Field* found = f.name == name ? &f : nullptr;
            if (f.name.empty() && f.type.type->kind == TypeKind::Record) found = field_named(all, *f.type.type->record, name, offset);
            if (!found) continue;
            offset += layout->field_bit_offsets[i] / 8;
            return found;
        }
        return nullptr;
    }
    // The letter says how many fields a pointer to member has. Then come the function and the numbers.
    void member_pointer(const TemplateArg& a, bool of_function) {
        const Type& t = *a.type.type;
        if (!t.member_of || !t.element.type) return fail(invalid("a pointer to member without a class or a type"));
        const bool function = t.element.type->kind == TypeKind::FunctionProto, null = a.kind == TemplateArg::NullPointer;
        TableContext context(all_);
        const linkrule::Result<std::vector<MemberPointerField>> fields = member_pointer_fields(context.records, *t.member_of, function);
        if (!fields) return fail(fields.error());
        std::vector<int64_t> numbers;
        if (null && a.deduced_type) return fail(unsupported("a null pointer to a member for a template parameter declared with auto: cl and Clang write it in ways of their own"));
        const std::string code = std::string(function ? "1HIJ" : "0FG").substr(fields->size() - 1, 1);
        if (null) {
            if (of_function ? function || fields->size() > 1 || abi_.facts.null_data_member_by_template : function && fields->size() == 1) {
                value_code(a, "0A@");
                return;
            }
            for (const MemberPointerField& f : *fields) numbers.push_back(f.null);
            value_code(a, code);
        } else {
            const Scope* const scope = function ? a.function->scope : a.variable->scope;
            if (!scope || scope->kind != ScopeKind::Record || scope->record != t.member_of)
                return fail(invalid("a template argument that would have to be converted to a pointer to a member of another class"));
            uint64_t offset = 0;
            const Field* const field = function ? nullptr : field_named(context.records, *t.member_of, a.variable->name, offset);
            if (!function && (!field || field->is_bitfield)) return fail(invalid("a template argument that points to no field of its class"));
            const linkrule::Result<MemberPointerValue> value =
                function ? member_pointer_value(context, *t.member_of, *a.function) : member_pointer_value(context, *t.member_of, *t.member_of, offset);
            if (!value) return fail(value.error());
            numbers = value->numbers;
            value_code(a, code);
            if (function) out_ += "?";
            if (function && a.function->is_virtual) {
                for (const NamePiece& p : virtual_call_thunk(abi_, *a.function, value->thunk.offset)) piece(p);
            } else if (function) {
                as_written_ = !raw_; // a declaration again
                encoding(*a.function, StructorVariant::Base);
                as_written_ = false;
            }
        }
        for (size_t i = function ? 1 : 0; i < numbers.size(); ++i) {
            const int64_t n = numbers[i]; // of a function an offset below 0 is written as 32 bits, but the -1 of a null pointer is not
            out_ += n >= 0 || null || !function ? microsoft_number(static_cast<uint64_t>(n < 0 ? -n : n), n < 0) : microsoft_number(static_cast<uint32_t>(n), false);
        }
    }
    // What a value starts with: $ and `code`, between them its type if the parameter is declared with auto.
    void value_code(const TemplateArg& a, const std::string& code) {
        out_ += "$";
        if (a.deduced_type && typed(a)) value_type(a);
        out_ += code;
    }
    bool typed(const TemplateArg& a) {
        if (abi_.facts.auto_args == AutoArgs::Unknown)
            fail(unsupported("a template parameter declared with auto, for a compiler of which no such name was seen"));
        if (abi_.facts.auto_args == AutoArgs::Plain && a.unlike_param)
            fail(unsupported("a template parameter declared with auto and more, which Clang writes in several ways"));
        return true;
    }
    // Without the & of a reference; a function becomes a pointer to it.
    void value_type(const TemplateArg& a) {
        out_ += "M";
        if (!a.type.type) return fail(invalid("a template argument has no type"));
        const Type& t = *a.type.type;
        const bool reference = t.kind == TypeKind::LValueRef;
        if (a.variable && a.variable->type.type && a.variable->type.type->kind == TypeKind::Array && t.element.type &&
            (reference || same_type(QualType(t.element.type), QualType(a.variable->type.type->element.type))))
            return fail(unsupported("an array for auto& or as a pointer to its first element for auto: cl writes its type in several ways"));
        if (a.function && a.function->type && abi_.facts.auto_args == AutoArgs::All)
            for (QualType p : a.function->type->params)
                if (p.quals) return fail(unsupported("a function with a const parameter for a template parameter declared with auto: cl writes the const in some names and not in others"));
        if (!reference) return type(QualType(a.type.type), Escape);
        if (!t.element.type || t.element.type->kind != TypeKind::FunctionProto) return type(t.element, Escape);
        Type to_function = t;
        to_function.kind = TypeKind::Pointer;
        type(QualType(&to_function), Escape);
    }
    void template_arg(const TemplateArg& a, bool of_function = false) {
        switch (a.kind) {
        case TemplateArg::TypeArg: return type(a.type, Escape);
        case TemplateArg::Integral: {
            // As a signed 64-bit number whatever the type: the highest unsigned long long is -1.
            const linkrule::Result<bool> fits = check_integral(all_, a);
            if (!fits) return fail(fits.error());
            const bool negative = a.value < 0;
            const uint64_t bits = static_cast<uint64_t>(a.value);
            value_code(a, "0" + microsoft_number(negative ? 0 - bits : bits, negative));
            return;
        }
        case TemplateArg::NullPointer:
            if (a.type.type && a.type.type->kind == TypeKind::MemberPointer) return member_pointer(a, of_function);
            value_code(a, "0A@");
            return;
        case TemplateArg::FunctionAddress:
            if (!a.function) return fail(invalid("a template argument points to nothing"));
            if (a.type.type && a.type.type->kind == TypeKind::MemberPointer) return member_pointer(a, of_function);
            if (a.function->kind == FunctionKind::Method) return fail(invalid("a pointer to a member function that is not of such a type"));
            value_code(a, "1?");
            as_written_ = !raw_; // a declaration again
            encoding(*a.function, StructorVariant::Base); // in full, even for extern "C"
            as_written_ = false;
            return;
        case TemplateArg::VariableAddress:
            if (!a.variable) return fail(invalid("a template argument points to nothing"));
            if (a.type.type && a.type.type->kind == TypeKind::MemberPointer) return member_pointer(a, of_function);
            value_code(a, abi_.facts.reference_args_differ && a.type.type && a.type.type->kind == TypeKind::LValueRef ? "E?" : "1?");
            if (abi_.facts.static_members_start_over && a.variable->scope &&
                a.variable->scope->kind == ScopeKind::Record) {
                Microsoft inner(all_, raw_);
                inner.encoding(*a.variable);
                absorb(inner);
                out_ += inner.out_;
                return;
            }
            return encoding(*a.variable);
        case TemplateArg::Template:
            out_ += tag_code(a.tag);
            source_name(a.name);
            return scopes(a.scope);
        case TemplateArg::Pack:
            if (a.pack.empty() && a.deduced_type) out_ += typed(a) && abi_.facts.auto_args == AutoArgs::All ? "$M$$VS" : "$S";
            else if (a.pack.empty()) out_ += a.type.type ? "$S" : "$$V";
            for (const TemplateArg& p : a.pack) template_arg(p, of_function);
            return;
        case TemplateArg::ParamValue: has_param(static_cast<uint64_t>(a.value)); return;
        }
    }
};
} // namespace

std::string microsoft_number(uint64_t magnitude, bool negative) {
    const std::string sign = negative ? "?" : "";
    if (magnitude >= 1 && magnitude <= 10) return sign + static_cast<char>('0' + magnitude - 1);
    std::string digits;
    do {
        digits.insert(digits.begin(), static_cast<char>('A' + (magnitude & 15)));
        magnitude >>= 4;
    } while (magnitude);
    return sign + digits + "@";
}

Result<std::string> microsoft_name(Records& all, const std::vector<NamePiece>& pieces) {
    Microsoft e(all);
    for (const NamePiece& p : pieces) e.piece(p);
    return e.result();
}

} // namespace linkrule
