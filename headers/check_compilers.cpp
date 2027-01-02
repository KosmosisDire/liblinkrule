// Questions for the real compiler that the headers were read for, for everything of the headers that a program can name.
#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/Sema/Sema.h>

#include "headers/check.hpp"
#include "headers/check_types.hpp"
#include "verify/check.hpp"

namespace linkrule {

namespace {

// How C spells a type: verify::spell() does it for C++, with an alias template. Empty where C has no way that all compilers take.
class InC {
public:
    InC(const Abi& abi, const Parsed& parsed) : abi_(abi) {
        for (size_t i = 0; i < parsed.declarations.size(); ++i) {
            const auto* tag = clang::dyn_cast<clang::TagDecl>(parsed.from[i]);
            const Declaration& d = parsed.declarations[i];
            if (!tag || !d.model) continue;
            const Record* const r = d.model->record;
            const std::string word = !r ? "enum " : r->tag == Tag::Union ? "union " : "struct ";
            names_[r ? static_cast<const void*>(r) : d.model->enumeration] = (tag->getIdentifier() ? word : "") + (r ? r->name : d.model->enumeration->name);
        }
    }
    // The associations of a _Generic that is `value` for this type, or empty. For GCC _Float32 is another type than float, and only the check could
    // see that: the reader has one for both, as a linker does. So each of them may be any that has the same format, and none of another.
    std::string associations(QualType t, const std::string& value) const {
        std::string all;
        unsigned ways = 1;
        for (unsigned i = 0; i < ways; ++i) {
            choice_ = i;
            ways_ = 1;
            const std::string one = spell(t);
            if (one.empty()) return "";
            ways = ways_ > 300 ? 1 : ways_; // more than five in one type: only as the reader has it, and then a _Float32 there is a difference
            all += (i ? ", " : "") + one + ": " + value;
        }
        return all;
    }
    // `inner` is what stands where a declaration has the name.
    std::string spell(QualType t, const std::string& inner = "") const {
        const std::string quals = (t.quals & QualConst ? std::string("const ") : "") + (t.quals & QualVolatile ? "volatile " : "");
        const Type& type = *t.type;
        switch (type.kind) {
        case TypeKind::Pointer: {
            const TypeKind to = type.element.type->kind;
            const std::string pointer = "*" + quals + (t.quals & QualRestrict ? "__restrict " : "") + inner;
            if (to == TypeKind::FunctionProto) return spell(type.element, "(" + convention(type.element.type->function->conv) + pointer + ")");
            return spell(type.element, to == TypeKind::Array ? "(" + pointer + ")" : pointer);
        }
        case TypeKind::Array: return spell(QualType(type.element.type, type.element.quals | t.quals), inner + "[" + (type.unsized ? "" : std::to_string(type.count)) + "]");
        case TypeKind::FunctionProto: {
            std::string params;
            for (const QualType& p : type.function->params) {
                const std::string one = spell(p);
                if (one.empty()) return "";
                params += (params.empty() ? "" : ", ") + one;
            }
            return spell(type.function->result, inner + "(" + (params.empty() ? "void" : params) + (type.function->variadic ? ", ..." : "") + ")");
        }
        case TypeKind::Record: return named(quals, type.record, inner);
        case TypeKind::Enum: return named(quals, type.enumeration, inner);
        case TypeKind::Bool: return quals + "_Bool " + inner;
        case TypeKind::Complex:
        case TypeKind::Vector: return "";
        case TypeKind::Float: return quals + one_of({"float", "_Float32"}) + " " + inner;
        case TypeKind::Double: return quals + one_of({"double", "_Float64", "_Float32x"}) + " " + inner;
        case TypeKind::LongDouble:
            return quals + (abi_.target.arch == Arch::X86_64 || abi_.target.arch == Arch::X86 ? one_of({"long double", "_Float64x"}) : one_of({"long double", "_Float64x", "_Float128"})) + " " + inner;
        default: return type.kind <= TypeKind::LastScalar ? quals + verify::spell(QualType(t.type)) + " " + inner : "";
        }
    }

private:
    const Abi& abi_;
    std::map<const void*, std::string> names_;
    mutable unsigned choice_ = 0, ways_ = 1; // which of the ways to write a type is wanted, and how many there are

