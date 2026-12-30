// Reads headers and compares, for every complete class and every function in them, what the core makes of the declarations with what
// Clang itself says for the same target. Run by check.py, which knows where the headers are.
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Mangle.h>
#include <clang/AST/RecordLayout.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/TargetInfo.h>
#include <clang/Basic/Version.h>
#include <clang/Sema/Sema.h>
#include <llvm/Support/JSON.h>

#include "headers/reader.hpp"
#include "linkrule/abi.hpp"
#include "verify/check.hpp"

using namespace linkrule;

namespace {

struct Count {
    unsigned there = 0;    // by a walk of our own through what Clang has
    unsigned compared = 0; // = equal + different
    unsigned equal = 0;
    unsigned declined = 0; // what the reader or the core cannot do
    unsigned unlinked = 0; // kNothingToLink
    unsigned unseen = 0;   // there, but the reader does not mention it
    unsigned known = 0;    // of the different ones: see odd_copy_inside()
    unsigned answers = 0;  // single numbers and names that were compared
    std::map<std::string, unsigned> reasons;
    std::map<std::string, std::string> examples; // one for each reason
    std::map<std::string, std::vector<std::string>> missed; // by reason, the declined ones that a library can have a symbol for
    std::vector<std::string> known_names;
    std::vector<std::string> differences; // the first ones, all are counted
};

// Without what is only true of this one: names between quotes.
std::string general(const std::string& reason) {
    std::string s;
    bool quoted = false;
    for (char c : reason) {
        if (c == '\'') {
            if (!quoted) s += "'...'";
            quoted = !quoted;
        } else if (!quoted) {
            s += c;
        }
    }
    const size_t inner = s.rfind("by value: "), mistake = s.find("Clang finds a mistake");
    if (mistake != std::string::npos) return s.substr(0, s.find(':', mistake)); // the rest is Clang's own message
    return inner == std::string::npos ? s : "by value: " + s.substr(inner + 10);
}

// Three mistakes of the core that real headers showed. Until they are repaired such classes are counted as known to be wrong, and the
// compiler has to disagree about each.

// Whether something inside of a class has a deleted copy that is not written `const X&`: Microsoft's std::pair has
// `operator=(const volatile pair&) = delete`, and a template that assigns. Record can only say Deleted, and the core takes the class
// around it for trivially copyable. Clang says no to all of them.
bool odd_copy_inside(const clang::CXXRecordDecl& c) {
    const auto odd = [](clang::QualType t) {
        const clang::CXXRecordDecl* part = t->getBaseElementTypeUnsafe()->getAsCXXRecordDecl();
        if (!part || !(part = part->getDefinition())) return false;
        for (const clang::CXXMethodDecl* m : part->methods()) {
            const auto* made = clang::dyn_cast<clang::CXXConstructorDecl>(m);
            if (m->isDeletedAsWritten() && (m->isCopyAssignmentOperator() || (made && made->isCopyConstructor())) &&
                m->getParamDecl(0)->getType().getNonReferenceType().getCVRQualifiers() != clang::Qualifiers::Const)
                return true;
        }
        return odd_copy_inside(*part);
    };
    for (const clang::CXXBaseSpecifier& b : c.bases())
        if (odd(b.getType())) return true;
    for (const clang::FieldDecl* f : c.fields())
        if (odd(f->getType())) return true;
    return false;
}
// cl says no only to a class that is assigned by calling that template, not where assigning is deleted. GCC says yes to all.
bool odd_copy_for_cl(clang::Sema& sema, clang::CXXRecordDecl& c) {
    if (!odd_copy_inside(c)) return false;
    const clang::CXXMethodDecl* const used = sema.LookupCopyingAssignment(&c, clang::Qualifiers::Const, false, 0);
    return used && !used->isDeleted() && !used->getPrimaryTemplate() && !used->isTrivial();
}

// For Clang alone, what is in an anonymous union counts as if it were in the class itself: with a member that has a move constructor of
// its own, neither is trivially copyable. With a named union the class is, for its assignments and constructors are deleted.
bool copied_like_its_anonymous_union(const clang::CXXRecordDecl& c) {
    for (const clang::FieldDecl* f : c.fields())
        if (f->isAnonymousStructOrUnion() && !f->getType()->getAsCXXRecordDecl()->getDefinition()->isTriviallyCopyable()) return true;
    return false;
}

// In a union cl counts an array without a size, or of size 0, as one element; Clang and the core as nothing.
bool large_union_for_cl(const clang::ASTContext& ast, const clang::RecordDecl& r) {
    const auto inside = [&](clang::QualType t) {
        const clang::RecordDecl* part = t->getBaseElementTypeUnsafe()->getAsRecordDecl();
        return part && part->getDefinition() && large_union_for_cl(ast, *part->getDefinition());
    };
    for (const clang::FieldDecl* f : r.fields()) {
        if (inside(f->getType())) return true;
        const clang::ArrayType* a = ast.getAsArrayType(f->getType());
        const auto* sized = a ? clang::dyn_cast<clang::ConstantArrayType>(a) : nullptr;
        if (r.isUnion() && a && !(sized && sized->getSize().getBoolValue()) && ast.getTypeSizeInChars(a->getElementType()) > ast.getASTRecordLayout(&r).getSize())
            return true;
    }
    if (const auto* c = clang::dyn_cast<clang::CXXRecordDecl>(&r))
        for (const clang::CXXBaseSpecifier& b : c->bases())
            if (inside(b.getType())) return true;
    return false;
}

class Comparison {
public:
    Comparison(const Abi& abi, const Parsed& parsed)
        : abi_(abi), parsed_(parsed), ast_(parsed.sema.Context), mangler_(ast_.createMangleContext()) {}

