// What the reader made of the headers against what Clang has, kind by kind. The walk through Clang's side is written here once more and
// uses nothing of reader.cpp: a mistake there must not be made here as well.
#include <algorithm>
#include <cstring>
#include <set>
#include <sstream>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Mangle.h>
#include <clang/AST/RecordLayout.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/VTableBuilder.h>
#include <clang/Basic/TargetInfo.h>
#include <clang/Sema/Sema.h>
#include <llvm/ADT/StringExtras.h>

#include "headers/check.hpp"
#include "headers/check_types.hpp"
#include "headers/clang_version.hpp"

namespace linkrule {

namespace {

struct Count {
    unsigned there = 0;    // by a walk of our own through what Clang has
    unsigned compared = 0; // = equal + different
    unsigned equal = 0;
    unsigned declined = 0; // what the reader or the core cannot do
    unsigned left_out = 0; // members of a class of which the reader says that it leaves them out
    unsigned unseen = 0;   // there, but the reader does not mention it
    unsigned answers = 0;  // single numbers and names that were compared
    std::map<std::string, unsigned> reasons;
    std::map<std::string, std::string> examples; // one for each reason
    std::map<std::string, std::vector<std::string>> missed; // by reason, the declined ones that a library can have a symbol for
    std::vector<std::string> differences; // the first ones, all are counted
};

class Comparison {
public:
    Comparison(const Abi& abi, const Parsed& parsed)
        : abi_(abi), parsed_(parsed), ast_(parsed.sema.Context), types_(parsed), mangler_(ast_.createMangleContext()) {}

    // Whether the core says how a function is called: if not, by reason, and those behind the headers by name.
    unsigned called = 0;
    std::map<std::string, unsigned> not_called, not_named; // functions, and classes and enumerations in a name
    std::vector<std::string> called_in_code, not_called_in_code;
    Count classes, functions, variables, typedefs, enumerations, tables; // tables: the virtual ones, one for each class with any

    void all() {
        there_.TraverseDecl(ast_.getTranslationUnitDecl());
        for (size_t i = 0; i < parsed_.declarations.size(); ++i) {
            const Declaration& d = parsed_.declarations[i];
            const clang::Decl* const from = parsed_.from[i];
            if (d.kind == Declaration::Class) {
                const auto* def = clang::cast<clang::RecordDecl>(from)->getDefinition();
                if (!def) continue; // nothing to ask about
                known_.insert(def->getCanonicalDecl());
                if (d.members_left_out && is_made(*def)) closed_.insert(def->getCanonicalDecl());
                const auto* with_tables = clang::dyn_cast<clang::CXXRecordDecl>(def);
                if (with_tables && !with_tables->isDynamicClass()) with_tables = nullptr;
                if (!d.model) {
                    decline(classes, d, d.model.error());
                    if (with_tables) decline(tables, d, d.model.error());
                } else {
                    compare(d, *def);
                    if (with_tables) compare_tables(d, *with_tables);
                }
            } else if (d.kind == Declaration::Function) {
                one(functions, d, from, [&] { compare(d, labelled(*clang::cast<clang::FunctionDecl>(from))); });
            } else if (d.kind == Declaration::Variable) {
                one(variables, d, from, [&] { compare(d, labelled(*clang::cast<clang::VarDecl>(from))); });
            } else if (d.kind == Declaration::Typedef) {
                one(typedefs, d, from, [&] { compare(d, *clang::cast<clang::TypedefNameDecl>(from)); });
            } else if (d.kind == Declaration::Enumeration) {
                one(enumerations, d, from, [&] { compare(d, *clang::cast<clang::EnumDecl>(from)); });
            }
        }
        unseen(classes, there_.classes);
        unseen(functions, there_.functions);
        unseen(variables, there_.variables);
        unseen(typedefs, there_.typedefs);
        unseen(enumerations, there_.enumerations);
        unseen(tables, there_.tables);
    }

private:
    const Abi& abi_;
    const Parsed& parsed_;
    clang::ASTContext& ast_;
    Types types_;
    Context context_;
    std::unique_ptr<clang::MangleContext> mangler_;
    std::set<const clang::Decl*> known_, closed_;

    // By Clang from a template, and not because the headers ask for it: the only classes whose members may be left out.
    static bool is_made(const clang::RecordDecl& def) {
        const auto* c = clang::dyn_cast<clang::CXXRecordDecl>(&def);
        return c && c->getTemplateSpecializationKind() == clang::TSK_ImplicitInstantiation;
    }
    bool is_left_out(const clang::Decl& d) const {
        // By the place in the source: a friend that is only declared in the class belongs to the namespace.
        for (const clang::DeclContext* in = d.getLexicalDeclContext(); in; in = in->getLexicalParent())
            if (in->isRecord() && closed_.count(clang::cast<clang::Decl>(in)->getCanonicalDecl())) return true;
        return false;
    }