    std::string one_of(const std::vector<std::string>& words) const {
        if (abi_.target.compiler != Compiler::Gcc || abi_.target.compiler_major < 7) return words[0];
        const std::string& word = words[choice_ / ways_ % words.size()];
        ways_ *= unsigned(words.size());
        return word;
    }

    std::string named(const std::string& quals, const void* what, const std::string& inner) const {
        const auto found = names_.find(what);
        return found == names_.end() ? "" : quals + found->second + " " + inner;
    }
    static std::string convention(CallConv c) {
        switch (c) {
        case CallConv::Stdcall: return "__stdcall ";
        case CallConv::Fastcall: return "__fastcall ";
        case CallConv::Vectorcall: return "__vectorcall ";
        case CallConv::Win64: return "__attribute__((ms_abi)) ";
        case CallConv::SysV64: return "__attribute__((sysv_abi)) ";
        default: return "";
        }
    }
};

// check.py makes a program of them. `answers` are the core's for that compiler.
class Sample {
public:
    Sample(const Abi& abi, const Parsed& parsed, bool ours) : abi_(abi), parsed_(parsed), ours_(ours), c_(!parsed.sema.getLangOpts().CPlusPlus), in_c_(abi, parsed) {}

    llvm::json::Object all() {
        for (size_t i = 0; i < parsed_.declarations.size(); ++i) {
            const Declaration& d = parsed_.declarations[i];
            if (!d.model) continue;
            if (d.model->record && d.model->record->complete) add(d, *clang::cast<clang::RecordDecl>(parsed_.from[i]));
            if (d.kind == Declaration::Typedef) add(d, *clang::cast<clang::TypedefNameDecl>(parsed_.from[i]));
            if (d.model->enumeration && d.kind == Declaration::Enumeration) add(d, *clang::cast<clang::EnumDecl>(parsed_.from[i]));
            if (d.model->function) add(d, *clang::cast<clang::FunctionDecl>(parsed_.from[i]));
            if (abi_.target.os == OS::Windows && (d.model->function || d.model->variable)) link(d);
        }
        llvm::json::Object skipped;
        for (const auto& s : skipped_) skipped[s.first] = s.second;
        return llvm::json::Object{{"prelude", c_ ? "#define LR_ALIGNOF _Alignof" : verify::declaration_prelude()}, {"types", std::move(types_)},
                                  {"slots", std::move(slots_)}, {"functions", std::move(functions_)}, {"linked", std::move(linked_)}, {"skipped", std::move(skipped)}};
    }

private:
    const Abi& abi_;
    const Parsed& parsed_;
    const bool ours_; // the headers are a few lines of ours
    const bool c_;
    const InC in_c_;
    Context context_;
    llvm::json::Array types_, slots_, functions_, linked_; // types: also enumerations and typedefs. slots: pointers to virtual functions
    std::map<std::string, unsigned> skipped_;