    Count classes, functions, variables;

    void all() {
        count();
        for (size_t i = 0; i < parsed_.declarations.size(); ++i) {
            const Declaration& d = parsed_.declarations[i];
            const clang::Decl* const from = parsed_.from[i];
            if (d.kind == Declaration::Class) {
                const auto* def = clang::cast<clang::RecordDecl>(from)->getDefinition();
                if (!def) continue; // nothing to ask about
                known_.insert(def->getCanonicalDecl());
                if (!d.model) decline(classes, d, d.model.error());
                else compare(d, *def);
            } else if (d.kind == Declaration::Function) {
                known_.insert(from->getCanonicalDecl());
                if (!d.model) decline(functions, d, d.model.error(), from);
                else compare(d, labelled(*clang::cast<clang::FunctionDecl>(from)));
            } else if (d.kind == Declaration::Variable) {
                known_.insert(from->getCanonicalDecl());
                if (!d.model) decline(variables, d, d.model.error(), from);
                else compare(d, labelled(*clang::cast<clang::VarDecl>(from)));
            }
        }
        unseen(classes, there_.classes);
        unseen(functions, there_.functions);
        unseen(variables, there_.variables);
    }

private:
    const Abi& abi_;
    const Parsed& parsed_;
    clang::ASTContext& ast_;
    std::unique_ptr<clang::MangleContext> mangler_;
    std::set<const clang::Decl*> known_;

