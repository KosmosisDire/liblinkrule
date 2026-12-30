// Questions for the real compiler that the headers were read for, for everything of the headers that a program can name.
#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclTemplate.h>

#include "headers/check.hpp"
#include "verify/check.hpp"

namespace linkrule {

namespace {

// check.py makes a program of them. `answers` are the core's for that compiler.
class Sample {
public:
    Sample(const Abi& abi, const Parsed& parsed) : abi_(abi), parsed_(parsed) {}

    llvm::json::Object all() {
        for (size_t i = 0; i < parsed_.declarations.size(); ++i) {
            const Declaration& d = parsed_.declarations[i];
            if (!d.model) continue;
            if (d.model->record && d.model->record->complete) add(d, *clang::cast<clang::RecordDecl>(parsed_.from[i]));
            if (d.model->function) add(d, *clang::cast<clang::FunctionDecl>(parsed_.from[i]));
            if (abi_.target.os == OS::Windows && (d.model->function || d.model->variable)) link(d);
        }
        llvm::json::Object skipped;
        for (const auto& s : skipped_) skipped[s.first] = s.second;
        return llvm::json::Object{{"prelude", verify::declaration_prelude()}, {"classes", std::move(classes_)},
                                  {"functions", std::move(functions_)}, {"linked", std::move(linked_)}, {"skipped", std::move(skipped)}};
    }

private:
    const Abi& abi_;
    const Parsed& parsed_;
    llvm::json::Array classes_, functions_, linked_;
    std::map<std::string, unsigned> skipped_;

    // Why a program cannot write this name; nothing if it can.
    static std::string unnameable(const clang::NamedDecl& d) {
        for (const clang::Decl* at = &d; at; ) {
            if (at->getAccess() == clang::AS_private || at->getAccess() == clang::AS_protected) return "private or protected";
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
    static std::string unnameable(llvm::ArrayRef<clang::TemplateArgument> args) {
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
    static std::string unnameable(clang::QualType t) {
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

    void add(const Declaration& d, const clang::RecordDecl& from) {
        const clang::RecordDecl& def = *from.getDefinition();
        if (!can(unnameable(def))) return;
        const Record& r = *d.model->record;
        const Result<RecordLayout> layout = record_layout(abi_, r);
        const Result<RecordTraits> traits = record_traits(abi_, r);
        if (!layout || !traits) return void(can("declined: " + general((layout ? traits.error() : layout.error()).message)));
        const std::string type = verify::spell(d.model->type);
        llvm::json::Array asked{"sizeof(LrT)", "LR_ALIGNOF(LrT)"}, answers{layout->size, layout->align};
        const auto ask = [&](const std::string& what, uint64_t answer) {
            asked.push_back(what);
            answers.push_back(answer);
        };
        ask("std::is_empty<LrT>::value", traits->empty);
        ask("std::is_polymorphic<LrT>::value", traits->polymorphic);
        ask("std::is_abstract<LrT>::value", traits->abstract);
        ask("std::is_standard_layout<LrT>::value", traits->standard_layout);
        ask("std::is_trivially_copyable<LrT>::value", traits->trivially_copyable);
        size_t i = 0;
        for (const clang::FieldDecl* f : def.fields()) {
            const Field& field = r.fields[i];
            const uint64_t at = layout->field_bit_offsets[i++];
            if (f->getAccess() == clang::AS_private || f->getAccess() == clang::AS_protected || field.is_bitfield || field.name.empty() ||
                f->getType()->isReferenceType())
                continue;
            ask("offsetof(LrT, " + field.name + ")", at / 8);
        }
        const bool cl = abi_.target.compiler == Compiler::Msvc, clang = abi_.target.compiler == Compiler::Clang || abi_.target.compiler == Compiler::AppleClang;
        auto* in_cxx = const_cast<clang::CXXRecordDecl*>(clang::dyn_cast<clang::CXXRecordDecl>(&def)); // Sema may add its implicit members
        const char* const known = !in_cxx || !traits->trivially_copyable ? ""
                                  : (cl && odd_copy_for_cl(parsed_.sema, *in_cxx)) || (clang && (odd_copy_inside(*in_cxx) || copied_like_its_anonymous_union(*in_cxx))) ? "copy" : "";
        classes_.push_back(llvm::json::Object{{"name", d.name}, {"type", type}, {"asked", std::move(asked)}, {"answers", std::move(answers)}, {"known", known}});
    }

    // The address of a function that the headers only declare makes its symbol appear in the object file.
    void add(const Declaration& d, const clang::FunctionDecl& f) {
        const Function& ours = *d.model->function;
        const auto* method = clang::dyn_cast<clang::CXXMethodDecl>(&f);
        const bool ordinary = ours.kind == FunctionKind::Free || ours.kind == FunctionKind::Method || ours.kind == FunctionKind::StaticMethod;
        if (!ordinary || ours.op != Operator::None || ours.is_template || f.isDefined() || f.getMostRecentDecl()->isInlined() || f.isDeleted() ||
            f.getBuiltinID() || (method && (method->isVirtual() || clang::isa<clang::ClassTemplateSpecializationDecl>(method->getParent()))))
            return;
        std::string why = unnameable(f);
        if (why.empty()) why = unnameable(f.getType());
        if (!can(why)) return;
        const Result<std::string> symbol = symbol_name(abi_, ours, StructorVariant::Complete);
        if (!symbol) return void(can("declined: " + general(symbol.error().message)));
        FunctionType type = *ours.type;
        std::string name = d.name, spelled;
        Context c;
        if (ours.kind == FunctionKind::Method) spelled = verify::spell(c.member_pointer(ours.scope->record, c.function(type)));
        else spelled = verify::spell(c.pointer(c.function(type)));
        functions_.push_back(llvm::json::Object{{"name", d.name}, {"text", "static_cast<" + spelled + ">(&::" + name + ")"}, {"symbol", (d.dll_import ? "__imp_" : "") + *symbol}});
    }

    // For the DLL of check.py: every name there is to link with, and how.
    void link(const Declaration& d) {
        const Result<std::string> symbol =
            d.model->function ? symbol_name(abi_, *d.model->function, StructorVariant::Complete) : symbol_name(abi_, *d.model->variable);
        if (symbol) linked_.push_back(llvm::json::Object{{"name", d.name}, {"symbol", *symbol}, {"variable", d.kind == Declaration::Variable}, {"dll_import", d.dll_import}});
    }
};

// Mistakes the reader could make, made on purpose in everything it read. The comparison has to notice each one.

} // namespace

llvm::json::Object ask_the_compiler(const Abi& abi, const Parsed& parsed) { return Sample(abi, parsed).all(); }

} // namespace linkrule
