// What Clang understood, said again with model.hpp. Nothing here knows a rule of the binary interface: what matters to one and has no
// place in the model is a reason, never left out.
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclFriend.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Basic/TargetInfo.h>
#include <clang/Lex/Lexer.h>
#include <clang/Sema/Initialization.h>
#include <clang/Sema/Overload.h>
#include <clang/Sema/Sema.h>
#include <clang/Sema/Template.h>

#include "headers/attributes.hpp"
#include "headers/clang_version.hpp"
#include "headers/reader.hpp"

namespace linkrule {

namespace {

Operator operator_of(clang::OverloadedOperatorKind kind) {
    switch (kind) {
    case clang::OO_Array_New: return Operator::NewArray;
    case clang::OO_Array_Delete: return Operator::DeleteArray;
#define SAME(X) case clang::OO_##X: return Operator::X;
    SAME(New) SAME(Delete) SAME(Plus) SAME(Minus) SAME(Star) SAME(Slash) SAME(Percent) SAME(Caret) SAME(Amp) SAME(Pipe) SAME(Tilde)
    SAME(Exclaim) SAME(Equal) SAME(Less) SAME(Greater) SAME(PlusEqual) SAME(MinusEqual) SAME(StarEqual) SAME(SlashEqual)
    SAME(PercentEqual) SAME(CaretEqual) SAME(AmpEqual) SAME(PipeEqual) SAME(LessLess) SAME(GreaterGreater) SAME(LessLessEqual)
    SAME(GreaterGreaterEqual) SAME(EqualEqual) SAME(ExclaimEqual) SAME(LessEqual) SAME(GreaterEqual) SAME(Spaceship) SAME(AmpAmp)
    SAME(PipePipe) SAME(PlusPlus) SAME(MinusMinus) SAME(Comma) SAME(ArrowStar) SAME(Arrow) SAME(Call) SAME(Subscript) SAME(Coawait)
#undef SAME
    default: return Operator::None;
    }
}

Access access_of(clang::AccessSpecifier a) {
    return a == clang::AS_private ? Access::Private : a == clang::AS_protected ? Access::Protected : Access::Public;
}

// In the class around it, where it is declared first. What is made from a template has that of the template.
Access access_of(const clang::TagDecl& d) {
    const auto* const made = clang::dyn_cast<clang::ClassTemplateSpecializationDecl>(&d);
    const clang::Decl* const first = made ? made->getSpecializedTemplate()->getCanonicalDecl() : static_cast<const clang::Decl*>(d.getCanonicalDecl());
    return access_of(first->getAccess());
}

// The definition decides, wherever it is: `class X; struct X {};` is a struct.
Tag tag_of(const clang::TagDecl& any) {
    const clang::TagDecl* d = any.getDefinition();
    if (!d) d = &any;
    return d->isUnion() ? Tag::Union : d->isClass() ? Tag::Class : Tag::Struct;
}

// From this declaration or any other of the same thing.
std::vector<std::string> abi_tags(const clang::Decl& d) {
    std::set<std::string> all;
    for (const clang::Decl* one : d.redecls())
        if (const auto* a = one->getAttr<clang::AbiTagAttr>())
            for (llvm::StringRef tag : a->tags()) all.insert(tag.str());
    return std::vector<std::string>(all.begin(), all.end());
}

const char* const kItsName = "its type depends on how the compiler writes __PRETTY_FUNCTION__ or __FUNCSIG__, and Clang writes another text than cl and GCC";

// Whether a type or a constant comes from what a function reads in __PRETTY_FUNCTION__ and the like. As a mere text in a message it changes neither.
class ReadsItsName : public clang::RecursiveASTVisitor<ReadsItsName> {
    typedef clang::RecursiveASTVisitor<ReadsItsName> Base;

public:
    static bool type_of(const clang::Stmt* s) { return s && ReadsItsName(false).finds(s); }
    static bool constant_of(const clang::Stmt* s) { return s && ReadsItsName(true).finds(s); }
    static bool result_of(const clang::FunctionDecl& f) { return f.getDeclaredReturnType()->getContainedDeducedType() && ReadsItsName(false).finds(body_of(f)); }

    bool VisitPredefinedExpr(clang::PredefinedExpr* e) {
        const auto kind = e->getIdentKind();
        return !(found_ |= constant_ && kind != clang::PredefinedIdentKind::Func);
    }
    bool VisitDeclRefExpr(clang::DeclRefExpr* e) { return uses(e->getDecl()); }
    bool VisitMemberExpr(clang::MemberExpr* e) { return uses(e->getMemberDecl()); }
    bool TraverseVarDecl(clang::VarDecl* d) { return within(d->isConstexpr(), [&] { return Base::TraverseVarDecl(d); }); }
    bool TraverseUnaryExprOrTypeTraitExpr(clang::UnaryExprOrTypeTraitExpr* e) { return within(true, [&] { return Base::TraverseUnaryExprOrTypeTraitExpr(e); }); }
    bool TraverseTemplateArgumentLoc(const clang::TemplateArgumentLoc& a) { return within(true, [&] { return Base::TraverseTemplateArgumentLoc(a); }); }

private:
    bool constant_, found_ = false; // constant_: here every character counts
    std::set<std::pair<const clang::Decl*, bool>> seen_;

    explicit ReadsItsName(bool constant) : constant_(constant) {}
    static const clang::Stmt* body_of(const clang::FunctionDecl& f) {
        if (const clang::Stmt* const body = f.getBody()) return body;
        const clang::FunctionDecl* const written = f.getTemplateInstantiationPattern();
        return written ? written->getBody() : nullptr;
    }
    bool finds(const clang::Stmt* s) {
        TraverseStmt(const_cast<clang::Stmt*>(s));
        return found_;
    }
    template <class Go> bool within(bool constant, Go go) {
        const bool before = constant_;
        constant_ |= constant;
        const bool more = go();
        constant_ = before;
        return more;
    }
    bool uses(const clang::Decl* d) {
        if (!seen_.insert({d, constant_}).second) return true;
        const auto* const f = clang::dyn_cast<clang::FunctionDecl>(d);
        const auto* const v = clang::dyn_cast<clang::VarDecl>(d);
        const clang::Stmt* next = nullptr;
        if (f && (constant_ || f->getDeclaredReturnType()->getContainedDeducedType())) next = body_of(*f);
        if (v && (v->isConstexpr() || constant_)) next = v->getAnyInitializer();
        if (next) TraverseStmt(const_cast<clang::Stmt*>(next));
        return !found_;
    }
};

class Reader {
public:
    Reader(Context& context, const std::vector<Message>& said, Parsed& out)
        : context_(context), said_(said), out_(out), sema_(out.sema), ast_(out.sema.Context) {}

    void all() {
        if (microsoft() && !by_clang()) {
            AnyAligned any;
            any.TraverseDecl(ast_.getTranslationUnitDecl());
            if (any.found) AlignedArguments(*this).TraverseDecl(ast_.getTranslationUnitDecl());
        }
        // What the headers declare first. Saying it can make Clang fill in more templates, which come behind it.
        size_t said = 0;
        for (open_ = true;; open_ = false) {
            walked_.clear();
            visit(ast_.getTranslationUnitDecl());
            if (found_.size() == said) break;
            for (const size_t end = found_.size(); said < end; ++said) add(found_[said].first, *found_[said].second);
        }
        // Some were not filled in yet when their turn came.
        for (size_t i = 0; i < found_.size(); ++i) {
            Declaration& d = out_.declarations[i];
            if (d.kind != Declaration::Class) continue;
            const auto& r = *clang::cast<clang::RecordDecl>(found_[i].second);
            if (d.model && !d.model->record->complete) d.model = class_model(r);
            d.members_left_out = left_closed_.count(r.getDefinition()) != 0;
        }
        add_friends_of_templates();
        if (std::any_of(out_.skipped.begin(), out_.skipped.end(), [](const Skipped& s) { return !s.placed; })) Placed(*this).TraverseDecl(ast_.getTranslationUnitDecl());
    }

private:
    Context& context_;
    const std::vector<Message>& said_; // by Clang, up to now
    Parsed& out_;
    clang::Sema& sema_;
    clang::ASTContext& ast_;

    struct Class {
        Record* record = nullptr;
        std::unique_ptr<Error> unnamed; // its name or a template argument: nothing that mentions it can be said
        std::unique_ptr<Error> unknown; // what is in it: nothing that has it by value can be said
        bool filled = false;
    };
    std::map<const clang::Decl*, Class> classes_;
    std::map<const clang::Decl*, Result<const Enum*>> enums_;
    std::map<const clang::Decl*, Result<const Function*>> functions_;
    std::map<const clang::Decl*, Result<const Variable*>> variables_;
    std::map<const clang::Decl*, const Scope*> namespaces_, function_scopes_;
    std::map<const clang::Type*, const Record*> dependent_; // Box<T> in the signature of a template
    std::vector<std::pair<Record*, const clang::ClassTemplateDecl*>> friend_templates_;
    std::map<const clang::Type*, std::string> aligned_arguments_; // see AlignedArguments: which typedef of it, and where it became one
    std::set<const clang::Decl*> seen_;
    std::set<const clang::Decl*> walked_; // what was looked into this time: a friend can lead back to where it is declared
    std::vector<std::pair<Declaration::Kind, const clang::NamedDecl*>> found_; // everything to say, in order
    // A class that a function takes or returns is filled in, as for a call, and then its members are said, too. What is filled in because of
    // those is only said itself, without its members: see Declaration::members_left_out.
    bool open_ = true;
    std::set<const clang::Decl*> left_closed_; // the definitions
    std::set<const clang::Decl*> named_;       // complete_named() has looked at them
    // No more than so many: in Eigen 400000 functions of classes that came in by the first step return yet another one. None of the
    // libraries in headers/libraries.py comes to that.
    static constexpr size_t kMostLeftClosed = 1000;
    // The template whose signature is being read: its parameters are allowed then.
    bool in_pattern_ = false;

    bool microsoft() const { return ast_.getTargetInfo().getCXXABI().isMicrosoft(); }
    bool cxx() const { return ast_.getLangOpts().CPlusPlus; }
    // Whether the library was made with Clang too. If not, what Clang is known to understand in another way than cl or GCC is a reason.
    bool by_clang() const { return out_.target.compiler == Compiler::Clang || out_.target.compiler == Compiler::AppleClang; }

    // Lets Clang work something out, which may turn out to be a mistake in the headers that nobody had met.
    template <class Ask> Result<bool> asked(const char* what, Ask ask) {
        const size_t before = said_.size();
        ask();
        for (size_t i = before; i < said_.size(); ++i)
            if (said_[i].is_error) return invalid(std::string("Clang finds a mistake when it works out ") + what + ": " + said_[i].text);
        return true;
    }

    // ---- Types --------------------------------------------------------------------------------------------------

    static TypeKind scalar(clang::BuiltinType::Kind kind) {
        switch (kind) {
        case clang::BuiltinType::Void: return TypeKind::Void;
        case clang::BuiltinType::Bool: return TypeKind::Bool;
        case clang::BuiltinType::Char_S:
        case clang::BuiltinType::Char_U: return TypeKind::Char;
        case clang::BuiltinType::SChar: return TypeKind::SChar;
        case clang::BuiltinType::UChar: return TypeKind::UChar;
        case clang::BuiltinType::WChar_S:
        case clang::BuiltinType::WChar_U: return TypeKind::WChar;
        case clang::BuiltinType::Char8: return TypeKind::Char8;
        case clang::BuiltinType::Char16: return TypeKind::Char16;
        case clang::BuiltinType::Char32: return TypeKind::Char32;
        case clang::BuiltinType::Short: return TypeKind::Short;
        case clang::BuiltinType::UShort: return TypeKind::UShort;
        case clang::BuiltinType::Int: return TypeKind::Int;
        case clang::BuiltinType::UInt: return TypeKind::UInt;
        case clang::BuiltinType::Long: return TypeKind::Long;
        case clang::BuiltinType::ULong: return TypeKind::ULong;
        case clang::BuiltinType::LongLong: return TypeKind::LongLong;
        case clang::BuiltinType::ULongLong: return TypeKind::ULongLong;
        case clang::BuiltinType::Int128: return TypeKind::Int128;
        case clang::BuiltinType::UInt128: return TypeKind::UInt128;
        case clang::BuiltinType::Float16: return TypeKind::Float16;
        case clang::BuiltinType::Float: return TypeKind::Float;
        case clang::BuiltinType::Double: return TypeKind::Double;
        case clang::BuiltinType::LongDouble: return TypeKind::LongDouble;
        case clang::BuiltinType::Float128: return TypeKind::Float128;
        case clang::BuiltinType::NullPtr: return TypeKind::NullPtr;
        default: return TypeKind::Record; // none of them
        }
    }

    Error cannot_say(clang::QualType t) const { return unsupported("the model has no type like '" + t.getAsString(ast_.getPrintingPolicy()) + "'"); }

    // What is said for an attribute that attributes.hpp does not list, or that Clang skipped.
    std::optional<Error> unknown_attribute(const clang::Decl& d) const {
        for (const clang::Attr* a : d.attrs())
            if (!is_read(a->getKind()) && !is_harmless(a->getKind())) return unsupported(std::string("the attribute ") + a->getSpelling());
        if (!out_.skipped.empty())
            for (const clang::Decl* one : d.redecls())
                if (const Skipped* s = skipped_on(*one)) return unsupported("the attribute " + s->name + ", which the Clang of the reader does not know");
        return std::nullopt;
    }
    const Skipped* skipped_on(const clang::Decl& d) const {
        const clang::SourceManager& source = ast_.getSourceManager();
        const auto before = [&](clang::SourceLocation a, clang::SourceLocation b) { return source.isBeforeInTranslationUnit(a, b); };
        const clang::SourceLocation at = source.getExpansionLoc(d.getLocation());
        const auto* const tag = clang::dyn_cast<clang::TagDecl>(&d);
        const clang::SourceLocation brace = tag ? source.getExpansionLoc(tag->getBraceRange().getEnd()) : clang::SourceLocation();
        const Skipped* found = nullptr;
        for (Skipped& s : out_.skipped)
            if ((at.isValid() && !before(at, s.first) && (s.last.isInvalid() || !before(s.last, at))) || (brace.isValid() && brace == s.brace))
                s.placed = true, found = &s;
        return found;
    }
    // Finds what those stand on that nobody asked about: templates that are never used, what is static, or what matters to nobody.
    class Placed : public clang::RecursiveASTVisitor<Placed> {
    public:
        explicit Placed(Reader& reader) : reader_(reader) {}
        bool VisitNamedDecl(clang::NamedDecl* d) {
            if (clang::isa<clang::TagDecl, clang::FunctionDecl, clang::VarDecl, clang::FieldDecl, clang::TypedefNameDecl>(d)) reader_.skipped_on(*d);
            const auto* const f = clang::dyn_cast<clang::FunctionDecl>(d);
            if (f && f->doesThisDeclarationHaveABody()) inside(f->getBody()->getSourceRange());
            if (const auto* e = clang::dyn_cast<clang::EnumDecl>(d)) inside(e->getBraceRange()); // on an enumerator
            return true;
        }