    // Everything that Clang has, found by its own visitor and not by the reader's walk.
    struct There : clang::RecursiveASTVisitor<There> {
        std::set<const clang::Decl*> classes, functions, variables;
        bool shouldVisitTemplateInstantiations() const { return true; }
        bool VisitRecordDecl(clang::RecordDecl* r) {
            if (r->isThisDeclarationADefinition() && !r->isDependentContext() && !r->isImplicit() && !inside(*r)) classes.insert(r->getCanonicalDecl());
            return true;
        }
        bool VisitFunctionDecl(clang::FunctionDecl* f) {
            const bool guide = clang::isa<clang::CXXDeductionGuideDecl>(f);
            if (!f->isDependentContext() && !f->isImplicit() && !guide && !f->getDescribedFunctionTemplate() && !inside(*f)) functions.insert(f->getCanonicalDecl());
            return true;
        }
        bool VisitVarDecl(clang::VarDecl* v) {
            if (v->hasGlobalStorage() && !v->isStaticLocal() && !v->getDeclContext()->isDependentContext() && !v->isImplicit() && !v->getDescribedVarTemplate() &&
                !clang::isa<clang::VarTemplatePartialSpecializationDecl>(v) && !inside(*v))
                variables.insert(v->getCanonicalDecl());
            return true;
        }
        // In the body of a function, a lambda also in an initializer: not what a header offers.
        static bool inside(const clang::Decl& d) {
            const auto* r = clang::dyn_cast<clang::CXXRecordDecl>(&d);
            if (r && r->isLambda()) return true;
            for (const clang::DeclContext* c = d.getDeclContext(); c; c = c->getParent()) {
                const auto* around = clang::dyn_cast<clang::CXXRecordDecl>(c);
                if (c->isFunctionOrMethod() || (around && around->isLambda())) return true;
            }
            return false;
        }
    } there_;

    void count() {
        there_.TraverseDecl(ast_.getTranslationUnitDecl());
        classes.there = static_cast<unsigned>(there_.classes.size());
        functions.there = static_cast<unsigned>(there_.functions.size());
        variables.there = static_cast<unsigned>(there_.variables.size());
    }
    void unseen(Count& c, const std::set<const clang::Decl*>& all) {
        for (const clang::Decl* d : all) {
            if (known_.count(d)) continue;
            if (!c.unseen++ || c.unseen < 4) {
                std::string name;
                llvm::raw_string_ostream(name) << clang::cast<clang::NamedDecl>(d)->getQualifiedNameAsString();
                c.differences.push_back("not in the reader's list: " + name);
            }
        }
    }

    // How a library can have the symbol of a function or variable, as not every file that uses it makes its own; else null.
    static const char* in_a_library(const clang::Decl& d) {
        if (d.getMostRecentDecl()->hasAttr<clang::DLLImportAttr>()) return "dllimport";
        if (const auto* f = clang::dyn_cast<clang::FunctionDecl>(&d)) {
            if (f->isDeleted() || f->isDefaulted() || f->isConsteval()) return nullptr;
            if (f->getTemplateSpecializationKind() == clang::TSK_ExplicitInstantiationDeclaration) return "extern template";
            const clang::FunctionDecl* written = f->getTemplateInstantiationPattern(false);
            if (f->isDefined() || (written && written->isDefined())) return nullptr;
            // Mostly like std::declval, only to be asked about. A library would have to instantiate it without the headers saying so.
            return f->isTemplateInstantiation() ? "a template without a body" : "no body";
        }
        if (const auto* v = clang::dyn_cast<clang::VarDecl>(&d)) {
            if (v->getTemplateSpecializationKind() == clang::TSK_ExplicitInstantiationDeclaration) return "extern template";
            const clang::VarDecl* written = v->getTemplateInstantiationPattern();
            for (const clang::VarDecl* one : {v, written}) // a constant with its value in the class needs no symbol to be used
                if (one && (one->hasDefinition() != clang::VarDecl::DeclarationOnly || one->getAnyInitializer())) return nullptr;
            return "no definition";
        }
        return nullptr;
    }

    static void decline(Count& c, const Declaration& d, const Error& why, const clang::Decl* from = nullptr) {
        if (why.message == kNothingToLink) {
            ++c.unlinked;
            return;
        }
        ++c.declined;
        if (!c.reasons[general(why.message)]++) c.examples[general(why.message)] = d.name + ": " + why.message;
        if (const char* how = from ? in_a_library(*from) : nullptr) c.missed[general(why.message)].push_back(d.name + " (" + how + ", " + d.file.substr(d.file.find_last_of("/\\") + 1) + ":" + std::to_string(d.line) + ")");
    }