    // Everything that Clang has, found by its own visitor and not by the reader's walk.
    struct There : clang::RecursiveASTVisitor<There> {
        std::set<const clang::Decl*> classes, functions, variables, typedefs, enumerations, tables;
        bool shouldVisitTemplateInstantiations() const { return true; }
        bool VisitRecordDecl(clang::RecordDecl* r) {
            if (r->isThisDeclarationADefinition() && !r->isDependentContext() && !r->isImplicit() && !inside(*r)) {
                classes.insert(r->getCanonicalDecl());
                const auto* c = clang::dyn_cast<clang::CXXRecordDecl>(r);
                if (c && c->isDynamicClass()) tables.insert(r->getCanonicalDecl());
            }
            return true;
        }
        bool VisitTypedefNameDecl(clang::TypedefNameDecl* t) {
            const auto* alias = clang::dyn_cast<clang::TypeAliasDecl>(t);
            if (!t->getDeclContext()->isDependentContext() && !t->isImplicit() && !(alias && alias->getDescribedAliasTemplate()) && !inside(*t))
                typedefs.insert(t->getCanonicalDecl());
            return true;
        }
        bool VisitEnumDecl(clang::EnumDecl* e) {
            if (!e->getDeclContext()->isDependentContext() && !e->isImplicit() && !inside(*e)) enumerations.insert(e->getCanonicalDecl());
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
            const clang::SourceManager& source = d.getASTContext().getSourceManager();
            if (source.isWrittenInBuiltinFile(d.getLocation())) return true; // what parse.cpp puts in front
            // `extern void terminate();` in a function belongs to the namespace, but only that function sees it.
            bool seen = false;
            for (const clang::Decl* one : d.redecls()) seen |= !one->getLexicalDeclContext()->isFunctionOrMethod();
            if (!seen) return true;
            for (const clang::DeclContext* c = d.getDeclContext(); c; c = c->getParent()) {
                const auto* around = clang::dyn_cast<clang::CXXRecordDecl>(c);
                if (c->isFunctionOrMethod() || (around && around->isLambda())) return true;
            }
            return false;
        }
    } there_;

    template <class Compare> void one(Count& c, const Declaration& d, const clang::Decl* from, const Compare& compared) {
        known_.insert(from->getCanonicalDecl());
        if (!d.model) decline(c, d, d.model.error(), from);
        else compared();
    }
    void unseen(Count& c, const std::set<const clang::Decl*>& all) {
        c.there = static_cast<unsigned>(all.size());
        for (const clang::Decl* d : all) {
            if (known_.count(d)) continue;
            if (is_left_out(*d)) {
                ++c.left_out;
                continue;
            }
            if (!c.unseen++ || c.unseen < 4) {
                c.differences.push_back("not in the reader's list: " + clang::cast<clang::NamedDecl>(d)->getQualifiedNameAsString());
            }
        }
    }