    private:
        Reader& reader_;
        void inside(clang::SourceRange r) {
            const clang::SourceManager& source = reader_.ast_.getSourceManager();
            const clang::SourceLocation from = source.getExpansionLoc(r.getBegin()), to = source.getExpansionLoc(r.getEnd());
            for (Skipped& s : reader_.out_.skipped)
                s.placed |= from.isValid() && source.isBeforeInTranslationUnit(from, s.first) && !source.isBeforeInTranslationUnit(to, s.first);
        }
    };
    Error unknown_on(clang::QualType t) const { return unsupported("an attribute of the type '" + t.getAsString(ast_.getPrintingPolicy()) + "'"); }

    // The same type without typedefs and the like around it, and the qualifiers that they had.
    Result<QualType> qualifiers(clang::QualType& t) const {
        unsigned quals = 0;
        for (;;) {
            const clang::Qualifiers q = t.getQualifiers();
            if (q.hasAddressSpace() || q.hasUnaligned() || q.hasObjCLifetime() || q.hasObjCGCAttr()) return cannot_say(t);
            quals |= (q.hasConst() ? QualConst : 0) | (q.hasVolatile() ? QualVolatile : 0) | (q.hasRestrict() ? QualRestrict : 0);
            if (const auto* d = by_clang() ? nullptr : clang::dyn_cast<clang::DecltypeType>(t.getTypePtr()))
                if (ReadsItsName::type_of(d->getUnderlyingExpr())) return unsupported(kItsName);
            if (const auto* a = clang::dyn_cast<clang::AttributedType>(t.getTypePtr()))
                if (!is_read(a->getAttrKind()) && !is_harmless(a->getAttrKind())) return unknown_on(t);
            if (const auto* named = clang::dyn_cast<clang::TypedefType>(t.getTypePtr()))
                if (const auto why = unknown_attribute(*named->getDecl())) return *why;
            const clang::QualType bare(t.getTypePtr(), 0), next = bare.getSingleStepDesugaredType(ast_);
            t = next;
            if (next == bare) return QualType(nullptr, quals);
        }
    }

    template <class Make> Result<QualType> around(clang::QualType element, unsigned quals, Make make) {
        const Result<QualType> inner = type(element);
        if (!inner) return inner;
        return QualType(make(*inner), quals);
    }

    Result<QualType> type(clang::QualType t) {
        const clang::QualType whole = t;
        const Result<QualType> found = qualifiers(t);
        if (!found) return found;
        const unsigned quals = found->quals;
        const clang::Type* const bare = t.getTypePtr();
        if (const auto* b = clang::dyn_cast<clang::BuiltinType>(bare)) {
            const TypeKind kind = scalar(b->getKind());
            return kind == TypeKind::Record ? Result<QualType>(cannot_say(whole)) : QualType(context_.scalar(kind), quals);
        }
        // void_t<typename T::x>* is void*, but Clang writes it into a name as another type each time, and GCC as void*.
        if (in_pattern_ && out_.target.compiler != Compiler::Msvc && whole->isInstantiationDependentType() && !whole->isDependentType()) return cannot_say(whole);
        if (const auto* p = clang::dyn_cast<clang::PointerType>(bare))
            return around(p->getPointeeType(), quals, [&](QualType e) { return context_.pointer(e); });
        if (const auto* p = clang::dyn_cast<clang::LValueReferenceType>(bare))
            return around(p->getPointeeType(), quals, [&](QualType e) { return context_.lvalue_ref(e); });
        if (const auto* p = clang::dyn_cast<clang::RValueReferenceType>(bare))
            return around(p->getPointeeType(), quals, [&](QualType e) { return context_.rvalue_ref(e); });
        if (const auto* a = clang::dyn_cast<clang::ConstantArrayType>(bare))
            return around(a->getElementType(), quals, [&](QualType e) { return context_.array(e, a->getSize().getZExtValue()); });
        if (const auto* a = clang::dyn_cast<clang::IncompleteArrayType>(bare))
            return around(a->getElementType(), quals, [&](QualType e) { return context_.unsized_array(e); });
        if (const auto* c = clang::dyn_cast<clang::ComplexType>(bare))
            return around(c->getElementType(), quals, [&](QualType e) { return context_.complex(e); });
        if (const auto* a = by_clang() ? clang::dyn_cast<clang::AtomicType>(bare) : nullptr) // what libc++ makes std::atomic of
            return around(a->getValueType(), quals, [&](QualType e) { return context_.atomic(e); });
        if (const auto* v = clang::dyn_cast<clang::VectorType>(bare)) {
            // NEON's have names of their own, and those of bool a bit for each.
            if (v->getVectorKind() != clang::VectorKind::Generic || v->isExtVectorBoolType()) return cannot_say(whole);
            // __m64 is this in Clang's own header, and two int in GCC's, which is in the names of functions.
            const bool m64 = v->getNumElements() == 1 && v->getElementType()->isSpecificBuiltinType(clang::BuiltinType::LongLong);
            if (m64 && out_.target.compiler == Compiler::Gcc) return cannot_say(whole);
            return around(v->getElementType(), quals, [&](QualType e) { return context_.vector(e, v->getNumElements()); });
        }
        if (const auto* f = clang::dyn_cast<clang::FunctionProtoType>(bare)) {
            if (f->getExceptionSpecType() == clang::EST_DependentNoexcept) return cannot_say(whole);
            const Result<FunctionType> s = signature(*f, false);
            if (!s) return s.error();
            return QualType(context_.function(*s), quals);
        }
        if (const auto* m = clang::dyn_cast<clang::MemberPointerType>(bare)) {
            const clang::CXXRecordDecl* const of = m->isDependentType() ? nullptr : m->getMostRecentCXXRecordDecl();
            if (!of) return cannot_say(whole);
            const Class& c = class_of(*of);
            if (c.unnamed) return *c.unnamed;
            if (forced_member_pointers(*of)) return unsupported("a pointer to a member whose form a pragma or keyword chose");
            const auto make = [&](QualType e) { return context_.member_pointer(c.record, e); };
            const auto* f = m->getPointeeType()->getAs<clang::FunctionProtoType>();
            if (!f) return around(m->getPointeeType(), quals, make);
            if (f->getExceptionSpecType() == clang::EST_DependentNoexcept) return cannot_say(whole);
            const Result<FunctionType> s = signature(*f, true);
            if (!s) return s.error();
            return QualType(make(context_.function(*s)), quals);
        }
        if (const auto* r = clang::dyn_cast<clang::RecordType>(bare)) {
            const Class& c = class_of(*r->getDecl());
            if (c.unnamed) return *c.unnamed;
            return QualType(context_.record(c.record), quals);
        }
        if (const auto* e = clang::dyn_cast<clang::EnumType>(bare)) {
            const Result<const Enum*> known = enum_of(*e->getDecl());
            if (!known) return known.error();
            return QualType(context_.enumeration(*known), quals);
        }
        if (in_pattern_) return pattern_type(whole, bare, quals);
        return cannot_say(whole);
    }

    // What only the signature of a function template has, or a deduced result.
    Result<QualType> pattern_type(clang::QualType whole, const clang::Type* bare, unsigned quals) {
        if (const auto* p = clang::dyn_cast<clang::TemplateTypeParmType>(bare)) {
            if (p->getDepth()) return cannot_say(whole);
            return QualType(context_.template_param(p->getIndex()), quals);
        }
        if (const auto* p = clang::dyn_cast<clang::PackExpansionType>(bare))
            return around(p->getPattern(), quals, [&](QualType e) { return context_.pack_expansion(e); });
        if (const auto* a = clang::dyn_cast<clang::AutoType>(bare)) {
            if (a->isConstrained() || a->isGNUAutoType()) return cannot_say(whole);
            return QualType(context_.scalar(a->isDecltypeAuto() ? TypeKind::DecltypeAuto : TypeKind::Auto), quals);
        }
        clang::QualType same(bare, 0);
        if (const auto* i = clang::dyn_cast<clang::InjectedClassNameType>(bare)) same = i->getInjectedSpecializationType();
        const auto* s = clang::dyn_cast<clang::TemplateSpecializationType>(ast_.getCanonicalType(same).getTypePtr());
        const auto* made = s ? clang::dyn_cast_or_null<clang::ClassTemplateDecl>(s->getTemplateName().getAsTemplateDecl()) : nullptr;
        if (!made) return cannot_say(whole);
        const auto known = dependent_.find(s);
        if (known != dependent_.end()) return QualType(context_.record(known->second), quals);
        const clang::CXXRecordDecl& d = *made->getTemplatedDecl();
        const Result<const Scope*> scope = scope_of(*made->getDeclContext(), d);
        if (!scope) return scope.error();
        const Result<std::vector<TemplateArg>> args = arguments(s->template_arguments(), *made->getTemplateParameters());
        if (!args) return args.error();
        Record* const r = context_.new_record();
        r->name = made->getName().str();
        r->scope = *scope;
        r->tag = tag_of(d);
        r->abi_tags = abi_tags(d);
        r->is_template = true;
        r->template_args = *args;
        dependent_[s] = r;
        return QualType(context_.record(r), quals);
    }

    Result<CallConv> convention(const clang::FunctionProtoType& f, bool member) const {
        const clang::CallingConv c = f.getCallConv();
        if (c == ast_.getDefaultCallingConvention(f.isVariadic(), member)) return CallConv::Default;
        switch (c) {
        case clang::CC_C: return CallConv::Cdecl;
        case clang::CC_X86StdCall: return CallConv::Stdcall;
        case clang::CC_X86FastCall: return CallConv::Fastcall;
        case clang::CC_X86ThisCall: return CallConv::Thiscall;
        case clang::CC_X86VectorCall: return CallConv::Vectorcall;
        case clang::CC_X86_64SysV: return CallConv::SysV64;
        case clang::CC_Win64: return CallConv::Win64;
        default: return unsupported("the calling convention " + clang::FunctionType::getNameForCallConv(c).str());
        }
    }

    // `returns`: for the signature of a function itself; without it, f is a type somewhere inside of another.
    Result<FunctionType> signature(const clang::FunctionProtoType& f, bool member, const clang::QualType* returns = nullptr) {
        FunctionType out;
        const Result<CallConv> conv = convention(f, member);
        if (!conv) return conv.error();
        out.conv = *conv;
        if (f.getHasRegParm()) return unsupported("a function with regparm");
        const clang::FunctionType::ExtInfo more = f.getExtInfo();
        if (more.getProducesResult() || more.getCmseNSCall() || more.getNoCallerSavedRegs() || f.getAArch64SMEAttributes()) return unsupported("a function type with an attribute that the model does not have");
        if (f.hasExtParameterInfos())
            for (const auto& info : f.getExtParameterInfos()) {
                if (info.withIsNoEscape(false) != clang::FunctionProtoType::ExtParameterInfo())
                    return unsupported("a parameter with an attribute that changes how it is passed, such as pass_object_size");
                // It passes nothing differently, but Clang writes it into names, though not for the parameters of the function that is named.
                // GCC does not know the attribute.
                if (info.isNoEscape() && !returns && cxx() && !microsoft()) return unsupported("a function type with a noescape parameter inside of another type");
            }
        const Result<QualType> result = type(returns ? *returns : f.getReturnType());
        if (!result) return result.error();
        out.result = *result;
        for (clang::QualType p : f.param_types()) {
            const Result<QualType> param = type(p);
            if (!param) return param.error();
            out.params.push_back(*param);
            const auto* decayed = p->getAs<clang::DecayedType>();
            if (decayed && decayed->getOriginalType()->isArrayType()) out.params.back().quals |= QualConst;
        }
        out.variadic = f.isVariadic();
        const clang::ExceptionSpecificationType spec = f.getExceptionSpecType();
        // Where that of a template itself depends on its parameters, no name has it.
        out.is_noexcept = spec != clang::EST_NoThrow && !clang::isUnresolvedExceptionSpec(spec) && spec != clang::EST_DependentNoexcept && f.isNothrow();
        const clang::Qualifiers q = f.getMethodQuals();
        if (q.hasAddressSpace() || q.hasUnaligned()) return unsupported("a member function with a qualifier that the model does not have");
        out.this_quals = (q.hasConst() ? QualConst : 0) | (q.hasVolatile() ? QualVolatile : 0) | (q.hasRestrict() ? QualRestrict : 0);
        out.ref_qual = f.getRefQualifier() == clang::RQ_LValue ? RefQual::LValue : f.getRefQualifier() == clang::RQ_RValue ? RefQual::RValue : RefQual::None;
        return out;
    }

    // ---- Scopes, classes and enumerations -------------------------------------------------------------------------

    // Where `of` is declared.
    Result<const Scope*> scope_of(const clang::DeclContext& declared_in, const clang::Decl& of) {
        const clang::DeclContext* const dc = declared_in.getRedeclContext();
        if (!cxx() || dc->isTranslationUnit()) return static_cast<const Scope*>(nullptr);
        if (const auto* n = clang::dyn_cast<clang::NamespaceDecl>(dc)) {
            const Scope*& slot = namespaces_[n->getCanonicalDecl()];
            if (slot) return slot;
            const Result<const Scope*> parent = scope_of(*n->getDeclContext(), *n);
            if (!parent) return parent;
            Scope* const s = context_.new_scope();
            s->kind = n->isInline() ? ScopeKind::InlineNamespace : ScopeKind::Namespace;
            s->parent = *parent;
            s->name = n->getName().str();
            s->abi_tags = abi_tags(*n);
            return namespaces_[n->getCanonicalDecl()] = s;
        }
        if (const auto* r = clang::dyn_cast<clang::RecordDecl>(dc)) {
            const Class& c = class_of(*r);
            if (c.unnamed) return *c.unnamed;
            return context_.scope_of(c.record);
        }
        if (const auto* f = clang::dyn_cast<clang::FunctionDecl>(dc)) {
            const auto* named = clang::dyn_cast<clang::NamedDecl>(&of);
            if (!is_outermost(*f, of) || !named || ast_.getManglingNumber(named) > 1)
                return unsupported("something in a block inside of a function, or not the first of its name there");
            const Result<const Function*> function = function_of(*f);
            if (!function) return function.error();
            const Scope*& slot = function_scopes_[f->getCanonicalDecl()];
            if (!slot) {
                Scope* const s = context_.new_scope();
                s->kind = ScopeKind::Function;
                s->parent = (*function)->scope;
                s->function = *function;
                slot = s;
            }
            return slot;
        }
        return unsupported("something declared inside of a " + std::string(dc->getDeclKindName()));
    }