    // Why a program cannot write this name; nothing if it can.
    std::string unnameable(const clang::NamedDecl& d) const {
        bool found = false; // by looking the name up. A function that only a class has declared, as its friend, is not
        for (const clang::Decl* one : d.redecls()) found = found || one->getFriendObjectKind() != clang::Decl::FOK_Undeclared;
        if (clang::isa<clang::FunctionDecl>(d) && !found) return "a friend that only its arguments find";
        for (const clang::Decl* at = &d; at; ) {
            if (is_hidden(*at)) return "private or protected";
            if (const auto* r = clang::dyn_cast<clang::CXXRecordDecl>(at)) {
                if (r->isLambda()) return "a lambda";
                if (const auto* s = clang::dyn_cast<clang::ClassTemplateSpecializationDecl>(r)) {
                    const std::string why = unnameable(s->getTemplateArgs().asArray());
                    if (!why.empty()) return why;
                }
            }
            const auto* named = clang::dyn_cast<clang::NamedDecl>(at);
            const auto* tag = clang::dyn_cast<clang::TagDecl>(at);
            if (tag && !tag->getIdentifier() && !tag->getTypedefNameForAnonDecl()) return "without a name";
            // `using X = struct {...};`: the core has no name for it either, and declines to write one. Any other refusal there still ends the check.
            if (tag && has_no_name_for_gcc(*tag, abi_.target)) return "without a name for GCC, which `using` does not give";
            // `typedef struct {...} X __attribute__((aligned));`: X is more aligned than the class, which has no other name.
            if (tag && !tag->getIdentifier() && tag->getTypedefNameForAnonDecl()->getMaxAlignment()) return "named by a typedef with an alignment of its own";
            const clang::DeclContext* around = at->getDeclContext()->getRedeclContext();
            if (around->isFunctionOrMethod()) return "inside a function";
            if (tag && tag->getIdentifier())
                for (const clang::NamedDecl* other : around->lookup(named->getDeclName()))
                    if (!clang::isa<clang::TypeDecl>(other) && !clang::isa<clang::ClassTemplateDecl>(other)) return "hidden by a function or variable";
            if (const auto* space = clang::dyn_cast<clang::NamespaceDecl>(around))
                if (space->isAnonymousNamespace()) return "in an anonymous namespace";
            at = around->isTranslationUnit() ? nullptr : clang::cast<clang::Decl>(around);
        }
        return "";
    }
    std::string unnameable(llvm::ArrayRef<clang::TemplateArgument> args) const {
        for (const clang::TemplateArgument& a : args) {
            std::string why;
            if (a.getKind() == clang::TemplateArgument::Type) why = unnameable(a.getAsType());
            if (a.getKind() == clang::TemplateArgument::Integral) why = unnameable(a.getIntegralType());
            if (a.getKind() == clang::TemplateArgument::Declaration) why = unnameable(*a.getAsDecl());
            if (a.getKind() == clang::TemplateArgument::Template) why = unnameable(*a.getAsTemplate().getAsTemplateDecl());
            if (a.getKind() == clang::TemplateArgument::Pack) why = unnameable(a.pack_elements());
            if (!why.empty()) return why;
        }
        return "";
    }
    std::string unnameable(clang::QualType t) const {
        t = t.getCanonicalType();
        if (const auto* tag = t->getAsTagDecl()) return unnameable(*tag);
        if (const auto* f = t->getAs<clang::FunctionProtoType>()) {
            std::string why = unnameable(f->getReturnType());
            for (clang::QualType p : f->param_types())
                if (why.empty()) why = unnameable(p);
            return why;
        }
        if (const auto* m = t->getAs<clang::MemberPointerType>()) {
            const std::string why = unnameable(*m->getMostRecentCXXRecordDecl());
            return why.empty() ? unnameable(m->getPointeeType()) : why;
        }
        if (!t->getPointeeType().isNull()) return unnameable(t->getPointeeType());
        if (const auto* a = t->getAsArrayTypeUnsafe()) return unnameable(a->getElementType());
        return "";
    }
    bool can(const std::string& why) {
        if (!why.empty()) ++skipped_[why];
        return why.empty();
    }

    // The questions about one type, which its answers follow one by one.
    struct Asked {
        llvm::json::Array asked, answers;
        void ask(const std::string& what, uint64_t answer) {
            asked.push_back(what);
            answers.push_back(answer);
        }
    };
    void add(const Declaration& d, const std::string& type, Asked& a) {
        types_.push_back(llvm::json::Object{{"name", d.name}, {"type", type}, {"asked", std::move(a.asked)}, {"answers", std::move(a.answers)}});
    }
    std::string spell(QualType t) const { return c_ ? in_c_.spell(t) : verify::spell(t); }
    // Whether `value` points to exactly this type: with a pointer around it nothing decays.
    std::string is_type(const std::string& pointer, QualType t) {
        const QualType to(context_.pointer(t));
        const std::string wanted = c_ ? in_c_.associations(to, "1") : spell(to);
        if (wanted.empty()) return "";
        return c_ ? "_Generic(" + pointer + ", " + wanted + ", default: 0)" : "std::is_same<decltype(" + pointer + "), " + wanted + ">::value";
    }

    void add(const Declaration& d, const clang::TypedefNameDecl& t) {
        std::string why = unnameable(t);
        if (why.empty()) why = unnameable(t.getUnderlyingType());
        if (!can(why) || t.getUnderlyingType()->isReferenceType()) return;
        const std::string question = is_type("(LrT*)0", d.model->type);
        if (!can(question.empty() ? "a type that C spells differently with each compiler" : "")) return;
        Asked a;
        a.ask(question, 1);
        if (!c_ && abi_.target.cxx_std >= 17) { // before, noexcept is not part of a type
            const Result<std::string> name = type_name(d.model->type);
            if (!name) std::fprintf(stderr, "no type_name(): %s: %s\n", d.name.c_str(), name.error().message.c_str()), std::exit(1);
            // cl has vectors only as classes of <immintrin.h>.
            if (abi_.target.compiler != Compiler::Msvc || name->find("vector_size") == std::string::npos) a.ask("std::is_same<LrT, " + *name + ">::value", 1);
        }
        add(d, (c_ ? "" : "::") + d.name, a);
    }