    // The answers about one declaration. It counts once, whatever is wrong with it.
    struct One {
        std::string wrong;
        unsigned answers = 0;
        bool known = false; // why it is wrong
        template <class A, class B> void same(const std::string& what, const A& ours, const B& clangs) {
            ++answers;
            if (ours == clangs || !wrong.empty()) return;
            std::ostringstream s;
            s << what << ": the library says " << ours << ", Clang says " << clangs;
            wrong = s.str();
        }
    };
    static void settle(Count& c, const Declaration& d, const One& one) {
        ++c.compared;
        c.answers += one.answers;
        if (one.wrong.empty()) {
            ++c.equal;
            return;
        }
        if (one.known) {
            ++c.known;
            c.known_names.push_back(d.name);
            return;
        }
        if (c.differences.size() < 400) c.differences.push_back(d.name + " (" + d.file + ":" + std::to_string(d.line) + "): " + one.wrong);
    }

    // The first declaration makes the name, unless a later one has an asm label.
    template <class D> static const D& labelled(const D& d) {
        const D& last = *d.getMostRecentDecl();
        return last.template hasAttr<clang::AsmLabelAttr>() ? last : *d.getCanonicalDecl();
    }

    void compare(const Declaration& d, const clang::RecordDecl& def) {
        const Record& r = *d.model->record;
        const Result<RecordLayout> ours = record_layout(abi_, r);
        if (!ours) return decline(classes, d, ours.error());
        One one;
        const clang::ASTRecordLayout& theirs = ast_.getASTRecordLayout(&def);
        one.same("size", ours->size, static_cast<uint64_t>(theirs.getSize().getQuantity()));
        one.same("alignment", ours->align, static_cast<uint64_t>(theirs.getAlignment().getQuantity()));
        one.same("number of fields", ours->field_bit_offsets.size(), static_cast<size_t>(theirs.getFieldCount()));
        for (unsigned i = 0; i < theirs.getFieldCount() && i < ours->field_bit_offsets.size(); ++i)
            one.same("offset of field " + std::to_string(i) + " '" + r.fields[i].name + "' in bits", ours->field_bit_offsets[i], theirs.getFieldOffset(i));
        if (const auto* c = clang::dyn_cast<clang::CXXRecordDecl>(&def)) {
            one.same("number of bases", ours->base_offsets.size(), static_cast<size_t>(c->getNumBases()));
            size_t i = 0;
            for (const clang::CXXBaseSpecifier& b : c->bases()) {
                const clang::CXXRecordDecl* const of = b.getType()->getAsCXXRecordDecl();
                const auto at = b.isVirtual() ? theirs.getVBaseClassOffset(of) : theirs.getBaseClassOffset(of);
                if (i < ours->base_offsets.size()) one.same("offset of base " + std::to_string(i), ours->base_offsets[i], static_cast<uint64_t>(at.getQuantity()));
                ++i;
            }
            one.same("number of virtual bases", ours->virtual_bases.size(), static_cast<size_t>(c->getNumVBases()));
            compare_traits(one, r, *c);
        }
        settle(classes, d, one);
    }

    // They show whether the special members and virtual functions were read right, which the places of fields often do not.
    void compare_traits(One& one, const Record& r, const clang::CXXRecordDecl& c) {
        const Result<RecordTraits> t = record_traits(abi_, r);
        if (!t) return;
        const clang::QualType type = ast_.getRecordType(&c);
        one.same("polymorphic", t->polymorphic, c.isPolymorphic());
        one.same("abstract", t->abstract, c.isAbstract());
        one.same("empty", t->empty, !c.isUnion() && c.isEmpty()); // as std::is_empty
        one.same("standard layout", t->standard_layout, c.isStandardLayout());
        const bool copyable = type.isTriviallyCopyableType(ast_);
        if (one.wrong.empty() && t->trivially_copyable && !copyable) one.known = odd_copy_inside(c) || copied_like_its_anonymous_union(c);
        one.same("trivially copyable", t->trivially_copyable, copyable);
        one.same("trivial destructor", t->dtor.trivial, c.hasTrivialDestructor());
        // Clang does not work it out for an anonymous union, which nothing can pass.
        if (!c.isAnonymousStructOrUnion()) one.same("passed like a C struct", t->trivial_for_calls, c.canPassInRegisters());
    }