    static bool is_outermost(const clang::FunctionDecl& f, const clang::Decl& of) {
        const auto* body = clang::dyn_cast_or_null<clang::CompoundStmt>(f.getBody());
        if (!body) return false;
        for (const clang::Stmt* s : body->body())
            if (const auto* ds = clang::dyn_cast<clang::DeclStmt>(s))
                for (const clang::Decl* d : ds->decls())
                    if (d->getCanonicalDecl() == of.getCanonicalDecl()) return true;
        return false;
    }

    // `typedef struct {...} X;` gives the class this name for linking, too.
    // `using X = struct {...};` does so for Clang and cl. For GCC it has no name then, and nothing that has it in its own can be linked with.
    std::string name_of(const clang::TagDecl& d) const {
        const clang::TypedefNameDecl* const t = d.getTypedefNameForAnonDecl();
        if (t && cxx() && out_.target.compiler == Compiler::Gcc && clang::isa<clang::TypeAliasDecl>(t)) return "";
        return t ? t->getName().str() : d.getName().str();
    }

    // Then Clang takes the word of the first declaration for what is not made yet, and cl that of the definition it would be made from.
    static bool of_both_tags(const clang::ClassTemplateDecl& t) {
        const clang::CXXRecordDecl& first = *t.getTemplatedDecl();
        for (const clang::TagDecl* one : first.redecls())
            if (one->getTagKind() != first.getTagKind()) return true;
        llvm::SmallVector<clang::ClassTemplatePartialSpecializationDecl*, 4> parts;
        const_cast<clang::ClassTemplateDecl&>(t).getPartialSpecializations(parts);
        for (const clang::TagDecl* one : parts)
            if (one->getTagKind() != first.getTagKind()) return true;
        return false;
    }

    static bool stands_for_gcc_type(const clang::Decl& d) {
        const auto* a = d.getAttr<clang::AnnotateAttr>();
        return a && a->getAnnotation() == kOnlyGccHasIt;
    }

    Class& class_of(const clang::RecordDecl& d) {
        const auto place = classes_.emplace(d.getCanonicalDecl(), Class());
        Class& c = place.first->second; // stays where it is, whatever comes to the map
        if (!place.second) return c;
        const auto* const made = clang::dyn_cast<clang::ClassTemplateSpecializationDecl>(&d);
        const bool both = made && microsoft() && !by_clang() && of_both_tags(*made->getSpecializedTemplate());
        // Making it settles which.
        if (both && !d.getDefinition()) asked("the class", [&] { sema_.isCompleteType(d.getLocation(), ast_.getRecordType(&d)); });
        c.record = context_.new_record();
        c.record->tag = tag_of(d);
        c.record->name = name_of(d);
        c.record->access = access_of(d);
        c.record->abi_tags = abi_tags(d);
        const auto cannot = [&](const Error& e) { c.unnamed.reset(new Error(e)); };
        if (stands_for_gcc_type(d)) {
            cannot(unsupported("the model has no type like '" + name_of(d) + "'"));
            return c;
        }
        const Result<const Scope*> scope = scope_of(*d.getDeclContext(), d);
        if (!scope) {
            cannot(scope.error());
            return c;
        }
        c.record->scope = *scope;
        if (d.hasAttr<clang::InternalLinkageAttr>()) { // which is in the names of its members and tables, and of what has it as an argument
            cannot(unsupported("a class with internal_linkage"));
            return c;
        }
        if (made) {
            if (both && !d.getDefinition()) cannot(unsupported("a class of a template that is never defined, once declared as class and once as struct"));
            c.record->is_template = true;
            const Result<std::vector<TemplateArg>> args = arguments(made->getTemplateArgs().asArray(), *made->getSpecializedTemplate()->getTemplateParameters());
            if (args) c.record->template_args = *args;
            else cannot(args.error());
        }
        return c;
    }

    Result<const Enum*> enum_of(const clang::EnumDecl& d) {
        const auto known = enums_.find(d.getCanonicalDecl());
        if (known != enums_.end()) return known->second;
        const auto answer = [&](const Result<const Enum*>& r) { return enums_.emplace(d.getCanonicalDecl(), r).first->second; };
        const clang::EnumDecl& def = d.getDefinition() ? *d.getDefinition() : d;
        if (def.getIntegerType().isNull()) return answer(invalid("the enumeration '" + name_of(d) + "' is not defined"));
        if (def.getMaxAlignment()) return answer(unsupported("an enumeration with an alignment of its own"));
        if (const auto why = unknown_attribute(def)) return answer(*why);
        const Result<const Scope*> scope = scope_of(*d.getDeclContext(), d);
        if (!scope) return answer(scope.error());
        // Nothing written: always int for cl, also in a template, where Clang picks the type by the values.
        const bool ints = out_.target.compiler == Compiler::Msvc && !def.getIntegerTypeSourceInfo();
        const Result<QualType> underlying = type(ints ? ast_.IntTy : def.getIntegerType());
        if (!underlying) return answer(underlying.error());
        Enum* const e = context_.new_enum();
        e->name = name_of(d);
        e->scope = *scope;
        e->access = access_of(d);
        e->scoped = d.isScoped();
        e->underlying = QualType(underlying->type);
        e->abi_tags = abi_tags(d);
        return answer(static_cast<const Enum*>(e));
    }

    // ---- Template arguments -----------------------------------------------------------------------------------------

    Result<std::vector<TemplateArg>> arguments(llvm::ArrayRef<clang::TemplateArgument> args, const clang::TemplateParameterList& params) {
        std::vector<TemplateArg> out;
        for (size_t i = 0; i < args.size(); ++i) {
            const clang::NamedDecl* const param = params.size() ? params.getParam(static_cast<unsigned>(std::min<size_t>(i, params.size() - 1))) : nullptr;
            Result<TemplateArg> a = argument(args[i], param);
            if (a && a->kind == TemplateArg::Pack && a->pack.empty() && !a->type.type) a = typed_pack(*a, *clang::cast<clang::NamedDecl>(param), args);
            if (!a) return a.error();
            out.push_back(*a);
        }
        return out;
    }

    // What the model is told of an empty pack: whether its parameter is another than `class...` or `int...`, and the type of its values if
    // that is another argument, as in integer_sequence<int>.
    Result<TemplateArg> typed_pack(TemplateArg pack, const clang::NamedDecl& param, llvm::ArrayRef<clang::TemplateArgument> args) {
        const auto* value = clang::dyn_cast<clang::NonTypeTemplateParmDecl>(&param);
        if (!value) { // of types or templates
            const auto* types = clang::dyn_cast<clang::TemplateTypeParmDecl>(&param);
            pack.unlike_param = !types || types->hasTypeConstraint();
            return pack;
        }
        const clang::QualType t = pattern(value->getType());
        declared_type(pack, *value);
        if (pack.deduced_type) return pack;
        clang::MultiLevelTemplateArgumentList all;
        all.addOuterTemplateArguments(args);
        clang::QualType real;
        const Result<bool> fine = asked("a template argument", [&] { real = sema_.SubstType(t, all, param.getLocation(), param.getDeclName()); });
        if (!fine) return fine.error();
        if (real.isNull()) return unsupported("an empty pack of values of a type that depends on others");
        return with_type(pack, real);
    }

    static clang::QualType pattern(clang::QualType t) { // of a pack, else the type itself
        const auto* expansion = t->getAs<clang::PackExpansionType>();
        return expansion ? expansion->getPattern() : t;
    }

    // What the type of a value's parameter is, as it is declared, and not as this argument makes it.
    static void declared_type(TemplateArg& a, const clang::NonTypeTemplateParmDecl& param) {
        const clang::QualType t = pattern(param.getType());
        a.deduced_type = t->getContainedDeducedType();
        const auto* const plain = clang::dyn_cast<clang::AutoType>(t.getTypePtr());
        a.unlike_param = a.deduced_type ? !plain || plain->isDecltypeAuto() || plain->isConstrained() : t->isInstantiationDependentType();
    }

    Result<TemplateArg> with_type(TemplateArg a, clang::QualType t) {
        const Result<QualType> known = type(t);
        if (!known) return known.error();
        a.type = *known;
        return a;
    }

    Result<TemplateArg> argument(const clang::TemplateArgument& a, const clang::NamedDecl* param) {
        TemplateArg out;
        const auto* value = clang::dyn_cast_or_null<clang::NonTypeTemplateParmDecl>(param);
        if (value) declared_type(out, *value);
        switch (a.getKind()) {
        case clang::TemplateArgument::Type:
            if (const auto* p = clang::dyn_cast_or_null<clang::TemplateTypeParmDecl>(param)) out.unlike_param = p->hasTypeConstraint();
            return with_type(out, a.getAsType());
        case clang::TemplateArgument::Integral: {
            const llvm::APSInt n = a.getAsIntegral();
            if (n.isUnsigned() ? n.getActiveBits() > 64 : n.getSignificantBits() > 64) return unsupported("a template argument of more than 64 bits");
            out.kind = TemplateArg::Integral;
            out.value = n.isUnsigned() ? static_cast<int64_t>(n.getZExtValue()) : n.getSExtValue();
            return with_type(out, a.getIntegralType());
        }
        case clang::TemplateArgument::NullPtr:
            out.kind = TemplateArg::NullPointer;
            return with_type(out, a.getNullPtrType());
        case clang::TemplateArgument::Declaration: {
            const clang::ValueDecl& d = *a.getAsDecl();
            if (const auto* f = clang::dyn_cast<clang::FunctionDecl>(&d)) {
                const Result<const Function*> known = function_of(*f);
                if (!known) return known.error();
                out.kind = TemplateArg::FunctionAddress;
                out.function = *known;
            } else if (clang::isa<clang::VarDecl>(d) || clang::isa<clang::FieldDecl>(d)) {
                const Result<const Variable*> known = variable_of(d);
                if (!known) return known.error();
                out.kind = TemplateArg::VariableAddress;
                out.variable = *known;
            } else {
                return unsupported("a template argument that is the value of a class");
            }
            return with_type(out, a.getParamTypeForDecl());
        }
        case clang::TemplateArgument::Template: {
            const clang::TemplateDecl* const t = a.getAsTemplate().getAsTemplateDecl();
            const auto* made = clang::dyn_cast_or_null<clang::ClassTemplateDecl>(t);
            if (!made) return unsupported("a template argument that is a template, but not of classes");
            const Result<const Scope*> scope = scope_of(*made->getDeclContext(), *made);
            if (!scope) return scope.error();
            if (microsoft() && !by_clang() && of_both_tags(*made)) return unsupported("a template argument that is a template, once declared as class and once as struct");
            if (const auto* p = clang::dyn_cast_or_null<clang::TemplateTemplateParmDecl>(param))
                out.unlike_param = !ast_.isSameTemplateParameterList(p->getTemplateParameters(), made->getTemplateParameters());
            out.kind = TemplateArg::Template;
            out.name = made->getName().str();
            out.scope = *scope;
            out.tag = tag_of(*made->getTemplatedDecl());
            out.abi_tags = abi_tags(*made->getTemplatedDecl());
            return out;
        }
        case clang::TemplateArgument::Pack: {
            out.kind = TemplateArg::Pack;
            if (value && !out.deduced_type && !out.unlike_param) {
                const Result<QualType> of = type(pattern(value->getType()));
                if (!of) return of.error();
                out.type = *of;
            }
            for (const clang::TemplateArgument& p : a.pack_elements()) {
                const Result<TemplateArg> known = argument(p, param);
                if (!known) return known;
                out.pack.push_back(*known);
            }
            out.deduced_type = out.unlike_param = false; // its elements say it
            return out;
        }
        case clang::TemplateArgument::Expression: {
            const auto* name = clang::dyn_cast<clang::DeclRefExpr>(a.getAsExpr()->IgnoreParenImpCasts());
            const auto* n = in_pattern_ && name ? clang::dyn_cast<clang::NonTypeTemplateParmDecl>(name->getDecl()) : nullptr;
            if (!n || n->getDepth() || n->isParameterPack()) return unsupported("a template argument that is worked out from a parameter of the function");
            out.kind = TemplateArg::ParamValue;
            out.value = n->getIndex();
            return out;
        }
        default: return unsupported("a template argument that is a class, a floating-point number or a part of something");
        }
    }

    // ---- Functions and variables --------------------------------------------------------------------------------------

    Result<const Function*> function_of(const clang::FunctionDecl& any) {
        const clang::FunctionDecl& d = *any.getCanonicalDecl();
        const auto known = functions_.find(&d);
        if (known != functions_.end()) return known->second;
        Function* const f = context_.new_function();
        functions_.emplace(&d, static_cast<const Function*>(f)); // a class in it can lead back here
        const Result<const Function*> made = fill(*f, d);
        functions_.erase(&d);
        return functions_.emplace(&d, made).first->second;
    }

    static std::string label(const clang::Decl& d) {
        for (const clang::Decl* one : d.redecls())
            if (const auto* a = one->getAttr<clang::AsmLabelAttr>()) return a->getLabel().str();
        return "";
    }

    // Or returns: something of more than 16 bytes that is a vector or may hold one.
    bool takes_long_vectors(const clang::FunctionDecl& f) const {
        const auto may = [&](clang::QualType t) {
            return (t->isVectorType() || t->isRecordType()) && !t->isIncompleteType() && !t->isDependentType() && ast_.getTypeSize(t) > 128;
        };
        bool any = may(f.getReturnType());
        for (const clang::ParmVarDecl* p : f.parameters()) any |= may(p->getType());
        return any;
    }