    void add(const Declaration& d, const clang::EnumDecl& e) {
        if (!can(unnameable(e)) || !e.getDefinition()) return;
        const Result<SizeAlign> layout = layout_of(abi_, d.model->type);
        if (!layout) return void(can("declined: " + general(layout.error().message)));
        Asked a;
        a.ask("sizeof(LrT)", layout->size);
        a.ask("LR_ALIGNOF(LrT)", layout->align);
        const TypeKind kind = d.model->enumeration->underlying.type->kind;
        const bool negative = kind == TypeKind::SChar || kind == TypeKind::Short || kind == TypeKind::Int || kind == TypeKind::Long || kind == TypeKind::LongLong;
        if (c_) a.ask("(LrT)-1 < (LrT)0", negative);
        else a.ask("std::is_same<std::underlying_type<LrT>::type, " + spell(d.model->enumeration->underlying) + ">::value", 1);
        if (!c_) a.ask("std::is_convertible<LrT, int>::value", !d.model->enumeration->scoped);
        for (const Declaration::Constant& one : d.constants)
            if (ours_) a.ask("(unsigned long long)" + (c_ ? "" : std::string("LrT::")) + one.name, one.value);
        add(d, spell(d.model->type), a);
    }

    void add(const Declaration& d, const clang::RecordDecl& from) {
        const clang::RecordDecl& def = *from.getDefinition();
        if (!can(unnameable(def))) return;
        const Record& r = *d.model->record;
        const Result<RecordLayout> layout = record_layout(abi_, r);
        const Result<RecordTraits> traits = record_traits(abi_, r);
        if (!layout || !traits) return void(can("declined: " + general((layout ? traits.error() : layout.error()).message)));
        Asked a;
        a.ask("sizeof(LrT)", layout->size);
        a.ask("LR_ALIGNOF(LrT)", layout->align);
        if (!c_) {
            a.ask("std::is_empty<LrT>::value", traits->empty);
            a.ask("std::is_polymorphic<LrT>::value", traits->polymorphic);
            a.ask("std::is_abstract<LrT>::value", traits->abstract);
            a.ask("std::is_standard_layout<LrT>::value", traits->standard_layout);
            a.ask("std::is_trivially_copyable<LrT>::value", traits->trivially_copyable);
            const auto usable = [](const RecordTraits::Member& m, Access access) { return m.state == RecordTraits::Member::Usable && access == Access::Public; };
            // Without one of its own a class can have one from a base by `using Base::Base;`, which the model does not say.
            if (traits->default_ctor.state != RecordTraits::Member::Absent || r.bases.empty()) a.ask("std::is_default_constructible<LrT>::value", !traits->abstract && usable(traits->default_ctor, r.default_ctor_access) && usable(traits->dtor, r.dtor_access));
            FunctionType nothing;
            nothing.result = QualType(context_.scalar(TypeKind::Void));
            const Result<SizeAlign> pointer = layout_of(abi_, QualType(context_.member_pointer(&r, QualType(context_.function(nothing)))));
            if (pointer) a.ask("sizeof(void (LrT::*)())", pointer->size);
        }
        size_t i = 0;
        for (const clang::FieldDecl* f : def.fields()) {
            const Field& field = r.fields[i];
            const uint64_t at = layout->field_bit_offsets[i++];
            if (f->getAccess() == clang::AS_private || f->getAccess() == clang::AS_protected || field.is_bitfield || field.name.empty() ||
                f->getType()->isReferenceType())
                continue;
            a.ask("offsetof(LrT, " + field.name + ")", at / 8);
            const std::string typed = unnameable(f->getType()).empty() ? is_type("&((LrT*)0)->" + field.name, field.type) : "";
            if (!typed.empty()) a.ask(typed, 1);
        }
        add(d, spell(d.model->type), a);
    }