    std::string mangled(clang::GlobalDecl d) {
        const auto* named = clang::cast<clang::NamedDecl>(d.getDecl());
        std::string s;
        llvm::raw_string_ostream out(s);
        if (mangler_->shouldMangleDeclName(named)) mangler_->mangleName(d, out);
        else out << named->getIdentifier()->getName();
        out.flush();
        if (!s.empty() && s[0] == '\1') return s.substr(1); // exactly this one
        return ast_.getTargetInfo().getUserLabelPrefix() + s;
    }

    void compare(const Declaration& d, const clang::FunctionDecl& f) {
        const Function& ours = *d.model->function;
        std::vector<std::pair<StructorVariant, clang::GlobalDecl>> variants;
        const bool microsoft = abi_.facts.cxx_abi == CxxAbi::Microsoft;
        if (const auto* made = clang::dyn_cast<clang::CXXConstructorDecl>(&f)) {
            variants.push_back({StructorVariant::Complete, clang::GlobalDecl(made, clang::Ctor_Complete)});
            if (!microsoft) variants.push_back({StructorVariant::Base, clang::GlobalDecl(made, clang::Ctor_Base)});
        } else if (const auto* ended = clang::dyn_cast<clang::CXXDestructorDecl>(&f)) {
            variants.push_back({StructorVariant::Base, clang::GlobalDecl(ended, clang::Dtor_Base)});
            // Microsoft's is the same function unless there are virtual bases to destroy.
            const bool same = microsoft && !ended->getParent()->getNumVBases();
            variants.push_back({StructorVariant::Complete, clang::GlobalDecl(ended, same ? clang::Dtor_Base : clang::Dtor_Complete)});
            if (ended->isVirtual()) variants.push_back({StructorVariant::Deleting, clang::GlobalDecl(ended, clang::Dtor_Deleting)});
        } else {
            variants.push_back({StructorVariant::Complete, clang::GlobalDecl(&f)});
        }
        One one;
        one.same("dllimport", d.dll_import, f.getMostRecentDecl()->hasAttr<clang::DLLImportAttr>());
        for (const auto& v : variants) {
            const Result<std::string> name = symbol_name(abi_, ours, v.first);
            if (!name) return decline(functions, d, name.error(), &f);
            one.same("name", *name, mangled(v.second));
        }
        settle(functions, d, one);
    }