    // Clang's linkage of a definition, which knows the inline of C and gnu_inline. A definition that is only here to be looked into has its
    // symbol in the library.
    static Symbol symbol_of(clang::GVALinkage linkage) {
        switch (linkage) {
        case clang::GVA_AvailableExternally: return Symbol::InLibrary;
        case clang::GVA_StrongExternal:
        case clang::GVA_StrongODR: return Symbol::InEverybody;
        case clang::GVA_Internal:
        case clang::GVA_DiscardableODR: break;
        }
        return Symbol::InUsers;
    }
    Symbol symbol_of(const clang::NamedDecl& d) const {
        if (!d.isExternallyVisible()) return Symbol::InEachFile;
        if (d.getMostRecentDecl()->hasAttr<clang::DLLImportAttr>()) return Symbol::InLibrary;
        if (const auto* v = clang::dyn_cast<clang::VarDecl>(&d)) {
            const clang::VarDecl* const written = v->getTemplateInstantiationPattern();
            const clang::VarDecl* const def = v->getDefinition() ? v->getDefinition() : v->getActingDefinition();
            if (v->getTemplateSpecializationKind() == clang::TSK_ExplicitInstantiationDeclaration) return Symbol::InLibrary;
            if (def) return symbol_of(ast_.GetGVALinkageForVariable(def));
            if (v->getAnyInitializer() || (written && (written->getDefinition() || written->getAnyInitializer()))) return Symbol::InUsers;
            return written ? Symbol::InNobody : Symbol::InLibrary;
        }
        const auto& f = *clang::cast<clang::FunctionDecl>(&d);
        if (f.isDeleted() || f.isConsteval()) return Symbol::InNobody;
        // What the compiler writes itself, no instantiation puts into a library: libstdc++ has no operator= of std::allocator<char>.
        if (f.isDefaulted() && !f.isUserProvided()) return Symbol::InUsers;
        if (f.getTemplateSpecializationKind() == clang::TSK_ExplicitInstantiationDeclaration)
            return f.hasAttr<clang::ExcludeFromExplicitInstantiationAttr>() ? Symbol::InUsers : Symbol::InLibrary;
        const clang::FunctionDecl* def = nullptr;
        // A specialization is a function of its own: the body of the template is not its body.
        const clang::FunctionDecl* const written = f.getTemplateSpecializationKind() == clang::TSK_ExplicitSpecialization ? nullptr : f.getTemplateInstantiationPattern(false);
        // GCC declares a function that it knows itself, without `inline`, so `inline int isalnum(int c) {...}` is then in every file.
        // These two only Clang knows.
        if (!cxx() && out_.target.compiler == Compiler::Gcc && f.getFirstDecl()->isImplicit() && f.getName() != "strlcpy" && f.getName() != "strlcat" && f.isDefined(def) && !def->hasAttr<clang::GNUInlineAttr>() && def->isExternallyVisible()) return Symbol::InEverybody;
        if (f.isDefined(def)) return symbol_of(ast_.GetGVALinkageForFunction(def));
        if (f.isDefaulted() || (written && written->isDefined())) return Symbol::InUsers;
        if (f.isPureVirtual() || written || f.getMostRecentDecl()->isInlined()) return Symbol::InNobody;
        return Symbol::InLibrary;
    }

    Result<const Function*> fill(Function& f, const clang::FunctionDecl& d) {
        const clang::FunctionDecl& last = *d.getMostRecentDecl(); // has the attributes of all
        if (!by_clang() && ReadsItsName::result_of(last)) return unsupported(kItsName);
        if (last.isInvalidDecl()) return invalid("Clang found a mistake in it");
        const auto* method = clang::dyn_cast<clang::CXXMethodDecl>(&d);
        if (d.hasCXXExplicitFunctionObjectParameter()) return unsupported("a function whose object is a parameter (`this Self self`)");
        if (last.isMultiVersion()) return unsupported("a function in several versions for different processors");
        if (last.hasAttr<clang::EnableIfAttr>()) return unsupported("a function with enable_if, which is in its name");
        if (!cxx() && last.hasAttr<clang::OverloadableAttr>()) return unsupported("a C function with overloads");
        if (const auto why = unknown_attribute(last)) return *why;
        for (const clang::ParmVarDecl* p : last.parameters())
            if (const auto why = unknown_attribute(*p)) return *why;
        for (const auto* a = last.getType()->getAs<clang::AttributedType>(); a; a = a->getModifiedType()->getAs<clang::AttributedType>())
            if (!is_read(a->getAttrKind()) && !is_harmless(a->getAttrKind())) return unknown_on(last.getType());
        if (last.hasAttr<clang::TargetAttr>() && takes_long_vectors(last)) return unsupported("a function for another processor that may take vectors in other registers");
        if (d.isExternC() && !d.getDeclName().isIdentifier()) return unsupported("an operator declared extern \"C\"");
        if (d.getTrailingRequiresClause()) return unsupported("a function with a `requires` of its own, which some compilers have in its name");
        const Result<const Scope*> scope = scope_of(*d.getDeclContext(), d);
        if (!scope) return scope.error();
        f.scope = *scope;
        f.access = access_of(d.getAccess());
        f.friend_of = only_friend_of(d);
        f.abi_tags = abi_tags(d);
        // A specialization does not have those that only a later declaration of its template has, but its name does.
        if (const clang::FunctionTemplateDecl* made = d.getPrimaryTemplate()) {
            const std::vector<std::string> own = abi_tags(*made->getTemplatedDecl());
            std::set<std::string> both(own.begin(), own.end());
            both.insert(f.abi_tags.begin(), f.abi_tags.end());
            f.abi_tags.assign(both.begin(), both.end());
        }
        f.link_name = label(d);
        f.symbol = symbol_of(d);
        f.extern_c = !cxx() || d.isExternC();
        f.is_inline = last.isInlined();
        f.is_deleted = d.isDeleted();
        f.is_implicit = d.isImplicit() && d.getOverloadedOperator() == clang::OO_EqualEqual;
        f.op = operator_of(d.getOverloadedOperator());
        if (clang::isa<clang::CXXConstructorDecl>(d)) f.kind = FunctionKind::Constructor;
        else if (clang::isa<clang::CXXDestructorDecl>(d)) f.kind = FunctionKind::Destructor;
        else if (clang::isa<clang::CXXConversionDecl>(d)) f.kind = FunctionKind::Conversion;
        else if (const clang::IdentifierInfo* suffix = d.getLiteralIdentifier()) {
            f.kind = FunctionKind::Literal;
            f.name = suffix->getName().str();
        } else {
            f.kind = !method ? FunctionKind::Free : method->isStatic() ? FunctionKind::StaticMethod : FunctionKind::Method;
            if (d.getDeclName().isIdentifier()) f.name = d.getName().str();
        }
        if (method) {
            f.is_virtual = method->isVirtual();
            f.is_pure = method->isPureVirtual();
            f.is_final = method->hasAttr<clang::FinalAttr>();
        }

        if (d.getReturnType()->isUndeducedType()) {
            const auto deduce = [&] { sema_.DeduceReturnType(const_cast<clang::FunctionDecl*>(&last), last.getLocation(), false); };
            const Result<bool> fine = asked("the result", deduce);
            if (!fine) return fine.error();
        }
        // Names have the const of a parameter as the first declaration writes it, with cl and Clang.
        const auto* proto = d.getType()->getAs<clang::FunctionProtoType>();
        if (!proto) proto = last.getType()->getAs<clang::FunctionProtoType>(); // C: `f()`, and later `f(int)`
        if (!proto) return unsupported("a C function declared without its parameters, `f()` for any");
        if (clang::isUnresolvedExceptionSpec(proto->getExceptionSpecType())) {
            const Result<bool> fine = asked("its noexcept", [&] { proto = sema_.ResolveExceptionSpec(d.getLocation(), proto); });
            if (!fine) return fine.error();
        }
        if (!proto || d.getMostRecentDecl()->getReturnType()->isUndeducedType()) return unsupported("a deduced result of a function without a body");
        const clang::QualType returns = proto->getReturnType();
        const Result<FunctionType> s = signature(*proto, method && !method->isStatic(), &returns);
        if (!s) return s.error();
        f.type = context_.function(*s)->function;

        const clang::FunctionTemplateDecl* const primary = d.getPrimaryTemplate();
        f.deduced_result = d.getDeclaredReturnType()->getContainedDeducedType() != nullptr;
        if (primary) {
            f.is_template = true;
            const Result<std::vector<TemplateArg>> args = arguments(d.getTemplateSpecializationArgs()->asArray(), *primary->getTemplateParameters());
            if (!args) return args.error();
            f.template_args = *args;
        }
        if (primary || f.deduced_result) f.pattern = pattern(primary ? *primary->getTemplatedDecl() : d, primary);
        return static_cast<const Function*>(&f);
    }

    // The class that alone declares it. Where the declarations stand, and not whether Clang finds the name: for cl it finds it always, as cl
    // does without /permissive-.
    const Record* only_friend_of(const clang::FunctionDecl& d) {
        const clang::NamedDecl* const any = d.getPrimaryTemplate() ? static_cast<const clang::NamedDecl*>(d.getPrimaryTemplate()) : &d;
        if (!any->getDeclContext()->getRedeclContext()->isFileContext()) return nullptr;
        for (const clang::Decl* one : any->redecls())
            if (!one->getLexicalDeclContext()->isRecord()) return nullptr;
        return class_of(*clang::cast<clang::RecordDecl>(any->getCanonicalDecl()->getLexicalDeclContext())).record;
    }

    // The signature as it is written, or null.
    const FunctionType* pattern(const clang::FunctionDecl& written, const clang::FunctionTemplateDecl* made) {
        if (made && made->hasAssociatedConstraints()) return nullptr;
        const auto* proto = written.getType()->getAs<clang::FunctionProtoType>();
        if (!proto) return nullptr;
        const bool before = in_pattern_;
        in_pattern_ = true;
        const auto* method = clang::dyn_cast<clang::CXXMethodDecl>(&written);
        const clang::QualType returns = written.getDeclaredReturnType();
        const Result<FunctionType> s = signature(*proto, method && !method->isStatic(), &returns);
        in_pattern_ = before;
        return s ? context_.function(*s)->function : nullptr;
    }

    // Also of a field, as a template argument names one: &S::x.
    Result<const Variable*> variable_of(const clang::ValueDecl& any) {
        const auto& d = *clang::cast<clang::ValueDecl>(any.getCanonicalDecl());
        const auto known = variables_.find(&d);
        if (known != variables_.end()) return known->second;
        const Result<const Variable*> made = new_variable(d);
        return variables_.emplace(&d, made).first->second;
    }

    Result<const Variable*> new_variable(const clang::ValueDecl& d) {
        const auto* v = clang::dyn_cast<clang::VarDecl>(&d);
        if (d.getMostRecentDecl()->isInvalidDecl()) return invalid("Clang found a mistake in it");
        if (const auto why = unknown_attribute(*d.getMostRecentDecl())) return *why;
        if (d.getMostRecentDecl()->hasAttr<clang::ConstInitAttr>() && v->getTSCSpec() == clang::TSCS_thread_local)
            return unsupported("a thread_local variable with constinit, which may be used without the function that makes it");
        if (clang::isa<clang::VarTemplateSpecializationDecl>(d)) return unsupported("a variable made from a template");
        if (!by_clang() && d.getType()->getContainedDeducedType() && ReadsItsName::type_of(v->getAnyInitializer())) return unsupported(kItsName);
        const Result<const Scope*> scope = scope_of(*d.getDeclContext(), d);
        if (!scope) return scope.error();
        const Result<QualType> t = type(d.getType());
        if (!t) return t.error();
        Variable* const out = context_.new_variable();
        out->name = d.getName().str();
        out->scope = *scope;
        out->type = *t;
        out->extern_c = !cxx() || (v && v->isExternC());
        out->access = access_of(d.getAccess());
        out->is_thread_local = v && v->getTLSKind() != clang::VarDecl::TLS_None;
        out->no_thread_wrapper = out->is_thread_local && (!cxx() || v->getTSCSpec() != clang::TSCS_thread_local);
        out->abi_tags = abi_tags(d);
        out->link_name = label(d);
        out->symbol = v ? symbol_of(*v) : Symbol::InNobody; // a field has none
        return static_cast<const Variable*>(out);
    }

    // ---- What is in a class ----------------------------------------------------------------------------------------------

    // What typedefs on the way to a type ask for, in bytes; 0 for nothing. Asked of cl 19.43, Clang 20 and GCC 11, see "aligned" in odd.py.
    struct Aligned {
        unsigned outermost = 0; // which counts for Clang and GCC
        unsigned largest = 0;   // which counts for cl, but decltype ends the way
        bool elements = false;  // the outermost is one of the elements of an array
        bool decltypes = false; // it was found behind a decltype
        bool alias = false;     // `template <class T> using A __attribute__((aligned(16))) = T;`
    };
    Aligned typedef_align(clang::QualType t) const {
        Aligned out;
        bool array_seen = false, decltype_seen = false;
        for (;;) {
            const auto* named = clang::dyn_cast<clang::TypedefType>(t.getTypePtr());
            if (const unsigned asked = named ? named->getDecl()->getMaxAlignment() / 8 : 0) {
                if (!out.outermost) out.outermost = asked, out.elements = array_seen;
                if (!decltype_seen) out.largest = std::max(out.largest, asked);
                out.decltypes |= decltype_seen;
            }
            decltype_seen |= clang::isa<clang::DecltypeType>(t.getTypePtr());
            const auto* made = clang::dyn_cast<clang::TemplateSpecializationType>(t.getTypePtr());
            const auto* alias = made ? clang::dyn_cast_or_null<clang::TypeAliasTemplateDecl>(made->getTemplateName().getAsTemplateDecl()) : nullptr;
            out.alias |= alias && alias->getTemplatedDecl()->hasAttr<clang::AlignedAttr>();
            clang::QualType next = clang::QualType(t.getTypePtr(), 0).getSingleStepDesugaredType(ast_);
            if (next.getTypePtr() == t.getTypePtr()) {
                const auto* array = clang::dyn_cast<clang::ArrayType>(t.getTypePtr());
                if (!array) return out;
                next = array->getElementType();
                array_seen = true;
            }
            t = next;
        }
    }
    unsigned natural_align(clang::QualType t) const { return ast_.getTypeAlign(t.getCanonicalType()) / 8; }
    // Whether a value of the type is aligned in another way than its type without the typedefs.
    bool odd_align(clang::QualType t) const {
        const Aligned a = typedef_align(t);
        return a.outermost && (a.outermost != natural_align(t) || a.largest != a.outermost);
    }
    // What a field gets from its typedefs, for Field::align. All that is written is passed on where the core can tell what it means.
    Result<unsigned> field_align(clang::QualType t, bool packed) const {
        const Aligned a = typedef_align(t);
        if (!a.outermost) return 0u;
        if (a.decltypes && !by_clang()) return unsupported("a typedef with an alignment behind decltype, which cl forgets");
        const bool lowers = a.outermost < natural_align(t);
        if (microsoft()) {
            // Also the alignment that the type has anyway: #pragma pack does not lower one that is written.
            if (!by_clang() && a.largest != a.outermost) return unsupported("typedefs of typedefs with alignments, of which cl takes the largest and Clang the last");
            if (lowers && a.elements) return unsupported("an array of a typedef that lowers the alignment, which cl does not do");
            return a.outermost;
        }
        if (packed) return 0u; // it is the alignment of the type, which packed takes away
        if (lowers) return unsupported("a typedef that lowers the alignment");
        return a.outermost != natural_align(t) ? a.outermost : 0u;
    }