    // How a library can have the symbol of a function or variable, as not every file that uses it makes its own; else null.
    static const char* in_a_library(const clang::Decl& d) {
        if (d.getMostRecentDecl()->hasAttr<clang::DLLImportAttr>()) return "dllimport";
        if (const auto* f = clang::dyn_cast<clang::FunctionDecl>(&d)) {
            if (f->isDeleted() || f->isDefaulted() || f->isConsteval()) return nullptr;
            if (f->getTemplateSpecializationKind() == clang::TSK_ExplicitInstantiationDeclaration) return "extern template";
            const clang::FunctionDecl* written = f->isTemplateInstantiation() ? f->getTemplateInstantiationPattern(false) : nullptr;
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

    // Who has the symbol, by the words of the source, where the reader asks Clang for the linkage. Only what no other file sees both ask Clang for.
    Symbol who_has(const clang::Decl& d) const {
        const char* const how = in_a_library(d);
        if (!clang::cast<clang::NamedDecl>(d).isExternallyVisible()) return Symbol::InEachFile;
        if (d.isImplicit() && clang::isa<clang::CXXDestructorDecl>(d)) return Symbol::InUsers; // the core makes it, and does not know of dllimport
        if (how && std::string(how) != "a template without a body") {
            const auto* f = clang::dyn_cast<clang::FunctionDecl>(&d);
            const auto* v = clang::dyn_cast<clang::VarDecl>(&d);
            if (f && std::string(how) == "no body" && (f->isPureVirtual() || f->getMostRecentDecl()->isInlined())) return Symbol::InNobody;
            if (f && std::string(how) == "extern template" && f->hasAttr<clang::ExcludeFromExplicitInstantiationAttr>()) return Symbol::InUsers;
            if (v && std::string(how) == "no definition" && v->getTemplateInstantiationPattern()) return Symbol::InNobody;
            return Symbol::InLibrary;
        }
        if (how) return Symbol::InNobody;
        const bool made = d.getASTContext().getLangOpts().CPlusPlus;
        bool in_line = false, outside = false, only_looked_into = false;
        for (const clang::Decl* one : d.redecls()) {
            if (const auto* f = clang::dyn_cast<clang::FunctionDecl>(one)) {
                // Clang's own of a function that it knows, as isalnum: it says nothing to Clang, and GCC takes it for one without `inline`.
                if (!made && f->isImplicit() && (parsed_.target.compiler != Compiler::Gcc || f->getName().starts_with("strlc"))) continue; // strlcpy and strlcat GCC does not know
                if (f->isDeleted() || f->isConsteval()) return Symbol::InNobody;
                in_line |= f->isInlineSpecified() || f->isConstexpr() || (f->isImplicit() && f->isDefaulted()) || (made && f->getLexicalDeclContext()->isRecord() && (f->doesThisDeclarationHaveABody() || f->isDefaulted()));
                outside |= !made && (!f->isInlineSpecified() || f->getStorageClass() == clang::SC_Extern);
                if (f->getTemplateSpecializationKind() == clang::TSK_ImplicitInstantiation) in_line = true;
                if (f->getTemplateSpecializationKind() == clang::TSK_ExplicitInstantiationDefinition && !f->isDefaulted()) return Symbol::InEverybody;
                // In C one that says `inline` without `extern` gives it to this file. A declaration without `inline`, as Apple's <ctype.h> has behind them, changes nothing.
                if (f->hasAttr<clang::GNUInlineAttr>() && !made && f->isInlineSpecified() && f->getStorageClass() != clang::SC_Extern) return Symbol::InEverybody;
                only_looked_into |= f->hasAttr<clang::GNUInlineAttr>();
            } else if (const auto* v = clang::dyn_cast<clang::VarDecl>(one)) {
                if (v->getTemplateSpecializationKind() == clang::TSK_ExplicitInstantiationDefinition && v->getDefinition() && !d.getASTContext().isMSStaticDataMemberInlineDefinition(v)) return Symbol::InEverybody;
                in_line |= v->isInline() || v->getTemplateSpecializationKind() == clang::TSK_ImplicitInstantiation;
                if (v->isStaticDataMember() && !v->getDefinition()) in_line = true;
            }
        }
        if (only_looked_into) return Symbol::InLibrary;
        if (!in_line) return Symbol::InEverybody;
        // C99: an inline function alone is only there to be looked into; with a declaration that is not, this file has it.
        if (!made && clang::isa<clang::FunctionDecl>(d) && !d.getASTContext().getTargetInfo().getCXXABI().isMicrosoft()) return outside ? Symbol::InEverybody : Symbol::InLibrary;
        return Symbol::InUsers;
    }

    static void decline(Count& c, const Declaration& d, const Error& why, const clang::Decl* from = nullptr) {
        ++c.declined;
        if (!c.reasons[general(why.message)]++) c.examples[general(why.message)] = d.name + ": " + why.message;
        if (const char* how = from ? in_a_library(*from) : nullptr) c.missed[general(why.message)].push_back(d.name + " (" + how + ", " + d.file.substr(d.file.find_last_of("/\\") + 1) + ":" + std::to_string(d.line) + ")");
    }

    // The answers about one declaration. It counts once, whatever is wrong with it.
    struct One {
        std::string wrong;
        unsigned answers = 0;
        template <class A, class B> void same(const std::string& what, const A& ours, const B& clangs) {
            ++answers;
            if (ours == clangs || !wrong.empty()) return;
            std::ostringstream s;
            s << what << ": the library says " << ours << ", Clang says " << clangs;
            wrong = s.str();
        }
    };
    static std::string name_of(Access a) { return a == Access::Public ? "public" : a == Access::Protected ? "protected" : "private"; }
    static std::string name_of(clang::AccessSpecifier a) { return a == clang::AS_private ? "private" : a == clang::AS_protected ? "protected" : "public"; }
    // By the declaration that stands in the class itself.
    static clang::AccessSpecifier access_in_class(const clang::TagDecl& d) {
        if (!d.getDeclContext()->isRecord()) return clang::AS_none;
        const auto* made = clang::dyn_cast<clang::ClassTemplateSpecializationDecl>(&d);
        for (const clang::Decl* one : d.getDeclContext()->decls()) {
            const auto* t = clang::dyn_cast<clang::ClassTemplateDecl>(one);
            if (made ? t && t->getCanonicalDecl() == made->getSpecializedTemplate()->getCanonicalDecl() : one->getCanonicalDecl() == d.getCanonicalDecl()) return one->getAccess();
        }
        return clang::AS_none;
    }
    static std::string name_of(Tag t) { return t == Tag::Struct ? "struct" : t == Tag::Class ? "class" : "union"; }

    static void settle(Count& c, const Declaration& d, const One& one) {
        ++c.compared;
        c.answers += one.answers;
        if (one.wrong.empty()) {
            ++c.equal;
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
        One one;
        compare_declared(one, r, def);
        if (d.members_left_out) one.same("made from a template, as its members are left out", true, is_made(def));
        const Result<RecordLayout> ours = record_layout(abi_, r);
        if (!ours && one.wrong.empty()) return decline(classes, d, ours.error());
        if (ours) compare_layout(one, *ours, r, def);
        settle(classes, d, one);
    }

    void compare_declared(One& one, const Record& r, const clang::RecordDecl& def) {
        size_t at = 0;
        for (const clang::FieldDecl* f : def.fields()) {
            if (at == r.fields.size()) break;
            const Field& field = r.fields[at++];
            const std::string what = "field '" + f->getNameAsString() + "', ";
            one.same(what + "name", field.name, f->getNameAsString());
            type(one, what + "type", field.type, f->getType());
            one.same(what + "access", name_of(field.access), name_of(f->getAccess()));
            one.same(what + "bit-field", field.is_bitfield, f->isBitField());
            if (f->isBitField()) one.same(what + "width", field.bit_width, bit_width_of(*f));
            one.same(what + "initializer", field.has_initializer, f->hasInClassInitializer());
        }
        one.same("number of fields", r.fields.size(), static_cast<size_t>(std::distance(def.field_begin(), def.field_end())));
        one.same("struct, class or union", name_of(r.tag), def.isInterface() ? "struct" : std::string(clang::TypeWithKeyword::getTagTypeKindName(def.getTagKind())));
        one.same("final", r.is_final, def.hasAttr<clang::FinalAttr>());
        one.same("access of the class", name_of(r.access), name_of(access_in_class(def)));
        const auto* c = clang::dyn_cast<clang::CXXRecordDecl>(&def);
        if (!c) return;
        one.same("number of bases", r.bases.size(), static_cast<size_t>(c->getNumBases()));
        at = 0;
        for (const clang::CXXBaseSpecifier& b : c->bases()) {
            if (at == r.bases.size()) break;
            const Base& base = r.bases[at];
            const std::string what = "base " + std::to_string(at++) + ", ";
            type(one, what + "class", QualType(context_.record(base.record)), b.getType());
            one.same(what + "virtual", base.is_virtual, b.isVirtual());
            one.same(what + "access", name_of(base.access), name_of(b.getAccessSpecifier()));
        }
        compare_members(one, r, *c);
    }

    void compare_layout(One& one, const RecordLayout& ours, const Record& r, const clang::RecordDecl& def) {
        const clang::ASTRecordLayout& theirs = ast_.getASTRecordLayout(&def);
        one.same("size", ours.size, static_cast<uint64_t>(theirs.getSize().getQuantity()));
        one.same("alignment", ours.align, static_cast<uint64_t>(theirs.getAlignment().getQuantity()));
        for (unsigned i = 0; i < theirs.getFieldCount() && i < ours.field_bit_offsets.size(); ++i)
            one.same("offset of field " + std::to_string(i) + " '" + r.fields[i].name + "' in bits", ours.field_bit_offsets[i], theirs.getFieldOffset(i));
        const auto* c = clang::dyn_cast<clang::CXXRecordDecl>(&def);
        if (!c) return;
        size_t i = 0;
        for (const clang::CXXBaseSpecifier& b : c->bases()) {
            const clang::CXXRecordDecl* const of = b.getType()->getAsCXXRecordDecl();
            const auto at = b.isVirtual() ? theirs.getVBaseClassOffset(of) : theirs.getBaseClassOffset(of);
            if (i < ours.base_offsets.size()) one.same("offset of base " + std::to_string(i), ours.base_offsets[i], static_cast<uint64_t>(at.getQuantity()));
            ++i;
        }
        one.same("number of virtual bases", ours.virtual_bases.size(), static_cast<size_t>(c->getNumVBases()));
        compare_member_pointers(one, r, *c);
        compare_type_name(one, QualType(context_.record(&r)), ast_.getRecordType(c));
        compare_traits(one, r, *c);
    }

    static std::string shape(const Special& s, Access a) {
        static const char* const names[] = {"", "defaulted", "written", "deleted"};
        return s == Special::Implicit ? "" : std::string(names[static_cast<int>(s)]) + ", " + name_of(a);
    }
    // Which special members somebody wrote, how, and who may use them.
    void compare_members(One& one, const Record& r, const clang::CXXRecordDecl& c) {
        std::map<std::string, std::string> wrote;
        std::set<std::string> more, ours_more;
        bool others = false, usable = false, templates = false, words = false, hidden = false;
        bool qualified = false, qualified_template = false, plain = false, default_template = false;
        for (const clang::Decl* d : c.decls()) {
            const auto* t = clang::dyn_cast<clang::FunctionTemplateDecl>(d);
            const auto* m = clang::dyn_cast_or_null<clang::CXXMethodDecl>(t ? t->getTemplatedDecl() : d);
            if (!m || m->isImplicit() || m->getOverloadedOperator() != clang::OO_Equal) continue;
            const bool with = m->isConst() || m->isVolatile();
            if (t) qualified_template |= with;
            else if (!m->isIneligibleOrNotSelected() && (m->isCopyAssignmentOperator() || m->isMoveAssignmentOperator())) (with ? qualified : plain) = true;
        }
        one.same("an assignment that is itself const or volatile", r.has_qualified_assign, qualified || (qualified_template && r.has_qualified_assign));
        clang::SourceLocation usual;
        for (const clang::CXXConstructorDecl* made : c.ctors())
            if (made->isCopyConstructor() && !made->isImplicit() && !made->isIneligibleOrNotSelected() && taken(*made) == "const T&") usual = made->getLocation();
        for (const clang::Decl* d : c.decls()) {
            const auto* t = clang::dyn_cast<clang::FunctionTemplateDecl>(d);
            const auto* made = clang::dyn_cast_or_null<clang::CXXConstructorDecl>(t ? t->getTemplatedDecl() : d);
            if (made && !made->isImplicit() && !made->isIneligibleOrNotSelected()) {
                const std::string word = said_explicit(*made);
                words |= !word.empty() && word != "explicit(false)";
            }
            if (t && made) {
                others = true;
                default_template |= made->getMinRequiredArguments() == 0;
                (made->isDeletedAsWritten() ? templates : usable) = true;
            }
            const auto* m = clang::dyn_cast<clang::CXXMethodDecl>(d);
            if (!m || m->isImplicit() || m->isIneligibleOrNotSelected()) continue;
            if (plain && !made && (m->isConst() || m->isVolatile())) continue; // the others are for an object that is neither
            const std::string how = std::string(m->isDeletedAsWritten() ? "deleted" : m->isExplicitlyDefaulted() && !m->isUserProvided() ? "defaulted" : "written") + ", " + name_of(m->getAccess()) +
                                    (made && made->isCopyOrMoveConstructor() && !said_explicit(*made).empty() && said_explicit(*made) != "explicit(false)" ? ", explicit" : "");
            const bool copies = made ? made->isCopyOrMoveConstructor() : m->isCopyAssignmentOperator() || m->isMoveAssignmentOperator();
            std::string what = clang::isa<clang::CXXDestructorDecl>(m) ? "destructor" : made && made->isDefaultConstructor() ? "default constructor" : "";
            if (copies) {
                const std::string how_taken = taken(*m), name = made ? "constructor" : "assignment";
                if (how_taken == "const T&") what = "copy " + name;
                else if (how_taken == "T&&") what = "move " + name;
                else {
                    const bool before = made && usual.isValid() && made->isCopyConstructor() && ast_.getSourceManager().isBeforeInTranslationUnit(m->getLocation(), usual);
                    more.insert(name + " " + how_taken + ", " + how + (before ? ", before the usual one" : ""));
                }
            }
            hidden |= (copies || !what.empty()) && m->getAccess() != clang::AS_public;
            if (made && !copies && what.empty()) {
                others = true;
                usable |= !m->isDeletedAsWritten();
            }
            if (!what.empty()) wrote[what] = how;
        }
        const std::pair<const char*, std::string> ours[] = {{"destructor", shape(r.dtor, r.dtor_access)}, {"copy assignment", shape(r.copy_assign, r.copy_assign_access)},
            {"move assignment", shape(r.move_assign, r.move_assign_access)}, {"default constructor", shape(r.default_ctor, r.default_ctor_access)},
            {"copy constructor", shape(r.copy_ctor, r.copy_ctor_access) + (r.copy_ctor_explicit ? ", explicit" : "")},
            {"move constructor", shape(r.move_ctor, r.move_ctor_access) + (r.move_ctor_explicit ? ", explicit" : "")}};
        // Whether one of them is the default one, only the real compiler is asked.
        if (default_template && wrote["default constructor"].empty()) wrote["default constructor"] = shape(r.default_ctor, r.default_ctor_access);
        for (const auto& s : ours) one.same(s.first, s.second, wrote[s.first]);
        static const char* const takes[] = {"const T&", "T&", "volatile T&", "const volatile T&", "T", "T&&", "const T&&"};
        for (bool made : {true, false})
            for (const CopyFunction& f : made ? r.more_copy_ctors : r.more_assigns)
                if (!f.is_template) ours_more.insert((made ? "constructor " : "assignment ") + std::string(takes[f.takes]) + ", " + shape(f.written, f.access) + (f.is_explicit ? ", explicit" : "") + (f.before_usual ? ", before the usual one" : ""));
        const auto listed = [](const std::set<std::string>& all) { return all.empty() ? std::string("none") : llvm::join(all, "; "); };
        one.same("other copies and moves", listed(ours_more), listed(more));
        const auto kind = [](bool any, bool written, bool of_templates) { return std::string(!any ? "none" : written ? "written" : of_templates ? "deleted templates" : "deleted"); };
        one.same("other constructors", kind(r.has_other_ctors, r.other_ctors == OtherCtors::Written, r.other_ctors == OtherCtors::DeletedTemplates), kind(others, usable, templates));
        one.same("an explicit constructor", r.has_explicit_ctor, words);
        if (!hidden) return;
        std::set<std::string> friends, theirs;
        for (const Record* f : r.friends) friends.insert(f->name);
        for (const clang::FriendDecl* f : c.friends()) {
            const clang::CXXRecordDecl* of = f->getFriendType() ? f->getFriendType()->getType()->getAsCXXRecordDecl() : nullptr;
            const auto* made = clang::dyn_cast_or_null<clang::ClassTemplateDecl>(f->getFriendDecl());
            if (of) theirs.insert(of->getNameAsString());
            // Of a template all that were ever made, and there may be none.
            if (made && made->spec_begin() == made->spec_end()) friends.erase(made->getNameAsString());
            else if (made && friends.count(made->getNameAsString())) theirs.insert(made->getNameAsString());
        }
        one.same("friends", listed(friends), listed(theirs));
    }
    // What a copy or a move takes, as it is written, with T for the class.
    static std::string taken(const clang::CXXMethodDecl& m) {
        const clang::QualType t = m.getParamDecl(0)->getType();
        const clang::QualType bare = t.getNonReferenceType().getCanonicalType();
        return std::string(bare.isConstQualified() && t->isReferenceType() ? "const " : "") + (bare.isVolatileQualified() && t->isReferenceType() ? "volatile " : "") + "T" +
               (t->isLValueReferenceType() ? "&" : t->isRValueReferenceType() ? "&&" : "");
    }
    static std::string said_explicit(const clang::CXXConstructorDecl& d) {
        const auto s = d.getExplicitSpecifier();
        if (!s.isSpecified()) return "";
        return !s.getExpr() ? "explicit" : s.getKind() == clang::ExplicitSpecKind::ResolvedFalse ? "explicit(false)" : "explicit(...)";
    }

    // How large Clang makes `void (C::*)()`: Microsoft's compiler has four forms.
    void compare_member_pointers(One& one, const Record& r, const clang::CXXRecordDecl& c) {
        const clang::QualType function = ast_.getFunctionType(ast_.VoidTy, {}, clang::FunctionProtoType::ExtProtoInfo(ast_.getDefaultCallingConvention(false, true)));
        const clang::QualType theirs = ast_.getMemberPointerType(function, ast_.getRecordType(&c).getTypePtr());
        if (!parsed_.sema.isCompleteType(c.getLocation(), theirs) || theirs->isIncompleteType()) return;
        FunctionType nothing;
        nothing.result = QualType(context_.scalar(TypeKind::Void));
        const Result<SizeAlign> ours = layout_of(abi_, QualType(context_.member_pointer(&r, QualType(context_.function(nothing)))));
        one.same("size of a pointer to its member functions", ours ? ours->size : 0, static_cast<uint64_t>(ast_.getTypeSizeInChars(theirs).getQuantity()));
    }

    // The name of a class or enumeration as others have it in theirs, by its type info.
    void compare_type_name(One& one, QualType ours, clang::QualType theirs) {
        if (!ast_.getLangOpts().CPlusPlus || !theirs->getAsTagDecl()->hasNameForLinkage()) return;
        SpecialSymbol s;
        s.kind = SpecialKind::TypeInfo;
        s.type = ours;
        const Result<std::string> name = symbol_name(abi_, s);
        if (!name) return void(++not_named[general(name.error().message)]);
        std::string text;
        llvm::raw_string_ostream out(text);
        mangler_->mangleCXXRTTI(theirs, out);
        out.flush();
        one.same("name of its type info", *name, as_symbol(text));
    }

    // They show whether the special members and virtual functions were read right, which the places of fields often do not.
    void compare_traits(One& one, const Record& r, const clang::CXXRecordDecl& c) {
        const Result<RecordTraits> t = record_traits(abi_, r);
        if (!t) return;
        // In a class GCC knows it by its place there, as O::{unnamed type#1}.
        const bool others_see = c.isExternallyVisible() && !(has_no_name_for_gcc(c, parsed_.target) && c.getDeclContext()->getRedeclContext()->isFileContext());
        for (const FunctionKind kind : {FunctionKind::Constructor, FunctionKind::Destructor}) { // the core makes those that nobody wrote
            const Result<const Function*> made = unwritten_structor(abi_, context_, r, kind);
            if (made) one.same("who has a constructor or destructor that nobody wrote", int((*made)->symbol), int(others_see ? Symbol::InUsers : Symbol::InEachFile));
        }
        const clang::QualType type = ast_.getRecordType(&c);
        one.same("polymorphic", t->polymorphic, c.isPolymorphic());
        one.same("abstract", t->abstract, c.isAbstract());
        one.same("empty", t->empty, !c.isUnion() && c.isEmpty()); // as std::is_empty
        one.same("standard layout", t->standard_layout, c.isStandardLayout());
        const bool copyable = type.isTriviallyCopyableType(ast_);
        one.same("trivially copyable", t->trivially_copyable, copyable);
        one.same("trivial destructor", t->dtor.trivial, c.hasTrivialDestructor());
        // Clang does not work it out for an anonymous union, which nothing can pass.
        if (!c.isAnonymousStructOrUnion()) one.same("passed like a C struct", t->trivial_for_calls, c.canPassInRegisters());
    }

    std::string as_symbol(const std::string& s) const {
        if (!s.empty() && s[0] == '\1') return s.substr(1); // exactly this one
        return ast_.getTargetInfo().getUserLabelPrefix() + s;
    }
    std::string mangled(clang::GlobalDecl d) {
        const auto* named = clang::cast<clang::NamedDecl>(d.getDecl());
        std::string s;
        llvm::raw_string_ostream out(s);
        if (mangler_->shouldMangleDeclName(named)) mangler_->mangleName(d, out);
        else out << named->getIdentifier()->getName();
        out.flush();
        return as_symbol(s);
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
        one.same("who has the symbol", int(ours.symbol), int(who_has(f)));
        compare_declared(one, ours, f);
        for (const auto& v : variants) {
            const Result<std::string> name = symbol_name(abi_, ours, v.first);
            if (ours.symbol == Symbol::InEachFile) {
                one.same("a name to link with", bool(name), false);
                continue;
            }
            if (!name && one.wrong.empty()) return decline(functions, d, name.error(), &f);
            if (name) one.same("name", *name, mangled(v.second));
        }
        // Whether the headers give enough for a call. That the calls of this compiler were never checked is another matter.
        Abi any = abi_;
        any.target.accept_unverified = true;
        const Result<CallPlan> call = call_plan(any, ours, StructorVariant::Complete, {});
        if (!call) ++not_called[general(call.error().message)];
        else ++called;
        if (d.file == "code") (call ? called_in_code : not_called_in_code).push_back(call ? d.name : d.name + ": " + call.error().message);
        settle(functions, d, one);
    }

    void compare_declared(One& one, const Function& ours, const clang::FunctionDecl& any) {
        const clang::FunctionDecl& f = *any.getCanonicalDecl();
        const clang::FunctionDecl& last = *f.getMostRecentDecl();
        const auto* m = clang::dyn_cast<clang::CXXMethodDecl>(&f);
        // C can declare `int f();` first and say later what it takes.
        const clang::QualType theirs = f.getType()->getAs<clang::FunctionProtoType>() ? f.getType() : last.getType();
        const std::string wrong = types_.function(*ours.type, *theirs->castAs<clang::FunctionProtoType>(), m && !m->isStatic());
        one.same("type", wrong, std::string());
        const char* const kind = clang::isa<clang::CXXConstructorDecl>(f) ? "constructor" : clang::isa<clang::CXXDestructorDecl>(f) ? "destructor"
                                 : clang::isa<clang::CXXConversionDecl>(f) ? "conversion" : f.getLiteralIdentifier() ? "literal"
                                 : !m ? "function" : m->isStatic() ? "static member" : "member";
        static const char* const kinds[] = {"function", "member", "static member", "constructor", "destructor", "conversion", "literal"};
        one.same("kind", std::string(kinds[static_cast<int>(ours.kind)]), std::string(kind));
        one.same("access", name_of(ours.access), name_of(f.getAccess()));
        one.same("virtual", ours.is_virtual, m && m->isVirtual());
        one.same("pure", ours.is_pure, m && m->isPureVirtual());
        one.same("final", ours.is_final, m && m->hasAttr<clang::FinalAttr>());
        one.same("deleted", ours.is_deleted, f.isDeleted());
        one.same("inline", ours.is_inline, last.isInlined());
        const clang::NamedDecl* const named = f.getPrimaryTemplate() ? static_cast<const clang::NamedDecl*>(f.getPrimaryTemplate()) : &f;
        bool only_friends = !m;
        for (const clang::Decl* d : named->redecls()) only_friends = only_friends && d->getFriendObjectKind() != clang::Decl::FOK_None;
        one.same("only as a friend", ours.friend_of != nullptr, only_friends);
        one.same("extern \"C\"", ours.extern_c, !ast_.getLangOpts().CPlusPlus || f.isExternC());
        one.same("a specialization", ours.is_template, f.getPrimaryTemplate() != nullptr);
        if (ast_.getLangOpts().CPlusPlus) compare_namespaces(one, ours.scope, f);
        one.same("deduced result", ours.deduced_result, f.getDeclaredReturnType()->getContainedDeducedType() != nullptr);
    }

    // Which namespaces around it are inline: no symbol depends on it.
    static void compare_namespaces(One& one, const Scope* ours, const clang::Decl& d) {
        std::string mine, clangs;
        for (; ours; ours = ours->parent)
            if (ours->kind == ScopeKind::InlineNamespace) mine += ours->name + " ";
        for (const clang::DeclContext* dc = d.getDeclContext(); dc; dc = dc->getParent())
            if (const auto* n = clang::dyn_cast<clang::NamespaceDecl>(dc))
                if (n->isInline()) clangs += n->getName().str() + " ";
        one.same("inline namespaces around it", mine, clangs);
    }

    // What the type is, and how large the core makes it.
    void type(One& one, const std::string& what, QualType ours, clang::QualType theirs) {
        one.same(what, types_.differs(ours, theirs), std::string());
        if (!one.wrong.empty() || theirs->isIncompleteType() || theirs->isFunctionType() || theirs->isVoidType() || theirs->isReferenceType()) return;
        const Result<SizeAlign> size = layout_of(abi_, ours);
        if (size) one.same(what + ", its size", size->size, static_cast<uint64_t>(ast_.getTypeSizeInChars(theirs).getQuantity()));
    }

    void compare(const Declaration& d, const clang::TypedefNameDecl& t) {
        One one;
        type(one, "type", d.model->type, t.getUnderlyingType());
        settle(typedefs, d, one);
    }

    void compare(const Declaration& d, const clang::EnumDecl& any) {
        const clang::EnumDecl& e = any.getDefinition() ? *any.getDefinition() : any;
        const Enum& ours = *d.model->enumeration;
        One one;
        type(one, "type", d.model->type, ast_.getEnumType(&e));
        // Clang picks another type by the values in a template, unlike cl, which is asked about it itself.
        const bool ints = parsed_.target.compiler == Compiler::Msvc && !e.getIntegerTypeSourceInfo();
        type(one, "underlying type", ours.underlying, ints ? ast_.IntTy : e.getIntegerType());
        one.same("scoped", ours.scoped, e.isScoped());
        one.same("access of the enumeration", name_of(ours.access), name_of(access_in_class(e)));
        size_t at = 0;
        for (const clang::EnumConstantDecl* c : e.enumerators()) {
            const bool there = at < d.constants.size() && d.constants[at].name == c->getName();
            const int64_t value = there ? int64_t(d.constants[at].value) : 0;
            one.same(c->getNameAsString(), there ? c->getInitVal().isSigned() ? std::to_string(value) : std::to_string(uint64_t(value)) : "nothing", llvm::toString(c->getInitVal(), 10));
            ++at;
        }
        one.same("how many enumerators", d.constants.size(), at);
        compare_type_name(one, d.model->type, ast_.getEnumType(&e));
        settle(enumerations, d, one);
    }

    // ---- Virtual tables ---------------------------------------------------------------------------------------------------------

    // One line for each entry, as both sides write it.
    std::string line(const VtableEntry& e) const {
        switch (e.kind) {
        case VtableEntry::VcallOffset: return "vcall offset " + std::to_string(e.value);
        case VtableEntry::VbaseOffset: return "offset of a virtual base " + std::to_string(e.value);
        case VtableEntry::OffsetToTop: return "offset to top " + std::to_string(e.value);
        case VtableEntry::TypeInfo: return "type info";
        case VtableEntry::Pure: return "pure " + plain_name(e);
        case VtableEntry::Deleted: return "deleted " + plain_name(e);
        case VtableEntry::Zero: return "nothing";
        case VtableEntry::Function: break;
        }
        const Result<std::string> name = symbol_name(abi_, e);
        if (!name && e.function->symbol == Symbol::InEachFile) return "in each file " + e.function->name;
        return (name ? *name : "no name: " + name.error().message) + has_it(e.function->symbol);
    }
    static std::string has_it(Symbol s) { return ", who has it: " + std::to_string(int(s)); }
    std::string plain_name(const VtableEntry& e) const {
        // The entry of a pure destructor does not hold a destructor, so there is none to name but the class's.
        const Result<std::string> name = symbol_name(abi_, *e.function, StructorVariant::Base);
        if (!name && e.function->symbol == Symbol::InEachFile) return "in each file " + e.function->name;
        return name ? *name : "no name: " + name.error().message;
    }
    std::string line(const clang::VTableComponent& c, const clang::ThunkInfo* thunk) {
        typedef clang::VTableComponent C;
        switch (c.getKind()) {
        case C::CK_VCallOffset: return "vcall offset " + std::to_string(c.getVCallOffset().getQuantity());
        case C::CK_VBaseOffset: return "offset of a virtual base " + std::to_string(c.getVBaseOffset().getQuantity());
        case C::CK_OffsetToTop: return "offset to top " + std::to_string(c.getOffsetToTop().getQuantity());
        case C::CK_RTTI: return "type info";
        case C::CK_UnusedFunctionPointer: return "nothing";
        default: break;
        }
        const clang::GlobalDecl d = c.getGlobalDecl();
        const auto* m = clang::cast<clang::CXXMethodDecl>(d.getDecl());
        const auto* ended = clang::dyn_cast<clang::CXXDestructorDecl>(m);
        const clang::GlobalDecl plain = ended ? clang::GlobalDecl(ended, clang::Dtor_Base) : d;
        const std::string own = m->isExternallyVisible() ? "" : "in each file " + (m->getDeclName().isIdentifier() ? m->getName().str() : "");
        if (m->isPureVirtual()) return "pure " + (own.empty() ? mangled(plain) : own);
        if (m->isDeleted()) return "deleted " + (own.empty() ? mangled(plain) : own);
        if (!own.empty()) return own;
        if (!thunk || thunk->isEmpty()) return mangled(d) + has_it(who_has(*m));
        std::string s;
        llvm::raw_string_ostream out(s);
        mangle_thunk(*mangler_, d, *thunk, out);
        out.flush();
        return as_symbol(s) + has_it(who_has(*m));
    }
    void lines(const clang::VTableLayout& layout, std::vector<std::string>& out) {
        std::map<uint64_t, const clang::ThunkInfo*> thunks;
        for (const auto& t : layout.vtable_thunks()) thunks[t.first] = &t.second;
        uint64_t i = 0;
        for (const clang::VTableComponent& c : layout.vtable_components()) {
            const auto thunk = thunks.find(i++);
            out.push_back(line(c, thunk == thunks.end() ? nullptr : thunk->second));
        }
    }
    static void same_lines(One& one, const std::string& where, const std::vector<std::string>& ours, const std::vector<std::string>& theirs) {
        for (size_t i = 0; i < std::max(ours.size(), theirs.size()); ++i)
            one.same(where + "entry " + std::to_string(i), i < ours.size() ? ours[i] : "no more", i < theirs.size() ? theirs[i] : "no more");
    }

    void compare_tables(const Declaration& d, const clang::CXXRecordDecl& c) {
        const Result<VirtualTables> ours = virtual_tables(abi_, *d.model->record);
        if (!ours) return decline(tables, d, ours.error());
        One one;
        clang::VTableContextBase* const context = ast_.getVTableContext();
        if (auto* itanium = clang::dyn_cast<clang::ItaniumVTableContext>(context)) {
            std::vector<std::string> mine, clangs;
            for (const Vtable& t : ours->vtables)
                for (const VtableEntry& e : t.entries) mine.push_back(line(e));
            lines(itanium->getVTableLayout(&c), clangs);
            same_lines(one, "", mine, clangs);
        } else {
            auto& microsoft = *clang::cast<clang::MicrosoftVTableContext>(context);
            std::map<uint64_t, const clang::VPtrInfo*> theirs; // by where the pointer to it is
            for (const auto& info : microsoft.getVFPtrOffsets(&c)) theirs[info->FullOffsetInMDC.getQuantity()] = info.get();
            one.same("number of tables", ours->vtables.size(), theirs.size());
            for (const Vtable& t : ours->vtables) {
                const auto found = theirs.find(t.vptr_offset);
                const std::string where = "table at " + std::to_string(t.vptr_offset) + ", ";
                one.same(where + "there", true, found != theirs.end());
                if (found == theirs.end()) continue;
                std::vector<std::string> mine, clangs;
                for (const VtableEntry& e : t.entries) mine.push_back(line(e));
                lines(microsoft.getVFTableLayout(&c, found->second->FullOffsetInMDC), clangs);
                same_lines(one, where, mine, clangs);
            }
        }
        settle(tables, d, one);
    }

    void compare(const Declaration& d, const clang::VarDecl& v) {
        One one;
        one.same("dllimport", d.dll_import, v.getMostRecentDecl()->hasAttr<clang::DLLImportAttr>());
        one.same("who has the symbol", int(d.model->variable->symbol), int(who_has(v)));
        type(one, "type", d.model->variable->type, v.getCanonicalDecl()->getType());
        one.same("access", name_of(d.model->variable->access), name_of(v.getAccess()));
        one.same("extern \"C\"", d.model->variable->extern_c, !ast_.getLangOpts().CPlusPlus || v.isExternC());
        const clang::ThreadStorageClassSpecifier thread = v.getTSCSpec();
        const bool declspec = v.hasAttr<clang::ThreadAttr>();
        const auto how = [](bool local, bool plain) { return std::string(!local ? "no" : plain ? "__thread" : "thread_local"); };
        one.same("thread_local", how(d.model->variable->is_thread_local, d.model->variable->no_thread_wrapper),
                 how(declspec || thread != clang::TSCS_unspecified, declspec || thread == clang::TSCS___thread || thread == clang::TSCS__Thread_local));
        const Result<std::string> name = symbol_name(abi_, *d.model->variable);
        const bool has_none = d.model->variable->symbol == Symbol::InEachFile;
        if (has_none) one.same("a name to link with", bool(name), false);
        else if (!name && one.wrong.empty()) return decline(variables, d, name.error(), &v);
        if (name && !has_none) one.same("name", *name, mangled(clang::GlobalDecl(&v)));
        settle(variables, d, one);
    }
};

llvm::json::Object to_json(const Count& c) {
    return llvm::json::Object{{"examples", by_name(c.examples)}, {"missed", by_name(c.missed)}, {"there", c.there}, {"compared", c.compared}, {"equal", c.equal}, {"declined", c.declined}, {"left_out", c.left_out}, {"unseen", c.unseen},
                              {"answers", c.answers}, {"reasons", by_name(c.reasons)}, {"differences", c.differences}};
}

} // namespace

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

llvm::json::Object compare_with_clang(const Abi& abi, const Parsed& parsed) {
    Comparison c(abi, parsed);
    c.all();
    return llvm::json::Object{{"calls", llvm::json::Object{{"answered", c.called}, {"refused", by_name(c.not_called)}, {"in_code", c.called_in_code}, {"refused_in_code", c.not_called_in_code}}}, {"not_named", by_name(c.not_named)},
                              {"classes", to_json(c.classes)}, {"functions", to_json(c.functions)}, {"variables", to_json(c.variables)},
                              {"typedefs", to_json(c.typedefs)}, {"enumerations", to_json(c.enumerations)}, {"tables", to_json(c.tables)}};
}

} // namespace linkrule
