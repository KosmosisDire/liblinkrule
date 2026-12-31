// What a constant expression in the headers comes to: default arguments, constants and macros.
#include <algorithm>
#include <map>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Lex/MacroInfo.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Sema/Sema.h>

#include "headers/reader.hpp"

namespace linkrule {

namespace {
const char* const kMacro = "linkrule_macro_";

// Whether a macro can stand between parentheses and leave what is behind them alone, with every macro that it mentions.
class Expressions {
public:
    explicit Expressions(clang::Preprocessor& preprocessor) : preprocessor_(preprocessor) {}
    bool can_be(const clang::MacroInfo& m) {
        const auto known = known_.emplace(&m, true); // true while it is looked at: a macro does not expand in itself
        if (!known.second) return known.first->second;
        int open = 0;
        bool fine = true;
        for (const clang::Token& t : m.tokens()) {
            open += t.isOneOf(clang::tok::l_paren, clang::tok::l_square) - t.isOneOf(clang::tok::r_paren, clang::tok::r_square);
            fine &= open >= 0 && !t.isOneOf(clang::tok::l_brace, clang::tok::r_brace, clang::tok::semi);
            const clang::IdentifierInfo* const name = t.getIdentifierInfo();
            if (!name) continue;
            fine &= name->getName() != "_Pragma" && name->getName() != "__pragma";
            if (const clang::MacroInfo* other = preprocessor_.getMacroInfo(name)) fine &= can_be(*other);
        }
        return known_[&m] = fine && open == 0;
    }

private:
    clang::Preprocessor& preprocessor_;
    std::map<const clang::MacroInfo*, bool> known_;
};
} // namespace

Value value_of(const clang::ASTContext& ast, const clang::Expr* e) {
    Value v;
    if (!e || e->isInstantiationDependent() || e->containsErrors()) return v;
    e = e->IgnoreParens();
    if (const auto* whole = clang::dyn_cast<clang::ExprWithCleanups>(e)) e = whole->getSubExpr();
    if (const auto* made = clang::dyn_cast<clang::MaterializeTemporaryExpr>(e)) e = made->getSubExpr(); // for `const int& i = 1`
    const auto text = [&](const clang::StringLiteral& s) {
        v.kind = Value::String;
        v.text = s.getBytes().str();
        v.size = s.getCharByteWidth();
    };
    if (const auto* s = clang::dyn_cast<clang::StringLiteral>(e->IgnoreParenImpCasts())) return text(*s), v;
    clang::Expr::EvalResult result;
    if (e->getType()->isVoidType() || !e->EvaluateAsRValue(result, ast) || result.HasSideEffects) return v;
    const clang::APValue& is = result.Val;
    if (is.isLValue()) {
        const auto* literal = clang::dyn_cast_or_null<clang::StringLiteral>(is.getLValueBase().dyn_cast<const clang::Expr*>());
        if (literal && is.getLValueOffset().isZero()) return text(*literal), v;
        if (is.getLValueBase() || !(e->getType()->isAnyPointerType() || e->getType()->isNullPtrType())) return v;
        v.kind = Value::Address;
        v.integer = uint64_t(is.getLValueOffset().getQuantity());
    } else if (is.isInt() && is.getInt().getBitWidth() <= 64) {
        v.kind = Value::Integer;
        v.integer = uint64_t(is.getInt().extOrTrunc(64).getZExtValue());
        v.is_signed = is.getInt().isSigned();
    } else if (is.isFloat()) {
        llvm::APFloat number = is.getFloat();
        bool loses = false;
        number.convert(llvm::APFloat::IEEEdouble(), llvm::APFloat::rmNearestTiesToEven, &loses);
        v.kind = Value::Floating;
        v.floating = number.convertToDouble();
    } else return v;
    v.size = unsigned(ast.getTypeSizeInChars(e->getType()).getQuantity());
    return v;
}

// `#define LIST 1, 2` is a list, and only the parentheses that read_macros() needs make it an expression with the value 2. `(1, 2)` is one.
static bool is_list(const clang::Expr* e) {
    const auto* ours = clang::dyn_cast_or_null<clang::ParenExpr>(e ? e->IgnoreImpCasts() : nullptr);
    const auto* comma = ours ? clang::dyn_cast<clang::BinaryOperator>(ours->getSubExpr()->IgnoreImpCasts()) : nullptr;
    return comma && comma->isCommaOp();
}

std::vector<Macro> macros_of(clang::Sema& sema, std::string& questions) {
    clang::Preprocessor& preprocessor = sema.getPreprocessor();
    const clang::SourceManager& source = sema.getSourceManager();
    std::vector<std::pair<const clang::IdentifierInfo*, const clang::MacroInfo*>> all;
    for (const auto& m : preprocessor.macros()) {
        const clang::MacroInfo* const is = preprocessor.getMacroInfo(m.first);
        if (!is || is->isBuiltinMacro() || is->isFunctionLike() || !is->getNumTokens()) continue;
        const clang::SourceLocation at = is->getDefinitionLoc();
        if (at.isInvalid() || source.isWrittenInBuiltinFile(at) || source.isWrittenInCommandLineFile(at)) continue;
        all.push_back({m.first, is});
    }
    std::sort(all.begin(), all.end(), [&](const auto& a, const auto& b) { return source.isBeforeInTranslationUnit(a.second->getDefinitionLoc(), b.second->getDefinitionLoc()); });
    Expressions expressions(preprocessor);
    std::vector<Macro> out;
    for (const auto& m : all) {
        Macro one;
        one.name = m.first->getName().str();
        const clang::PresumedLoc at = source.getPresumedLoc(m.second->getDefinitionLoc());
        one.file = at.isValid() ? at.getFilename() : "";
        one.line = at.isValid() ? at.getLine() : 0;
        for (const clang::Token& t : m.second->tokens()) one.written += (t.hasLeadingSpace() && !one.written.empty() ? " " : "") + preprocessor.getSpelling(t);
        if (expressions.can_be(*m.second)) questions += "static const __auto_type " + (kMacro + std::to_string(out.size())) + " = (" + one.name + ");\n";
        out.push_back(one);
    }
    return out;
}

void read_macros(clang::Sema& sema, std::vector<Macro>& macros) {
    for (const clang::Decl* d : sema.Context.getTranslationUnitDecl()->decls()) {
        const auto* v = clang::dyn_cast<clang::VarDecl>(d);
        if (!v || !v->getIdentifier() || !v->getName().starts_with(kMacro) || v->isInvalidDecl() || is_list(v->getInit())) continue;
        size_t at = macros.size();
        if (!v->getName().substr(llvm::StringRef(kMacro).size()).getAsInteger(10, at) && at < macros.size()) macros[at].value = value_of(sema.Context, v->getInit());
    }
}

} // namespace linkrule