    // Clang takes an alias template with an alignment, A<int>, for int. GCC does not.
    bool aligned_alias(clang::QualType t) const { return !by_clang() && !microsoft() && typedef_align(t).alias; }

    // Whether Clang could fill it in, if it was not yet.
    static bool is_from_template(const clang::RecordDecl& d) {
        if (const auto* s = clang::dyn_cast<clang::ClassTemplateSpecializationDecl>(&d)) return s->getSpecializationKind() != clang::TSK_ExplicitSpecialization;
        const auto* c = clang::dyn_cast<clang::CXXRecordDecl>(&d);
        return c && c->getInstantiatedFromMemberClass();
    }
    // Why something that has this type by value cannot be said; null if it can.
    const Error* by_value(clang::QualType t) {
        t = ast_.getBaseElementType(t);
        const auto* r = t->getAs<clang::RecordType>();
        if (!r) return nullptr;
        // Nothing had needed it so far, as for the parameters of a function that is only declared.
        if (!r->getDecl()->getDefinition()) {
            if (!open_ && left_closed_.size() >= kMostLeftClosed && is_from_template(*r->getDecl())) {
                static const Error too_many = unsupported("one of more than " + std::to_string(kMostLeftClosed) + " classes that only functions of such classes need");
                return &too_many;
            }
            asked("the class", [&] { sema_.isCompleteType(r->getDecl()->getLocation(), t); });
            if (!open_ && r->getDecl()->getDefinition()) left_closed_.insert(r->getDecl()->getDefinition());
        }
        Class& c = class_of(*r->getDecl());
        fill(c, *r->getDecl());
        return c.unknown.get();
    }
    // What a function of the library names behind pointers and references, also in the arguments of templates and in types of functions: nobody needs std::vector<int> complete to
    // call f(std::vector<int>*), but who calls it has to make one. Only for what the library itself declares, and not for what comes in by this, or there
    // would be no end. If a class cannot be made, that is said about the class: the function can be called all the same.
    void complete_named(clang::QualType t) {
        for (;;) {
            t = ast_.getBaseElementType(t.getNonReferenceType());
            if (const auto* const member = t->getAs<clang::MemberPointerType>()) t = member->getPointeeType();
            else if (t->isPointerType()) t = t->getPointeeType();
            else break;
        }
        if (const auto* const f = t->getAs<clang::FunctionProtoType>()) { // whoever is called back gets these
            complete_named(f->getReturnType());
            for (const clang::QualType& p : f->param_types()) complete_named(p);
            return;
        }
        const auto* const r = t->getAs<clang::RecordType>();
        if (!r || !is_from_template(*r->getDecl()) || !named_.insert(r->getDecl()->getCanonicalDecl()).second) return;
        if (!r->getDecl()->getDefinition()) {
            const Result<bool> fine = asked("the class", [&] { sema_.isCompleteType(r->getDecl()->getLocation(), t); });
            Class& c = class_of(*r->getDecl());
            if (!fine && !c.filled) c.filled = true, c.unknown.reset(new Error(fine.error()));
        }
        if (const auto* const made = clang::dyn_cast<clang::ClassTemplateSpecializationDecl>(r->getDecl()))
            for (const clang::TemplateArgument& a : made->getTemplateArgs().asArray())
                for (const clang::TemplateArgument& one : a.getKind() == clang::TemplateArgument::Pack ? a.pack_elements() : llvm::ArrayRef<clang::TemplateArgument>(a))
                    if (one.getKind() == clang::TemplateArgument::Type) complete_named(one.getAsType());
    }
    bool is_of_library(const clang::Decl& d) const { return open_ && is_public(d) && !ast_.getSourceManager().isInSystemHeader(ast_.getSourceManager().getExpansionLoc(d.getLocation())); }
    static Error because(const clang::QualType& t, const Error& why) {
        return Error{why.code, why.message.find("by value: ") != std::string::npos ? why.message : "it has '" + t.getAsString() + "' by value: " + why.message};
    }

    void fill(Class& c, const clang::RecordDecl& d) {
        if (c.filled) return;
        const clang::RecordDecl* const def = d.getDefinition();
        if (!def) return; // perhaps later
        c.filled = true;
        c.record->tag = tag_of(*def); // a partial specialization can have another than the template
        const Result<bool> done = fill(*c.record, *def);
        if (!done) c.unknown.reset(new Error(done.error()));
        c.record->complete = bool(done);
    }

    Result<bool> fill(Record& r, const clang::RecordDecl& def) {
        if (def.isInvalidDecl()) return invalid("Clang found a mistake in it");
        if (def.hasAttr<clang::MSStructAttr>()) return unsupported("ms_struct");
        if (def.hasAttr<clang::LayoutVersionAttr>()) return unsupported("__declspec(layout_version)");
        if (def.hasAttr<clang::RandomizeLayoutAttr>()) return unsupported("randomize_layout");
        if (def.hasAttr<clang::AlignMac68kAttr>()) return unsupported("#pragma options align=mac68k");
        for (const clang::RecordDecl* one : {&def, clang::cast<clang::RecordDecl>(def.getMostRecentDecl())})
            if (const auto why = unknown_attribute(*one)) return *why;
        if (const std::string* const which = aligned_argument(def)) return unsupported("a class of a template with an aligned typedef as an argument, whose alignment cl keeps: " + *which);
        if (def.hasFlexibleArrayMember() && def.field_empty()) return unsupported("an array without a size alone in a class");
        if (!by_clang() && packed_inside(def)) return unsupported("#pragma pack between the braces of a class, which each compiler takes in another way");
        if (microsoft() && !by_clang())
            for (const auto* a : def.specific_attrs<clang::AlignedAttr>())
                if (a->isInherited()) return unsupported("an alignment on a declaration in front of the class, which cl forgets");
        r.packed = def.hasAttr<clang::PackedAttr>();
        r.pack = ast_.getLangOpts().PackStruct;
        if (const auto* a = def.getAttr<clang::MaxFieldAlignmentAttr>()) r.pack = a->getAlignment() / 8;
        r.align = def.getMaxAlignment() / 8;
        r.is_final = def.hasAttr<clang::FinalAttr>();
        r.empty_bases = def.hasAttr<clang::EmptyBasesAttr>();
        r.trivial_abi = def.hasAttr<clang::TrivialABIAttr>();
        if (const auto* cxx_class = clang::dyn_cast<clang::CXXRecordDecl>(&def)) {
            const Result<bool> done = fill_cxx(r, *cxx_class);
            if (!done) return done;
        } else if (def.field_empty()) {
            return unsupported("a C struct without fields, which has no size there");
        }
        for (const clang::FieldDecl* f : def.fields()) {
            const Result<bool> done = add_field(r, *f);
            if (!done) return done;
        }
        return true;
    }

    bool packed_inside(const clang::RecordDecl& def) const {
        const clang::SourceManager& source = ast_.getSourceManager();
        const clang::SourceRange braces = def.getBraceRange();
        if (braces.isInvalid()) return false;
        const auto before = [&](clang::SourceLocation a, clang::SourceLocation b) { return source.isBeforeInTranslationUnit(a, b); };
        const auto first = std::lower_bound(out_.pragmas.packs.begin(), out_.pragmas.packs.end(), braces.getBegin(), before);
        return first != out_.pragmas.packs.end() && before(*first, braces.getEnd());
    }

    static constexpr const char* kFriendFunction = "a class inside a function that is a friend of a class in it";
    // One of NEON's vectors in a class has the place of any other vector, and the class travels as with that: only names tell them apart.
    clang::QualType without_neon(clang::QualType t) const {
        const auto* const v = ast_.getBaseElementType(t)->getAs<clang::VectorType>();
        if (!v || v->getVectorKind() != clang::VectorKind::Neon) return t;
        if (const clang::ConstantArrayType* const a = ast_.getAsConstantArrayType(t))
            return ast_.getConstantArrayType(without_neon(a->getElementType()), a->getSize(), nullptr, clang::ArraySizeModifier::Normal, 0);
        return v == t->getAs<clang::VectorType>() ? ast_.getQualifiedType(ast_.getVectorType(v->getElementType(), v->getNumElements(), clang::VectorKind::Generic), t.getQualifiers()) : t;
    }

    Result<bool> add_field(Record& r, const clang::FieldDecl& f) {
        const auto cannot = [&](const Error& e) { return Error{e.code, "field '" + f.getNameAsString() + "': " + e.message}; };
        if (f.isInvalidDecl()) return cannot(invalid("Clang found a mistake in it"));
        if (const auto why = unknown_attribute(f)) return cannot(*why);
        if (f.hasAttr<clang::PackedAttr>() && !r.packed) return cannot(unsupported("packed on a field alone"));
        const Result<QualType> t = type(without_neon(f.getType()));
        if (!t) return cannot(t.error());
        if (const Error* why = by_value(f.getType())) return cannot(because(f.getType(), *why));
        if (let_in_by_function(ast_.getBaseElementType(f.getType())->getAsCXXRecordDecl(), *f.getDeclContext())) return cannot(unsupported(kFriendFunction));
        Field out;
        out.name = f.getName().str();
        out.type = *t;
        out.access = access_of(f.getAccess());
        out.is_bitfield = f.isBitField();
        if (out.is_bitfield) out.bit_width = bit_width_of(f);
        if (aligned_alias(f.getType())) return cannot(unsupported("an alias template with an alignment"));
        const Result<unsigned> by_typedefs = field_align(f.getType(), r.packed);
        if (!by_typedefs) return cannot(by_typedefs.error());
        out.align = std::max(f.getMaxAlignment() / 8, *by_typedefs);
        out.no_unique_address = f.hasAttr<clang::NoUniqueAddressAttr>();
        out.has_initializer = f.hasInClassInitializer();
        r.fields.push_back(out);
        return true;
    }

    static Special written(const clang::CXXMethodDecl& d) {
        if (d.isUserProvided()) return Special::UserProvided;
        return d.isDeletedAsWritten() ? Special::Deleted : Special::Defaulted;
    }
    static bool add(Special& all, const clang::CXXMethodDecl& d) {
        const Special one = written(d);
        const bool fits = all == Special::Implicit || all == one;
        all = one;
        return fits;
    }