    void compare(const Declaration& d, const clang::VarDecl& v) {
        const Result<std::string> name = symbol_name(abi_, *d.model->variable);
        if (!name) return decline(variables, d, name.error(), &v);
        One one;
        one.same("dllimport", d.dll_import, v.getMostRecentDecl()->hasAttr<clang::DLLImportAttr>());
        one.same("name", *name, mangled(clang::GlobalDecl(&v)));
        settle(variables, d, one);
    }
};

// Questions for the real compiler that the headers were read for, about everything that a program can name. check.py makes a program of
// them. `answers` are the core's for that compiler.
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
        const char* const known = cl && large_union_for_cl(parsed_.sema.Context, def) ? "size"
                                  : !in_cxx || !traits->trivially_copyable ? ""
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
bool plant(const std::string& mistake, const Parsed& parsed) {
    std::set<Record*> records;
    std::set<Function*> functions;
    for (const Declaration& d : parsed.declarations) {
        if (!d.model) continue;
        if (d.model->record) records.insert(const_cast<Record*>(d.model->record));
        if (d.model->function) functions.insert(const_cast<Function*>(d.model->function));
    }
    typedef std::function<bool(Record&)> InRecord;
    typedef std::function<bool(Function&)> InFunction;
    const std::map<std::string, InRecord> in_records = {
        {"lost_field", [](Record& r) { return r.fields.size() > 1 && (r.fields.pop_back(), true); }},
        {"lost_base", [](Record& r) { return !r.bases.empty() && (r.bases.pop_back(), true); }},
        {"lost_virtual_base", [](Record& r) {
             bool any = false;
             for (Base& b : r.bases) any |= b.is_virtual, b.is_virtual = false;
             return any;
         }},
        {"lost_virtual", [](Record& r) {
             bool any = false;
             for (const Function* m : r.methods) any |= m->is_virtual, const_cast<Function*>(m)->is_virtual = false;
             return any;
         }},
        {"lost_alignment", [](Record& r) {
             bool any = r.align != 0;
             r.align = 0;
             for (Field& f : r.fields) any |= f.align != 0, f.align = 0;
             return any;
         }},
        {"lost_packing", [](Record& r) {
             const bool any = r.pack || r.packed;
             r.pack = 0;
             r.packed = false;
             return any;
         }},
        {"lost_bit_width", [](Record& r) {
             bool any = false;
             for (Field& f : r.fields) any |= f.is_bitfield, f.is_bitfield = false;
             return any;
         }},
        {"lost_no_unique_address", [](Record& r) {
             bool any = false;
             for (Field& f : r.fields) any |= f.no_unique_address, f.no_unique_address = false;
             return any;
         }},
        {"lost_special_members", [](Record& r) {
             const bool any = r.dtor == Special::UserProvided || r.copy_ctor == Special::UserProvided;
             r.dtor = r.copy_ctor = Special::Implicit;
             return any;
         }},
        {"lost_template_argument", [](Record& r) { return r.template_args.size() > 1 && (r.template_args.pop_back(), true); }},
        {"lost_record_tags", [](Record& r) { return !r.abi_tags.empty() && (r.abi_tags.clear(), true); }},
    };
    const std::map<std::string, InFunction> in_functions = {
        {"lost_const", [](Function& f) {
             if (!f.type->this_quals) return false;
             const_cast<FunctionType*>(f.type)->this_quals = 0;
             return true;
         }},
        {"lost_scope", [](Function& f) { return f.scope && !f.extern_c && (f.scope = nullptr, true); }},
        {"lost_extern_c", [](Function& f) { return f.extern_c && (f.extern_c = false, true); }},
        {"lost_access", [](Function& f) { return f.access != Access::Public && (f.access = Access::Public, true); }},
    };
    typedef std::function<bool(Declaration&)> InDeclaration;
    const std::map<std::string, InDeclaration> in_declarations = {
        {"lost_dll_import", [](Declaration& d) { return d.dll_import && (d.dll_import = false, true); }},
    };
    unsigned made = 0;
    if (in_declarations.count(mistake))
        for (const Declaration& d : parsed.declarations) made += in_declarations.at(mistake)(const_cast<Declaration&>(d));
    else if (in_records.count(mistake))
        for (Record* r : records) made += in_records.at(mistake)(*r);
    else if (in_functions.count(mistake))
        for (Function* f : functions) made += in_functions.at(mistake)(*f);
    else return false;
    std::cerr << made << " times " << mistake << "\n";
    return true;
}

llvm::json::Object to_json(const Count& c) {
    llvm::json::Object reasons;
    for (const auto& r : c.reasons) reasons[r.first] = r.second;
    llvm::json::Object examples;
    for (const auto& e : c.examples) examples[e.first] = e.second;
    llvm::json::Object missed;
    for (const auto& m : c.missed) missed[m.first] = m.second;
    return llvm::json::Object{{"examples", std::move(examples)}, {"missed", std::move(missed)}, {"known_names", c.known_names}, {"there", c.there}, {"compared", c.compared}, {"equal", c.equal}, {"declined", c.declined}, {"known", c.known}, {"unlinked", c.unlinked}, {"unseen", c.unseen},
                              {"answers", c.answers}, {"reasons", std::move(reasons)}, {"differences", c.differences}};
}

} // namespace