    // The address of a function that the headers only declare makes its symbol appear in the object file.
    void add(const Declaration& d, const clang::FunctionDecl& f) {
        const Function& ours = *d.model->function;
        const auto* method = clang::dyn_cast<clang::CXXMethodDecl>(&f);
        if (ours.kind == FunctionKind::Method && (!ours.scope || !ours.scope->record)) return void(can("a member without its class"));
        if (ours.is_virtual && ours.kind == FunctionKind::Method && !ours.is_deleted) return add_slot(d, *method);
        const bool ordinary = ours.kind == FunctionKind::Free || ours.kind == FunctionKind::Method || ours.kind == FunctionKind::StaticMethod;
        if (!ordinary || ours.op != Operator::None || ours.is_template || (!ours_ && (f.isDefined() || f.getMostRecentDecl()->isInlined())) || d.symbol == Declaration::InNobody ||
            f.getBuiltinID() || (method && (method->isVirtual() || clang::isa<clang::ClassTemplateSpecializationDecl>(method->getParent()))))
            return;
        std::string why = unnameable(f);
        if (why.empty()) why = unnameable(f.getType());
        if (!can(why)) return;
        const Result<std::string> symbol = symbol_name(abi_, ours, StructorVariant::Complete);
        if (!symbol) return void(can("declined: " + general(symbol.error().message)));
        FunctionType type = *ours.type;
        const QualType function(context_.function(type));
        const QualType to(ours.kind == FunctionKind::Method ? context_.member_pointer(ours.scope->record, function) : context_.pointer(function));
        const std::string spelled = c_ ? in_c_.associations(to, "1") : spell(to);
        if (!can(spelled.empty() ? "a type that C spells differently with each compiler" : "")) return;
        // In C an array of size -1 is refused, as the cast is in C++.
        const std::string text = c_ ? "(sizeof(char[_Generic(&" + ours.name + ", " + spelled + ", default: -1)]), (void*)&" + ours.name + ")" : "static_cast<" + spelled + ">(&::" + d.name + ")";
        functions_.push_back(llvm::json::Object{{"name", d.name}, {"text", text}, {"symbol", (d.dll_import ? "__imp_" : "") + *symbol}, {"here", d.symbol != Declaration::InLibrary}});
    }

    // Where the virtual table has a function is in a pointer to it: as a number, or for Microsoft in the name of what it points to.
    void add_slot(const Declaration& d, const clang::CXXMethodDecl& m) {
        const Function& ours = *d.model->function;
        std::string why = unnameable(m);
        if (why.empty()) why = unnameable(m.getType());
        if (!can(why)) return;
        const QualType type(context_.member_pointer(ours.scope->record, QualType(context_.function(*ours.type))));
        const Result<MemberPointerLayout> layout = member_pointer_layout(abi_, type);
        const Result<MemberPointerValue> value = member_pointer_to(abi_, type, ours);
        if (!layout || !value) return void(can("declined: " + general((layout ? value.error() : layout.error()).message)));
        llvm::json::Array fields;
        for (size_t i = 0; i < layout->fields.size(); ++i)
            fields.push_back(llvm::json::Array{layout->fields[i].offset, layout->fields[i].size, value->numbers[i]});
        const Result<std::string> symbol = value->function ? symbol_name(abi_, *value) : std::string();
        if (!symbol) return void(can("declined: " + general(symbol.error().message)));
        const std::string spelled = spell(type);
        slots_.push_back(llvm::json::Object{{"name", d.name}, {"type", spelled}, {"text", "static_cast<" + spelled + ">(&::" + d.name + ")"}, {"fields", std::move(fields)}, {"symbol", *symbol}});
    }

    // For the DLL of check.py: every name there is to link with, and how.
    void link(const Declaration& d) {
        const Result<std::string> symbol =
            d.model->function ? symbol_name(abi_, *d.model->function, StructorVariant::Complete) : symbol_name(abi_, *d.model->variable);
        if (symbol) linked_.push_back(llvm::json::Object{{"name", d.name}, {"symbol", *symbol}, {"variable", d.kind == Declaration::Variable}, {"dll_import", d.dll_import}});
    }
};

} // namespace

llvm::json::Object ask_the_compiler(const Abi& abi, const Parsed& parsed, bool ours) { return Sample(abi, parsed, ours).all(); }

} // namespace linkrule