    // How a function takes an object of its class; false if it takes something else, or in a way that the model does not have.
    bool takes(const clang::CXXRecordDecl& of, clang::QualType parameter, CopyFunction::Takes& out) const {
        const clang::QualType bare = parameter.getNonReferenceType();
        if (!ast_.hasSameUnqualifiedType(bare, ast_.getRecordType(&of))) return false;
        if (!parameter->isReferenceType()) return out = CopyFunction::Value, true;
        const bool is_const = bare.isConstQualified(), is_volatile = bare.isVolatileQualified();
        if (parameter->isRValueReferenceType()) return out = is_const ? CopyFunction::ConstMovedRef : CopyFunction::MovedRef, !is_volatile;
        out = is_const ? (is_volatile ? CopyFunction::ConstVolatileRef : CopyFunction::ConstRef) : is_volatile ? CopyFunction::VolatileRef : CopyFunction::Ref;
        return true;
    }
    // One that is written as a copy or a move of the class.
    Result<bool> add_copy(Record& r, const clang::CXXRecordDecl& of, const clang::CXXMethodDecl& m) {
        const auto* const made = clang::dyn_cast<clang::CXXConstructorDecl>(&m);
        if (m.getRefQualifier() == clang::RQ_RValue) return unsupported("an assignment that only temporaries have, `operator=(...) &&`");
        CopyFunction f;
        if (!takes(of, m.getParamDecl(0)->getType(), f.takes)) return unsupported("a copy or a move that takes a volatile T&&");
        f.written = written(m);
        f.access = access_of(m.getAccess());
        f.is_explicit = made && is_explicit(*made);
        const bool moves = f.takes == CopyFunction::MovedRef;
        std::vector<CopyFunction>& more = made ? r.more_copy_ctors : r.more_assigns;
        Special& usual = made ? (moves ? r.move_ctor : r.copy_ctor) : moves ? r.move_assign : r.copy_assign;
        Access& access = made ? (moves ? r.move_ctor_access : r.copy_ctor_access) : moves ? r.move_assign_access : r.copy_assign_access;
        bool* const explicitly = !made ? nullptr : moves ? &r.move_ctor_explicit : &r.copy_ctor_explicit;
        bool fits = true;
        if (moves || f.takes == CopyFunction::ConstRef) {
            fits = usual == Special::Implicit || (usual == f.written && access == f.access && (!explicitly || *explicitly == f.is_explicit)); // `&` and `&&` behind the parameters
            if (made && !moves)
                for (CopyFunction& earlier : more) earlier.before_usual |= earlier.takes != CopyFunction::ConstMovedRef;
            usual = f.written;
            access = f.access;
            if (explicitly) *explicitly = f.is_explicit;
        } else {
            for (const CopyFunction& other : more)
                if (other.takes == f.takes) fits &= other.written == f.written && other.access == f.access && other.is_explicit == f.is_explicit;
            more.push_back(f);
        }
        if (!fits) return unsupported("two constructors or assignments that take the class in the same way, and are not written the same way");
        return true;
    }
    // Assignments that are themselves const or volatile. An object that is neither takes the one beside it that is neither, too, as in
    // C++23's std::pair; without any such, also none that the compiler writes, they are the class's own.
    Result<bool> add_qualified(Record& r, const clang::CXXRecordDecl& of, const std::vector<const clang::CXXMethodDecl*>& qualified, const std::vector<const clang::CXXMethodDecl*>& plain) {
        r.has_qualified_assign = !qualified.empty();
        const auto taken = [&](const clang::CXXMethodDecl& m) { return ast_.getCanonicalType(m.getParamDecl(0)->getType()); };
        bool copies = false, code = false, code_of_plain = false;
        for (const clang::CXXMethodDecl* m : qualified) copies |= m->isCopyAssignmentOperator(), code |= m->isUserProvided();
        for (const clang::CXXMethodDecl* m : plain) code_of_plain |= m->isUserProvided();
        // It decides whether the class is trivially copyable, and the model has no place for it.
        if (code && !plain.empty() && !code_of_plain) return unsupported("an assignment that is itself const or volatile and has code, beside others without");
        for (const clang::CXXMethodDecl* m : qualified) {
            if (std::any_of(plain.begin(), plain.end(), [&](const clang::CXXMethodDecl* p) { return taken(*p) == taken(*m); })) continue;
            if (!plain.empty() || !copies) return unsupported("an assignment that is itself const or volatile beside others that are not");
            const Result<bool> fits = add_copy(r, of, *m);
            if (!fits) return fits;
        }
        return true;
    }
    // Whether a template makes an argument from an object of the class, or several could.
    bool passed_by_template(const clang::CXXRecordDecl& of, unsigned quals, bool moved) const {
        const clang::QualType type = ast_.getRecordType(&of), from = type.withFastQualifiers(quals);
        clang::OpaqueValueExpr object(of.getLocation(), from, moved ? clang::VK_XValue : clang::VK_LValue);
        clang::Expr* args[] = {&object};
        const clang::InitializedEntity entity = clang::InitializedEntity::InitializeParameter(ast_, type, false);
        const clang::InitializationSequence way(sema_, entity, clang::InitializationKind::CreateCopy(of.getLocation(), of.getLocation()), args);
        if (way.Failed()) return way.getFailureKind() == clang::InitializationSequence::FK_ConstructorOverloadFailed && way.getFailedOverloadResult() == clang::OR_Ambiguous;
        for (auto step = way.step_begin(); step != way.step_end(); ++step)
            if (step->Kind == clang::InitializationSequence::SK_ConstructorInitialization && step->Function.Function->getPrimaryTemplate()) return true;
        return false;
    }
    // Templates that give a constructor or assignment which is chosen for an object of the class. Clang is asked what it would choose.
    Result<bool> add_copies_of_templates(Record& r, const clang::CXXRecordDecl& def, bool constructors) {
        auto& of = const_cast<clang::CXXRecordDecl&>(def); // Sema may add its implicit members
        std::vector<CopyFunction>& more = constructors ? r.more_copy_ctors : r.more_assigns;
        bool words = false, no_words = false; // templates of constructors for one argument, with `explicit` and without
        if (constructors)
            for (const clang::Decl* d : def.decls()) {
                const auto* t = clang::dyn_cast<clang::FunctionTemplateDecl>(d);
                const auto* made = t ? clang::dyn_cast<clang::CXXConstructorDecl>(t->getTemplatedDecl()) : nullptr;
                if (made && made->getNumParams() && made->getMinRequiredArguments() <= 1) (is_explicit(*made) ? words : no_words) = true;
            }
        for (unsigned quals : {0u, static_cast<unsigned>(clang::Qualifiers::Const)})
            for (bool moved : {false, true}) {
                const clang::CXXMethodDecl* chosen = nullptr;
                const Result<bool> fine = asked("how it is copied", [&] {
                    if (constructors) chosen = moved ? sema_.LookupMovingConstructor(&of, quals) : sema_.LookupCopyingConstructor(&of, quals);
                    else chosen = moved ? sema_.LookupMovingAssignment(&of, quals, false, 0) : sema_.LookupCopyingAssignment(&of, quals, false, 0);
                });
                if (!fine) return fine;
                const clang::FunctionTemplateDecl* const made = chosen ? chosen->getPrimaryTemplate() : nullptr;
                // An argument is made by the best one that is not explicit, which may be another template than Clang chose here.
                if (words && no_words && (!chosen || (made && is_explicit(*clang::cast<clang::CXXConstructorDecl>(chosen))))) {
                    bool by_template = false;
                    const Result<bool> passed = asked("how it is passed", [&] { by_template = passed_by_template(def, quals, moved); });
                    if (!passed) return passed;
                    if (by_template) return unsupported("templates of constructors that take the class, of which only some are explicit");
                }
                CopyFunction f;
                if (!made || !takes(def, chosen->getParamDecl(0)->getType(), f.takes)) continue;
                f.written = chosen->isDeleted() ? Special::Deleted : Special::UserProvided;
                f.is_template = true;
                f.access = access_of(made->getAccess());
                if (const auto* ctor = clang::dyn_cast<clang::CXXConstructorDecl>(chosen)) f.is_explicit = is_explicit(*ctor);
                bool known = false;
                for (const CopyFunction& other : more) known |= other.is_template && other.takes == f.takes;
                if (!known) more.push_back(f);
            }
        // Whether a template assigns to an object that is const or volatile.
        for (unsigned object : {static_cast<unsigned>(clang::Qualifiers::Const), static_cast<unsigned>(clang::Qualifiers::Volatile)})
            for (bool moved : {false, true}) {
                if (constructors) break;
                const Result<bool> fine = asked("how it is assigned", [&] {
                    const clang::CXXMethodDecl* const chosen = moved ? sema_.LookupMovingAssignment(&of, 0, false, object) : sema_.LookupCopyingAssignment(&of, clang::Qualifiers::Const, false, object);
                    r.has_qualified_assign |= chosen && !chosen->isDeleted();
                });
                if (!fine) return fine;
            }
        return true;
    }
    // A template that can be called without an argument is the default constructor, if no other one is.
    Result<bool> add_default_of_templates(Record& r, const clang::CXXRecordDecl& def) {
        const clang::CXXConstructorDecl* chosen = nullptr;
        const Result<bool> fine = asked("its default constructor", [&] { chosen = sema_.LookupDefaultConstructor(const_cast<clang::CXXRecordDecl*>(&def)); });
        const clang::FunctionTemplateDecl* const made = chosen ? chosen->getPrimaryTemplate() : nullptr;
        if (!fine || !made) return fine;
        r.default_ctor = chosen->isDeleted() ? Special::Deleted : Special::UserProvided;
        r.default_ctor_access = access_of(made->getAccess());
        return true;
    }
    // Who else may use what is not public. All that a template will ever make are only known at the end.
    void add_friends(Record& r, const clang::CXXRecordDecl& def) {
        for (const clang::FriendDecl* one : def.friends()) {
            if (const clang::TypeSourceInfo* t = one->getFriendType()) {
                if (const clang::CXXRecordDecl* c = t->getType()->getAsCXXRecordDecl()) r.friends.push_back(class_of(*c).record);
            } else if (const auto* made = clang::dyn_cast_or_null<clang::ClassTemplateDecl>(one->getFriendDecl())) {
                friend_templates_.push_back({&r, made->getCanonicalDecl()});
            }
        }
    }
    void add_friends_of_templates() {
        for (const auto& one : friend_templates_)
            for (const auto& c : classes_) {
                const auto* made = clang::dyn_cast<clang::ClassTemplateSpecializationDecl>(c.first);
                if (made && made->getSpecializedTemplate()->getCanonicalDecl() == one.second) one.first->friends.push_back(c.second.record);
            }
    }

    // A function that is a friend of `part` and has `user` inside, which may then use what is not public. The model has classes as friends only.
    static bool let_in_by_function(const clang::CXXRecordDecl* part, const clang::DeclContext& user) {
        part = part ? part->getDefinition() : nullptr;
        if (!part || !part->hasFriends()) return false;
        bool hidden = false;
        for (const clang::CXXMethodDecl* m : part->methods())
            hidden |= m->getAccess() != clang::AS_public && (clang::isa<clang::CXXConstructorDecl>(m) || clang::isa<clang::CXXDestructorDecl>(m) || m->getOverloadedOperator() == clang::OO_Equal);
        if (!hidden) return false;
        for (const clang::DeclContext* at = &user; at; at = at->getLexicalParent()) {
            const auto* f = clang::dyn_cast<clang::FunctionDecl>(at);
            if (!f) continue;
            const clang::FunctionTemplateDecl* const of = f->getPrimaryTemplate();
            for (const clang::FriendDecl* one : part->friends()) {
                const clang::NamedDecl* const d = one->getFriendDecl();
                if (d && (d->getCanonicalDecl() == f->getCanonicalDecl() || (of && d->getCanonicalDecl() == of->getCanonicalDecl()))) return true;
            }
        }
        return false;
    }

    // Copies or moves of one kind that `requires` rules out, all of them: nobody can use one, and there is no implicit one either.
    // GCC before 13 still counts one that is ruled out when it asks whether the class can be copied as bytes, so there any is enough.
    bool copies_ruled_out(const clang::CXXRecordDecl& def) const {
        const bool any = out_.target.compiler == Compiler::Gcc && out_.target.compiler_major < 13;
        bool there[4] = {}, left[4] = {}, written[4] = {};
        for (const clang::CXXMethodDecl* m : def.methods()) {
            const auto* made = clang::dyn_cast<clang::CXXConstructorDecl>(m);
            const int kind = made ? (made->isCopyConstructor() ? 0 : made->isMoveConstructor() ? 1 : -1)
                                  : m->isCopyAssignmentOperator() ? 2 : m->isMoveAssignmentOperator() ? 3 : -1;
            if (kind < 0) continue;
            if (any && m->isIneligibleOrNotSelected()) return true;
            there[kind] = true;
            left[kind] |= !m->isIneligibleOrNotSelected();
            written[kind] |= !m->isImplicit() && !m->isIneligibleOrNotSelected();
        }
        for (int kind = 0; kind < 4; ++kind)
            // Beside a copy and an assignment that are written, no move is made in its place, and it is as if it were not there: std::pair<const int, int>.
            if (there[kind] && !left[kind] && !(kind % 2 && written[0] && written[2])) return true;
        return false;
    }

    Result<bool> fill_cxx(Record& r, const clang::CXXRecordDecl& def) {
        if (const auto* a = def.getAttr<clang::MSVtorDispAttr>()) {
            const clang::MSVtorDispMode mode = a->getVtorDispMode();
            r.vtordisps = mode == clang::MSVtorDispMode::Never ? Vtordisps::None : mode == clang::MSVtorDispMode::ForVFTable ? Vtordisps::All : Vtordisps::Needed;
        }
        if (forced_member_pointers(def)) return unsupported("a class whose pointers to members have a form that a pragma or keyword chose");
        if (copies_ruled_out(def)) return unsupported("a class whose copies or moves `requires` rules out");
        if (abstract_by_word(def)) return unsupported("`abstract` behind the name of a class");
        for (const clang::CXXBaseSpecifier& b : def.bases()) {
            const clang::CXXRecordDecl* const of = b.getType()->getAsCXXRecordDecl();
            if (!of) return unsupported("a base that is no class");
            if (const Error* why = by_value(b.getType())) return because(b.getType(), *why);
            if (let_in_by_function(of, def)) return unsupported(kFriendFunction);
            const Class& c = class_of(*of);
            if (c.unnamed) return *c.unnamed;
            Base out;
            out.record = c.record;
            out.is_virtual = b.isVirtual();
            out.access = access_of(b.getAccessSpecifier());
            r.bases.push_back(out);
        }
        std::set<clang::DeclarationName> virtuals;
        for (const clang::CXXMethodDecl* m : def.methods())
            if (m->isVirtual()) virtuals.insert(m->getDeclName());
        const std::set<clang::DeclarationName> is_virtual_name = virtuals; // `virtuals` keeps those that are still to come
        // What is no function and has the name of a virtual one that comes later.
        std::vector<std::pair<clang::DeclarationName, EarlierName>> claimed;
        const auto claim = [&](clang::DeclarationName name, EarlierName::What what) {
            if (!virtuals.count(name)) return;
            EarlierName out;
            out.before = r.methods.size();
            out.what = what;
            claimed.push_back({name, out});
        };
        const Function* brought = nullptr;
        std::vector<const clang::CXXMethodDecl*> assigns, qualified_assigns;
        const clang::UsingDecl* last_using = nullptr;
        bool templates_of_ctors = false, templates_of_assigns = false, others_usable = false, deleted_templates = false;
        for (const clang::Decl* one : def.decls()) {
            if (const auto* t = clang::dyn_cast<clang::FunctionTemplateDecl>(one)) {
                const clang::FunctionDecl& f = *t->getTemplatedDecl();
                if (const auto* made = clang::dyn_cast<clang::CXXConstructorDecl>(&f)) {
                    r.has_other_ctors = templates_of_ctors = true;
                    r.has_explicit_ctor |= is_explicit(*made);
                    (f.isDeletedAsWritten() ? deleted_templates : others_usable) = true;
                }
                templates_of_assigns |= f.getOverloadedOperator() == clang::OO_Equal;
                claim(t->getDeclName(), EarlierName::Declared);
                continue;
            }
            const auto* m = clang::dyn_cast<clang::CXXMethodDecl>(one);
            if (!m) {
                if (const auto* used = clang::dyn_cast<clang::UsingShadowDecl>(one)) {
                    const auto* from = clang::dyn_cast<clang::UsingDecl>(used->getIntroducer());
                    if (from && from == last_using) continue; // each overload has one
                    last_using = from;
                    claim(used->getDeclName(), clang::isa<clang::FunctionDecl>(used->getTargetDecl()) || clang::isa<clang::FunctionTemplateDecl>(used->getTargetDecl()) ? EarlierName::Declared : EarlierName::Used);
                } else if (const auto* f = clang::dyn_cast<clang::FieldDecl>(one)) {
                    if (const clang::TagDecl* first = first_mentioned(*f)) claim(first->getDeclName(), EarlierName::Mentioned);
                } else if ((clang::isa<clang::TagDecl>(one) || clang::isa<clang::ClassTemplateDecl>(one)) &&
                           one->getDeclContext()->getPrimaryContext() == def.getPrimaryContext()) {
                    claim(clang::cast<clang::NamedDecl>(one)->getDeclName(), EarlierName::Declared);
                }
                continue;
            }
            // Nobody writes the operator== that a virtual defaulted <=> brings, and it has a place in the table like any other.
            if (m->isImplicit() && m->isVirtual() && m->getOverloadedOperator() == clang::OO_EqualEqual) {
                const Result<const Function*> f = function_of(*m);
                if (!f) return Error{f.error().code, "the operator== of its virtual <=>: " + f.error().message};
                brought = *f;
                continue;
            }
            if (m->isImplicit() || m->isIneligibleOrNotSelected()) continue;
            Result<bool> fits = true;
            const auto* made = clang::dyn_cast<clang::CXXConstructorDecl>(m);
            if (made) {
                r.has_explicit_ctor |= is_explicit(*made);
                if (made->isDefaultConstructor()) {
                    fits = add(r.default_ctor, *m);
                    r.default_ctor_access = access_of(m->getAccess());
                } else if (made->isCopyOrMoveConstructor()) {
                    fits = add_copy(r, def, *m);
                } else {
                    r.has_other_ctors = true;
                    others_usable |= !m->isDeletedAsWritten();
                }
            } else if (clang::isa<clang::CXXDestructorDecl>(m)) {
                fits = add(r.dtor, *m);
                r.dtor_access = access_of(m->getAccess());
            } else if (m->isCopyAssignmentOperator() || m->isMoveAssignmentOperator()) {
                const bool qualified = m->isConst() || m->isVolatile();
                (qualified ? qualified_assigns : assigns).push_back(m);
                if (!qualified) fits = add_copy(r, def, *m);
            }
            if (!fits) return fits;
            if (!*fits) return unsupported("two default constructors or destructors that are not written the same way");
            if (m->isVirtual() && m->hasAttr<clang::InternalLinkageAttr>()) return unsupported("a virtual function with internal_linkage, which its tables name");
            if (made || (clang::isa<clang::CXXDestructorDecl>(m) && !m->isVirtual())) continue;
            const Result<const Function*> f = function_of(*m);
            if (f) {
                r.methods.push_back(*f);
                if (m->isVirtual() && virtuals.erase(m->getDeclName()))
                    for (auto& c : claimed)
                        if (c.first == m->getDeclName()) c.second.function = *f;
            }
            // One that is not virtual is only here for the order of those that are.
            else if (is_virtual_name.count(m->getDeclName())) return Error{f.error().code, "its virtual function '" + m->getNameAsString() + "': " + f.error().message};
        }
        if (brought) r.methods.push_back(brought);
        for (const auto& c : claimed) r.earlier_names.push_back(c.second);
        if (r.has_other_ctors && !others_usable)
            r.other_ctors = deleted_templates ? OtherCtors::DeletedTemplates : OtherCtors::Deleted;
        const Result<bool> assigned = add_qualified(r, def, qualified_assigns, assigns);
        if (!assigned) return assigned;
        if (templates_of_ctors && r.default_ctor == Special::Implicit) {
            const Result<bool> done = add_default_of_templates(r, def);
            if (!done) return done;
        }
        for (bool constructors : {true, false}) {
            if (!(constructors ? templates_of_ctors : templates_of_assigns)) continue;
            const Result<bool> done = add_copies_of_templates(r, def, constructors);
            if (!done) return done;
        }
        bool all_public = true;
        for (Access a : {r.default_ctor_access, r.copy_ctor_access, r.move_ctor_access, r.copy_assign_access, r.move_assign_access, r.dtor_access})
            all_public &= a == Access::Public;
        for (const auto* more : {&r.more_copy_ctors, &r.more_assigns})
            for (const CopyFunction& f : *more) all_public &= f.access == Access::Public;
        if (!all_public) add_friends(r, def);
        if (r.trivial_abi)
            for (const clang::CXXConstructorDecl* made : def.ctors())
                if (made->isCopyOrMoveConstructor() && made->getDefinition() && made->getDefinition()->isOutOfLine())
                    return unsupported("trivial_abi with a copy written behind the class, whose place decides how others are passed");
        if (microsoft()) r.member_pointers_needed = member_pointers_needed(def);
        return true;
    }