int main(int argc, char** argv) {
    HeaderRequest request;
    std::string mistake, sample, compiler = "clang", version, target = "x86_64-linux-gnu";
    int std_version = 17;
    const std::map<std::string, std::vector<std::string>*> lists = {{"--header", &request.headers}, {"--include", &request.include_paths},
                                                                    {"--cxx-library", &request.cxx_library_paths}, {"--system", &request.system_include_paths},
                                                                    {"--define", &request.defines}, {"--flag", &request.flags}};
    const std::map<std::string, std::string*> texts = {{"--code", &request.code}, {"--mistake", &mistake}, {"--sample", &sample}, {"--target", &target},
                                                       {"--compiler", &compiler}, {"--version", &version}};
    for (int i = 1; i < argc; ++i) {
        const std::string name = argv[i];
        if (name == "--clang-version") return std::cout << CLANG_VERSION_MAJOR << "." << CLANG_VERSION_MINOR << "\n", 0;
        if (name == "--c") {
            request.c = true;
            continue;
        }
        if (++i == argc) return std::cerr << name << " needs a value\n", 2;
        if (lists.count(name)) lists.at(name)->push_back(argv[i]);
        else if (texts.count(name)) *texts.at(name) = argv[i];
        else if (name == "--std") std_version = std::atoi(argv[i]);
        else return std::cerr << "unknown argument " << name << "\n", 2;
    }
    const Result<Target> named = parse_target(target);
    if (!named) return std::cerr << named.error().message << "\n", 2;
    request.target = *named;
    request.target.cxx_std = std_version;
    request.target.compiler = compiler == "msvc" ? Compiler::Msvc : compiler == "gcc" ? Compiler::Gcc : compiler == "appleclang" ? Compiler::AppleClang : Compiler::Clang;
    const size_t dot = version.find('.');
    request.target.compiler_major = std::atoi(version.c_str());
    request.target.compiler_minor = dot == std::string::npos ? 0 : std::atoi(version.c_str() + dot + 1);

    // The other side of this comparison is the Clang in this program, whatever compiler the headers are read for.
    Target ourselves = request.target;
    ourselves.compiler = Compiler::Clang;
    ourselves.compiler_major = CLANG_VERSION_MAJOR;
    ourselves.compiler_minor = CLANG_VERSION_MINOR;
    const Result<Abi> abi = make_abi(ourselves);
    if (!abi) return std::cerr << abi.error().message << "\n", 2;

    const Result<Abi> theirs = make_abi(request.target);
    if (!theirs) return std::cerr << theirs.error().message << "\n", 2;

    Context context;
    llvm::json::Object out;
    bool known = true;
    const Result<Headers> read = read_headers(context, request, [&](const Parsed& parsed) {
        if (!mistake.empty() && !(known = plant(mistake, parsed))) return;
        Comparison c(*abi, parsed);
        c.all();
        out["classes"] = to_json(c.classes);
        out["functions"] = to_json(c.functions);
        out["variables"] = to_json(c.variables);
        if (!sample.empty()) {
            std::error_code failed;
            llvm::raw_fd_ostream file(sample, failed);
            file << llvm::json::Value(Sample(*theirs, parsed).all());
        }
    });
    if (!read) return std::cerr << read.error().message << "\n", 1;
    if (!known) return std::cerr << "no such mistake: " << mistake << "\n", 2;
    llvm::json::Array errors;
    for (const Message& m : read->messages)
        if (m.is_error) errors.push_back(m.text);
    std::map<std::string, unsigned> kinds;
    static const char* const names[] = {"classes", "enumerations", "typedefs", "functions", "variables", "templates", "others"};
    for (const Declaration& d : read->declarations) ++kinds[std::string(names[d.kind]) + (d.model ? "" : ", with a reason")];
    llvm::json::Object read_kinds;
    for (const auto& k : kinds) read_kinds[k.first] = k.second;
    out["errors"] = std::move(errors);
    out["core"] = "Clang " + std::to_string(CLANG_VERSION_MAJOR) + "." + std::to_string(CLANG_VERSION_MINOR) + " for " + target_name(ourselves);
    out["read"] = std::move(read_kinds);
    llvm::outs() << llvm::formatv("{0:2}", llvm::json::Value(std::move(out))) << "\n";
    return 0;
}