    // Written at all, also where it depends on something and is not decided.
    static bool is_explicit(const clang::CXXConstructorDecl& d) {
        const clang::ExplicitSpecifier s = d.getExplicitSpecifier();
        return s.isSpecified() && s.getKind() != clang::ExplicitSpecKind::ResolvedFalse;
    }

    // The class f of a field `struct f *p;` that is the first to say that there is one.
    static const clang::TagDecl* first_mentioned(const clang::FieldDecl& f) {
        const auto* pointer = clang::dyn_cast<clang::PointerType>(f.getType().getTypePtr());
        const auto* named = pointer ? clang::dyn_cast<clang::ElaboratedType>(pointer->getPointeeType().getTypePtr()) : nullptr;
        const clang::TagDecl* const tag = named ? named->getOwnedTagDecl() : nullptr;
        return tag && tag->isFirstDecl() && !tag->isThisDeclarationADefinition() ? tag : nullptr;
    }

    // cl keeps the alignment of a typedef that is an argument of a template: Box<A> has it, and Box<int> is then what was made first. It
    // goes on into other templates (`template <class T> struct Two { Box<T> a, b; };`), comes out of A* and A(), out of the default of a
    // parameter and out of what a call deduces. Clang makes the same classes from the types alone. So what is remembered is the type under
    // the typedef, and every class of a template with that type in its arguments is declined.
    struct AnyAligned : clang::RecursiveASTVisitor<AnyAligned> {
        bool found = false;
        bool VisitTypedefNameDecl(clang::TypedefNameDecl* d) { return found |= d->hasAttr<clang::AlignedAttr>(), !found; }
    };
    class AlignedArguments : public clang::RecursiveASTVisitor<AlignedArguments> {
        typedef clang::RecursiveASTVisitor<AlignedArguments> Everything;

    public:
        explicit AlignedArguments(Reader& reader) : reader_(reader) {}
        bool shouldVisitTemplateInstantiations() const { return true; }
        bool TraverseDecl(clang::Decl* d) {
            const clang::SourceLocation around = where_;
            if (d && d->getLocation().isValid()) where_ = d->getLocation();
            const bool go_on = Everything::TraverseDecl(d);
            where_ = around;
            return go_on;
        }
        bool TraverseTemplateArgumentLoc(const clang::TemplateArgumentLoc& a) {
            add(a.getArgument());
            return Everything::TraverseTemplateArgumentLoc(a);
        }
        bool VisitTemplateSpecializationType(clang::TemplateSpecializationType* t) {
            for (const clang::TemplateArgument& a : t->template_arguments()) add(a);
            return true;
        }
        bool VisitTemplateTypeParmDecl(clang::TemplateTypeParmDecl* p) {
            if (p->hasDefaultArgument()) add(default_of(*p));
            return true;
        }
        bool VisitCallExpr(clang::CallExpr* e) {
            const clang::FunctionDecl* const f = e->getDirectCallee();
            if (!f || f->getPrimaryTemplate())
                for (const clang::Expr* a : e->arguments()) add(a->getType());
            return true;
        }
        bool VisitCXXConstructExpr(clang::CXXConstructExpr* e) {
            if (clang::isa<clang::ClassTemplateSpecializationDecl>(e->getConstructor()->getParent()) || e->getConstructor()->getPrimaryTemplate())
                for (const clang::Expr* a : e->arguments()) add(a->getType());
            return true;
        }

    private:
        Reader& reader_;
        clang::SourceLocation where_; // of the declaration that is being looked at

        void add(const clang::TemplateArgument& a) { reader_.each_type(a, [this](clang::QualType t) { see(t); }); }
        void add(clang::QualType t) { reader_.each_type(t, [this](clang::QualType part) { see(part); }); }
        void see(clang::QualType t) {
            const auto* const named = clang::dyn_cast<clang::TypedefType>(t.getTypePtr());
            if (!named || !named->getDecl()->hasAttr<clang::AlignedAttr>()) return;
            const clang::PresumedLoc at = reader_.ast_.getSourceManager().getPresumedLoc(where_);
            reader_.aligned_arguments_.emplace(plain(t), "'" + named->getDecl()->getQualifiedNameAsString() + "', a '" + t.getCanonicalType().getUnqualifiedType().getAsString(reader_.ast_.getPrintingPolicy()) +
                                                             "', became one at " + (at.isValid() ? std::string(at.getFilename()) + ":" + std::to_string(at.getLine()) : "an unknown place"));
        }
    };
    static const clang::Type* plain(clang::QualType t) { return t.getCanonicalType().getTypePtr(); }
    const std::string* aligned_argument(const clang::RecordDecl& def) const {
        if (aligned_arguments_.empty()) return nullptr;
        const std::string* found = nullptr;
        const std::function<void(clang::QualType)> see = [&](clang::QualType t) {
            const auto known = aligned_arguments_.find(plain(t));
            if (!found && known != aligned_arguments_.end()) found = &known->second;
        };
        for (const clang::DeclContext* in = &def; !found && in && in->isRecord(); in = in->getParent())
            if (const auto* made = clang::dyn_cast<clang::ClassTemplateSpecializationDecl>(in))
                for (const clang::TemplateArgument& a : made->getTemplateArgs().asArray()) each_type(a, see);
        return found;
    }
    // A type and all that it is written with: what typedefs stand for, what is pointed to, parameters, arguments of templates.
    void each_type(const clang::TemplateArgument& a, const std::function<void(clang::QualType)>& see) const {
        if (a.getKind() == clang::TemplateArgument::Type) each_type(a.getAsType(), see);
        if (a.getKind() == clang::TemplateArgument::Pack)
            for (const clang::TemplateArgument& one : a.pack_elements()) each_type(one, see);
    }
    void each_type(clang::QualType t, const std::function<void(clang::QualType)>& see) const {
        if (t.isNull()) return;
        for (;;) {
            see(t);
            if (const auto* s = clang::dyn_cast<clang::TemplateSpecializationType>(t.getTypePtr()))
                for (const clang::TemplateArgument& a : s->template_arguments()) each_type(a, see);
            const clang::QualType next = clang::QualType(t.getTypePtr(), 0).getSingleStepDesugaredType(ast_);
            if (next.getTypePtr() == t.getTypePtr()) break;
            t = next;
        }
        each_type(t->getPointeeType(), see);
        if (const auto* array = clang::dyn_cast<clang::ArrayType>(t.getTypePtr())) each_type(array->getElementType(), see);
        if (const auto* f = clang::dyn_cast<clang::FunctionType>(t.getTypePtr())) each_type(f->getReturnType(), see);
        if (const auto* f = clang::dyn_cast<clang::FunctionProtoType>(t.getTypePtr()))
            for (clang::QualType p : f->param_types()) each_type(p, see);
        const auto* made = t.isCanonical() ? clang::dyn_cast_or_null<clang::ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl()) : nullptr;
        if (made)
            for (const clang::TemplateArgument& a : made->getTemplateArgs().asArray()) each_type(a, see);
    }

    // Microsoft's `struct X abstract`, with no function that says so.
    static bool abstract_by_word(const clang::CXXRecordDecl& def) {
        if (!def.isAbstract()) return false;
        clang::CXXFinalOverriderMap all;
        def.getFinalOverriders(all);
        for (const auto& function : all)
            for (const auto& where : function.second)
                for (const auto& last : where.second)
                    if (last.Method->isPureVirtual()) return false;
        return true;
    }

    // ---- Pointers to members -------------------------------------------------------------------------------------------

    // Looks for what needs the size between the braces, as docs/compilers.md lists it for cl.
    class Inside : public clang::RecursiveASTVisitor<Inside> {
    public:
        Inside(clang::ASTContext& ast, const clang::CXXRecordDecl& of) : ast_(ast), of_(of) {}
        bool found = false;

        bool shouldVisitTemplateInstantiations() const { return true; }
        bool TraverseFunctionDecl(clang::FunctionDecl* f) { return signature(*f); }
        bool TraverseCXXMethodDecl(clang::CXXMethodDecl* f) { return signature(*f); }
        bool TraverseCXXConstructorDecl(clang::CXXConstructorDecl* f) { return signature(*f); }
        bool TraverseCXXDestructorDecl(clang::CXXDestructorDecl*) { return true; }
        bool TraverseCXXConversionDecl(clang::CXXConversionDecl* f) { return signature(*f); }
        bool TraverseClassTemplateDecl(clang::ClassTemplateDecl*) { return true; }
        bool TraverseFunctionTemplateDecl(clang::FunctionTemplateDecl*) { return true; }
        bool VisitUnaryExprOrTypeTraitExpr(clang::UnaryExprOrTypeTraitExpr* e) {
            if (e->getKind() == clang::UETT_SizeOf) found |= is_pointer(e->getTypeOfArgument(), false);
            return true;
        }
        bool VisitVarDecl(clang::VarDecl* v) {
            found |= is_pointer(v->getType(), !(v->hasInit() || v->isInline()));
            return true;
        }
        bool VisitTypedefNameDecl(clang::TypedefNameDecl* t) {
            found |= is_pointer(t->getUnderlyingType(), true);
            const auto* made = clang::dyn_cast_or_null<clang::ClassTemplateSpecializationDecl>(t->getUnderlyingType()->getAsCXXRecordDecl());
            if (made)
                for (const clang::TemplateArgument& a : made->getTemplateArgs().asArray()) {
                    if (a.getKind() == clang::TemplateArgument::NullPtr) found |= is_pointer(a.getNullPtrType(), false);
                    if (a.getKind() == clang::TemplateArgument::Declaration) found |= is_pointer(a.getParamTypeForDecl(), false);
                }
            return true;
        }

    private:
        clang::ASTContext& ast_;
        const clang::CXXRecordDecl& of_;

        bool signature(clang::FunctionDecl& f) {
            for (const clang::ParmVarDecl* p : f.parameters()) found |= is_pointer(p->getOriginalType(), true);
            return true;
        }
        bool is_pointer(clang::QualType t, bool only_array) {
            if (t->isDependentType() || (only_array && !ast_.getAsConstantArrayType(t))) return false;
            const auto* m = ast_.getBaseElementType(t)->getAs<clang::MemberPointerType>();
            return m && m->getMostRecentCXXRecordDecl()->getCanonicalDecl() == of_.getCanonicalDecl();
        }
    };

    // #pragma pointers_to_members, or __virtual_inheritance on a class that is never defined: another form than the class has by itself.
    bool forced_member_pointers(const clang::CXXRecordDecl& d) const {
        const clang::CXXRecordDecl* const def = d.getDefinition();
        const clang::SourceLocation pragma = out_.pragmas.member_pointers;
        if (pragma.isValid() && (!def || !ast_.getSourceManager().isBeforeInTranslationUnit(def->getEndLoc(), pragma))) return true;
        const auto* form = d.getMostRecentDecl()->getAttr<clang::MSInheritanceAttr>();
        if (!form || form->getInheritanceModel() == clang::MSInheritanceModel::Unspecified) return false;
        return !def || form->getInheritanceModel() != def->calculateInheritanceModel();
    }

    MemberPointersNeeded member_pointers_needed(const clang::CXXRecordDecl& def) {
        const auto* form = def.getAttr<clang::MSInheritanceAttr>();
        // Clang fixes the form where the size is needed first, and in front of the class it can only be this one.
        if (form && form->getInheritanceModel() == clang::MSInheritanceModel::Unspecified) return MemberPointersNeeded::BeforeClass;
        Inside inside(ast_, def);
        for (clang::Decl* d : def.decls())
            if (!d->isImplicit()) inside.TraverseDecl(d);
        return inside.found ? MemberPointersNeeded::InsideClass : MemberPointersNeeded::AfterClass;
    }

    // ---- The list ----------------------------------------------------------------------------------------------------------

    void find(Declaration::Kind kind, const clang::NamedDecl& d) {
        if (seen_.insert(d.getCanonicalDecl()).second) found_.emplace_back(kind, &d);
    }

    Result<Declaration::Model> model_of(Declaration::Kind kind, const clang::NamedDecl& d) {
        switch (kind) {
        case Declaration::Class: return class_model(*clang::cast<clang::RecordDecl>(&d));
        case Declaration::Enumeration: return enum_model(*clang::cast<clang::EnumDecl>(&d));
        case Declaration::Typedef: return typedef_model(*clang::cast<clang::TypedefNameDecl>(&d));
        case Declaration::Function: return function_model(*clang::cast<clang::FunctionDecl>(&d));
        case Declaration::Variable: return variable_model(*clang::cast<clang::VarDecl>(&d));
        case Declaration::Template: return unsupported("a template: only what is made from it can be linked with");
        case Declaration::Other: break;
        }
        if (clang::isa<clang::DecompositionDecl>(d)) return unsupported("a structured binding");
        return unsupported("a __declspec(property), which is a pair of functions");
    }

    // A template's are only filled in where a call needs them, and that could be a mistake: then only what is written is said.
    std::vector<Declaration::Default> defaults_of(const clang::FunctionDecl& f) const {
        std::vector<Declaration::Default> all;
        for (unsigned i = 0; i < f.getNumParams(); ++i) {
            const clang::ParmVarDecl& p = *f.getParamDecl(i);
            if (!p.hasDefaultArg() || p.hasUnparsedDefaultArg()) continue;
            Declaration::Default one{i, "", {}};
            const clang::Expr* const e = p.hasUninstantiatedDefaultArg() ? p.getUninstantiatedDefaultArg() : p.getDefaultArg();
            if (!e) continue;
            const clang::CharSourceRange at = clang::Lexer::makeFileCharRange(clang::CharSourceRange::getTokenRange(e->getSourceRange()), ast_.getSourceManager(), ast_.getLangOpts());
            if (at.isValid()) one.written = clang::Lexer::getSourceText(at, ast_.getSourceManager(), ast_.getLangOpts()).str();
            if (!p.hasUninstantiatedDefaultArg()) one.value = value_of(ast_, e);
            all.push_back(one);
        }
        return all;
    }

    void add(Declaration::Kind kind, const clang::NamedDecl& d) {
        const bool linked = kind == Declaration::Function || kind == Declaration::Variable;
        Declaration out{kind, "", "", 0, linked && d.getMostRecentDecl()->hasAttr<clang::DLLImportAttr>(), is_public(d), false, {}, {}, {}, model_of(kind, d)};
        if (const auto* e = clang::dyn_cast<clang::EnumDecl>(&d))
            if (const clang::EnumDecl* const def = e->getDefinition())
                for (const clang::EnumConstantDecl* c : def->enumerators())
                    out.constants.push_back({c->getNameAsString(), uint64_t(c->getInitVal().extOrTrunc(64).getZExtValue())});
        if (const auto* v = clang::dyn_cast<clang::VarDecl>(&d))
            if (v->getType().isConstQualified() && !v->getType().isVolatileQualified() && (by_clang() || !ReadsItsName::constant_of(v->getAnyInitializer()))) out.value = value_of(ast_, v->getAnyInitializer());
        if (const auto* f = clang::dyn_cast<clang::FunctionDecl>(&d)) out.defaults = defaults_of(*f->getMostRecentDecl());
        llvm::raw_string_ostream name(out.name);
        clang::PrintingPolicy policy(ast_.getPrintingPolicy());
        policy.UsePreferredNames = false; // libc++ asks Clang to say std::string, and the other libraries do not
        d.getNameForDiagnostic(name, policy, true);
        name.flush();
        const clang::PresumedLoc at = ast_.getSourceManager().getPresumedLoc(ast_.getSourceManager().getExpansionLoc(d.getLocation()));
        if (at.isValid()) {
            out.file = at.getFilename();
            out.line = at.getLine();
        }
        out_.declarations.push_back(out);
        out_.from.push_back(&d);
    }

    static bool is_public(const clang::Decl& d) {
        for (const clang::Decl* at = &d; at; at = clang::dyn_cast_or_null<clang::Decl>(at->getDeclContext()))
            if (is_hidden(*at)) return false;
        return true;
    }

    Result<Declaration::Model> class_model(const clang::RecordDecl& d) {
        Class& c = class_of(d);
        if (c.unnamed) return *c.unnamed;
        fill(c, d);
        if (c.unknown) return *c.unknown;
        Declaration::Model m;
        m.record = c.record;
        m.type = context_.record(c.record);
        return m;
    }

    Result<Declaration::Model> enum_model(const clang::EnumDecl& d) {
        const Result<const Enum*> known = enum_of(d);
        if (!known) return known.error();
        Declaration::Model m;
        m.enumeration = *known;
        m.type = context_.enumeration(*known);
        return m;
    }

    // Clang gives `typedef const struct {...} X;` and `typedef struct {...} X[2];` no name, and then nothing that has it in its type can be
    // linked with. cl names it, after X or in a way of its own.
    bool only_cl_links(const clang::ValueDecl& d) const {
        const clang::Linkage of_type = d.getType()->getLinkage();
        return microsoft() && !by_clang() && d.hasExternalFormalLinkage() && !d.isExternallyVisible() && (of_type == clang::Linkage::None || of_type == clang::Linkage::VisibleNone);
    }
    static Error linked_by_cl() { return unsupported("something with a class without a name in its type, which cl links with all the same"); }
    static Error never_defined() { return unsupported("something that each source file has for itself, and that the headers never define"); }

    Result<Declaration::Model> function_model(const clang::FunctionDecl& d) {
        if (only_cl_links(d)) return linked_by_cl();
        const Result<const Function*> f = function_of(d);
        if (!f) return f.error();
        if (d.isConsteval()) return unsupported("a consteval function, which only exists while compiling");
        const clang::FunctionDecl* const written = d.getTemplateInstantiationPattern(false);
        if ((*f)->symbol == Symbol::InEachFile && !d.isDefined() && !d.isDefaulted() && !d.isDeleted() && !d.isPureVirtual() && !(written && written->isDefined())) return never_defined();
        std::vector<clang::QualType> values(1, d.getReturnType());
        for (const clang::ParmVarDecl* p : d.parameters()) values.push_back(p->getType());
        // Which function makes or destroys a whole object depends on the virtual bases.
        if (clang::isa<clang::CXXConstructorDecl>(d) || clang::isa<clang::CXXDestructorDecl>(d))
            values.push_back(ast_.getRecordType(clang::cast<clang::CXXRecordDecl>(d.getParent())));
        for (clang::QualType t : values) {
            if (const Error* why = by_value(t)) return because(t, *why);
            if (odd_align(t) || aligned_alias(t)) return unsupported("a value passed as '" + t.getAsString() + "', a typedef with an alignment of its own");
        }
        if (is_of_library(d))
            for (const clang::QualType t : values) complete_named(t);
        Declaration::Model m;
        m.function = *f;
        return m;
    }

    Result<Declaration::Model> variable_model(const clang::VarDecl& d) {
        if (only_cl_links(d)) return linked_by_cl();
        const Result<const Variable*> v = variable_of(d);
        if (!v) return v.error();
        const clang::VarDecl* const written = d.getTemplateInstantiationPattern();
        if ((*v)->symbol == Symbol::InEachFile && !d.getDefinition() && !d.getActingDefinition() && !d.getAnyInitializer() && !(written && written->getDefinition())) return never_defined();
        if (const Error* why = by_value(d.getType())) return because(d.getType(), *why);
        if (odd_align(d.getType()) || aligned_alias(d.getType())) return unsupported("a variable of a typedef with an alignment of its own");
        if (is_of_library(d)) complete_named(d.getType());
        Declaration::Model m;
        m.variable = *v;
        return m;
    }

    Result<Declaration::Model> typedef_model(const clang::TypedefNameDecl& d) {
        if (d.isInvalidDecl()) return invalid("Clang found a mistake in it");
        const clang::QualType t = ast_.getTypedefType(&d);
        const Result<QualType> known = type(t);
        if (!known) return known.error();
        if (const Error* why = by_value(t)) return because(t, *why);
        // For Microsoft's ABI also one that the type has anyway: it counts under #pragma pack, which the type alone does not say.
        if (odd_align(t) || aligned_alias(t) || (microsoft() && typedef_align(t).outermost)) return unsupported("a typedef with an alignment of its own");
        Declaration::Model m;
        m.type = *known;
        return m;
    }

    void visit(const clang::DeclContext* dc) {
        // By hand: working something out can add declarations behind the one that is looked at.
        for (const clang::Decl* d = dc->decls_begin() == dc->decls_end() ? nullptr : *dc->decls_begin(); d; d = d->getNextDeclInContext()) visit(*d);
    }

    // What a template was used for so far.
    template <class Template, class Visit> void each_made(const Template& t, Visit visit) {
        typedef typename std::remove_reference<decltype(**t.spec_begin())>::type Made;
        std::vector<const Made*> all;
        for (const Made* one : const_cast<Template&>(t).specializations()) all.push_back(one);
        for (const Made* one : all) visit(*one);
    }

    void visit(const clang::Decl& d) {
        if (const auto* f = clang::dyn_cast<clang::FriendDecl>(&d)) {
            if (f->getFriendDecl()) visit(*f->getFriendDecl());
            return;
        }
        if (clang::isa<clang::NamespaceDecl>(d) || clang::isa<clang::LinkageSpecDecl>(d) || clang::isa<clang::ExportDecl>(d))
            return visit(clang::dyn_cast<clang::DeclContext>(&d));
        if (d.isImplicit() || ast_.getSourceManager().isWrittenInBuiltinFile(d.getLocation())) return; // Clang's own, and what parse.cpp puts in front
        const auto* named = clang::dyn_cast<clang::NamedDecl>(&d);
        if (const auto* t = clang::dyn_cast<clang::TemplateDecl>(&d)) {
            if (d.getDeclContext()->isDependentContext()) return;
            if (clang::isa<clang::FunctionTemplateDecl>(d) && clang::isa<clang::CXXDeductionGuideDecl>(t->getTemplatedDecl())) return;
            find(Declaration::Template, *t);
            const auto* canonical = d.getCanonicalDecl();
            if (!walked_.insert(canonical).second) return;
            const auto visit_made = [&](const clang::Decl& made) { visit(made); };
            if (const auto* c = clang::dyn_cast<clang::ClassTemplateDecl>(canonical)) each_made(*c, visit_made);
            if (const auto* f = clang::dyn_cast<clang::FunctionTemplateDecl>(canonical)) each_made(*f, visit_made);
            if (const auto* v = clang::dyn_cast<clang::VarTemplateDecl>(canonical)) each_made(*v, visit_made);
            return;
        }
        if (clang::isa<clang::ClassTemplatePartialSpecializationDecl>(d) || clang::isa<clang::VarTemplatePartialSpecializationDecl>(d)) {
            if (!d.getDeclContext()->isDependentContext()) find(Declaration::Template, *named);
            return;
        }
        if (const auto* r = clang::dyn_cast<clang::RecordDecl>(&d)) {
            if (r->isDependentContext()) return;
            find(Declaration::Class, *r);
            if (r->isThisDeclarationADefinition() && !left_closed_.count(r) && walked_.insert(r).second) visit(static_cast<const clang::DeclContext*>(r));
            return;
        }
        if (d.getDeclContext()->isDependentContext() || d.getLexicalDeclContext()->isDependentContext()) return;
        if (clang::isa<clang::EnumDecl>(d)) return find(Declaration::Enumeration, *named);
        if (clang::isa<clang::TypedefNameDecl>(d)) return find(Declaration::Typedef, *named);
        if (const auto* f = clang::dyn_cast<clang::FunctionDecl>(&d)) {
            if (!clang::isa<clang::CXXDeductionGuideDecl>(d) && !f->isDependentContext()) find(Declaration::Function, *f);
            return;
        }
        if (clang::isa<clang::DecompositionDecl>(d) || clang::isa<clang::MSPropertyDecl>(d)) return find(Declaration::Other, *named);
        if (clang::isa<clang::VarDecl>(d)) return find(Declaration::Variable, *named);
        // The rest declares nothing of its own: fields and enumerators belong to their class, `using`, static_assert, `public:`...
    }
};

} // namespace

std::vector<clang::SourceRange> readers_of_their_name(clang::ASTContext& ast) {
    class Find : public clang::RecursiveASTVisitor<Find> {
    public:
        std::vector<clang::SourceRange> all;
        bool VisitFunctionDecl(clang::FunctionDecl* f) {
            if (f->doesThisDeclarationHaveABody() && ReadsItsName::result_of(*f)) all.push_back(f->getSourceRange());
            return true;
        }
    } find;
    find.TraverseDecl(ast.getTranslationUnitDecl());
    return find.all;
}

void read_declarations(Context& context, const std::vector<Message>& said, Parsed& parsed) {
    Reader(context, said, parsed).all();
}

bool is_hidden(const clang::Decl& d) {
    const auto* const tag = clang::dyn_cast<clang::TagDecl>(&d);
    return (tag ? access_of(*tag) : access_of(d.getAccess())) != Access::Public;
}

} // namespace linkrule
