// Starts Clang for the target that was asked for, on one file that includes the headers.
#include <algorithm>
#include <map>
#include <memory>
#include <set>

#include <clang/Basic/Attributes.h>
#include <clang/Basic/Builtins.h>
#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/Stack.h>
#include <clang/Basic/TargetInfo.h>
#include <clang/Basic/Version.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/CompilerInvocation.h>
#include <clang/Frontend/FrontendAction.h>
#include <clang/Frontend/Utils.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Lex/PreprocessorOptions.h>
#include <clang/Sema/Scope.h>
#include <clang/Sema/Sema.h>
#include <clang/Sema/SemaConsumer.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/thread.h>

#include "headers/attributes.hpp"
#include "headers/clang_version.hpp"
#include "headers/gcc_macros.hpp"
#include "headers/reader.hpp"
#include "headers/watched_files.hpp"

namespace linkrule {

namespace {
// The attribute __assume__ of GCC under a name that no Clang knows: it says nothing to a linker, and that of Clang 18 wants a text.
const char* const kAssume = "linkrule_assume";

// In a folder that cannot exist, or `#include "x.h"` would first look beside it.
const char* const kFile = "<linkrule>/headers";

class Messages : public clang::DiagnosticConsumer {
public:
    std::vector<Message> all;
    std::map<size_t, clang::SourceLocation> errors; // where, by their place in `all`

    void HandleDiagnostic(clang::DiagnosticsEngine::Level level, const clang::Diagnostic& info) override {
        DiagnosticConsumer::HandleDiagnostic(level, info); // counts them
        if (level < clang::DiagnosticsEngine::Warning) return;
        llvm::SmallString<200> what;
        info.FormatDiagnostic(what);
        if (what.str().contains(kAssume)) return;
        std::string where;
        if (info.hasSourceManager() && info.getLocation().isValid()) {
            const clang::PresumedLoc at = info.getSourceManager().getPresumedLoc(info.getLocation());
            if (at.isValid()) where = std::string(at.getFilename()) + ":" + std::to_string(at.getLine()) + ":" + std::to_string(at.getColumn()) + ": ";
        }
        // __malloc__(free, 1) is GCC's from version 11 on, whose C library uses it. It says nothing about the binary interface.
        const bool harmless = what == "'__malloc__' attribute takes no arguments";
        if (level >= clang::DiagnosticsEngine::Error && info.hasSourceManager()) errors[all.size()] = info.getSourceManager().getExpansionLoc(info.getLocation());
        all.push_back(Message{level >= clang::DiagnosticsEngine::Error && !harmless, where + std::string(what.str())});
    }
};

Result<std::string> triple(const Target& t) {
    std::string arch;
    switch (t.arch) {
    case Arch::X86_64: arch = "x86_64"; break;
    case Arch::AArch64: arch = t.os == OS::MacOS || t.os == OS::IOS ? "arm64" : "aarch64"; break;
    case Arch::Wasm32: arch = "wasm32"; break;
    case Arch::X86: arch = "i686"; break;
    case Arch::Arm: arch = "armv7"; break;
    case Arch::RiscV64: arch = "riscv64"; break;
    }
    const std::string arm = t.arch == Arch::Arm ? "eabihf" : "";
    switch (t.os) {
    case OS::Windows: return arch + (t.env == Env::Gnu ? "-w64-mingw32" : "-pc-windows-msvc");
    case OS::Linux: return arch + (t.env == Env::Musl ? "-linux-musl" : "-linux-gnu") + arm;
    case OS::MacOS: return arch + "-apple-macos12";
    case OS::Android: return arch + "-linux-android" + (t.arch == Arch::Arm ? "eabi24" : "24");
    case OS::IOS: return arch + "-apple-ios15";
    case OS::Wasi: return arch + "-wasi";
    }
    return unsupported("Clang has no name for this target");
}

std::string source_of(const HeaderRequest& request) {
    std::string text;
    for (const std::string& h : request.headers) {
        const bool quoted = !h.empty() && (h[0] == '<' || h[0] == '"');
        text += "#include " + (quoted ? h : "<" + h + ">") + "\n";
    }
    return text + "#line 1 \"code\"\n" + request.code + "\n";
}

// What GCC knows and Clang does not. In C++ from version 13 on a class in the place of each _Float32 and the like, which glibc uses without
// declaring them, keeps the headers around them readable; the reader declines what has one. In C a builtin has no value here: where one is
// needed, as in the size of an array, that is an error.
std::string first_for_gcc(const HeaderRequest& request) {
    if (request.target.compiler != Compiler::Gcc) return "";
    std::string text;
    for (const GccBuiltin& b : kGccBuiltins) {
        const std::string head = std::string("int ") + b.name + "(" + b.takes + " x)";
        text += request.c ? head + ";\n" : "constexpr " + head + " noexcept { return " + b.by + "(x); }\n";
    }
    for (const GccVector& v : kGccArm64Vectors)
        if (request.target.arch == Arch::AArch64 && v.gcc <= request.target.compiler_major)
            text += std::string("typedef __attribute__((neon_") + (v.poly ? "poly" : "") + "vector_type(" + std::to_string(v.count) + "))) " + v.element + (request.target.os == OS::Windows && llvm::StringRef(v.element).ends_with("long") ? " long " : " ") + v.name + ";\n";
    if (request.c || request.target.compiler_major < 13) return text;
    for (const GccFloat& f : kGccFloats)
        text += "struct __attribute__((annotate(\"" + std::string(kOnlyGccHasIt) + "\"))) " + f.name + " { " + f.name + "() = default; constexpr " + f.name +
                "(long double x) : value(x) {} constexpr operator long double() const { return value; } long double value; };\n";
    return text;
}

// cl says 199711 for every standard, unless /Zc:__cplusplus is given: then the request defines it, which comes behind this.
std::string as_cl(std::string clangs) {
    const std::string line = "#define __cplusplus ";
    const size_t at = clangs.find(line);
    if (at != std::string::npos) clangs.replace(at, clangs.find('\n', at) - at, line + "199711L");
    // cl has none, and headers ask with #ifdef: Abseil then puts enable_if on functions, others trivial_abi on classes. Neither Clang's own
    // headers nor Microsoft's library needs it.
    return clangs.insert(std::min(clangs.find("# 1 \"<command line>\""), clangs.size()), "#undef __has_attribute\n");
}

// Only what cannot change an answer of the core, beside -D and -U, which the headers themselves ask about. What the others change is said in
// Target, or cannot be said, and then nobody would notice.
Result<bool> check_flags(const std::vector<std::string>& flags) {
    for (size_t i = 0; i < flags.size(); ++i) {
        const llvm::StringRef flag(flags[i]);
        const bool linker = flag.starts_with("-Wl,") || flag.starts_with("-Wa,") || flag.starts_with("-Wp,");
        if (flag == "-w" || (flag.starts_with("-W") && !linker)) continue;
        if (flag == "-D" || flag == "-U" || flag == "-I" || flag == "-include") {
            if (++i == flags.size()) return invalid("the flag '" + flag.str() + "' needs a word behind it");
            continue;
        }
        if (flag.starts_with("-D") || flag.starts_with("-U") || (flag.starts_with("-I") && flag != "-I-")) continue;
        return unsupported("the flag '" + flag.str() + "': only -D, -U, -I, -include and -W... are taken. What changes the binary interface belongs in Target, if it can be said at all");
    }
    return true;
}

Result<std::vector<std::string>> arguments(const HeaderRequest& request) {
    const Result<bool> fine = check_flags(request.flags);
    if (!fine) return fine.error();
    const Target& t = request.target;
    const Result<std::string> name = triple(t);
    if (!name) return name.error();
    std::vector<std::string> args = {"clang++", request.c ? "-xc" : "-xc++", "-fsyntax-only", "--target=" + *name, "--no-default-config", "-nostdlibinc", "-ferror-limit=0"};
    const std::string year = std::to_string(100 + (request.c ? request.c_std : t.cxx_std)).substr(1);
    args.push_back((request.c ? "-std=gnu" : "-std=c++") + year);
    const std::string version = std::to_string(t.compiler_major) + "." + std::to_string(t.compiler_minor);
    if (t.compiler == Compiler::Msvc) args.push_back("-fms-compatibility-version=" + version);
    if (t.compiler == Compiler::Gcc) args.push_back("-fgnuc-version=" + version);
    // A constexpr function that Clang can never work out: GCC can, where it knows a builtin's value that Clang does not (Qt's qRound on arm64), and
    // the compiler of the library took it. Where Clang needs the value, it still says so.
    if (t.compiler == Compiler::Gcc || t.compiler == Compiler::Msvc) args.push_back("-Wno-invalid-constexpr");
    // Said for every compiler: Clang's own default depends on its version, and headers ask by __cpp_sized_deallocation (Abseil's TrivialDeleter has a
    // field then). libstdc++'s new_allocator.h is an error if the macro is there and Clang does not do it.
    if (!request.c) {
        const Result<AbiFacts> facts = facts_for(t);
        if (!facts) return facts.error();
        args.push_back(facts->has_sized_delete ? "-fsized-deallocation" : "-fno-sized-deallocation");
    }
    const std::string own = request.clang_headers.empty() ? LINKRULE_CLANG_HEADERS : request.clang_headers;
    // Without them Clang goes on with headers of the same name from other compilers.
    if (!llvm::sys::fs::exists(own + "/include/stddef.h")) return invalid("Clang's own headers are not in '" + own + "': it has no include/stddef.h");
    args.push_back("-resource-dir");
    args.push_back(own);
    const auto each = [&](const char* flag, const std::vector<std::string>& values) {
        for (const std::string& v : values) {
            args.push_back(flag);
            args.push_back(v);
        }
    };
    each("-I", request.include_paths);
    // In front of Clang's own headers, which those of LLVM's library include, and the others behind them: Microsoft's folder and
    // that of a C library have headers of the same names that only their own compiler understands.
    for (const std::string& path : request.cxx_library_paths) args.push_back("-stdlib++-isystem" + path);
    each("-idirafter", request.system_include_paths);
    each("-D", request.defines);
    args.insert(args.end(), request.flags.begin(), request.flags.end());
    args.push_back(kFile);
    return args;
}

// The driver adds folders from the environment (CPATH, C_INCLUDE_PATH, CPLUS_INCLUDE_PATH, INCLUDE, EXTERNAL_INCLUDE...). Whatever their names
// are: only the folders of the request stay.
void forget_the_environment(clang::CompilerInvocation& invocation, const HeaderRequest& request) {
    std::set<std::string> asked(request.include_paths.begin(), request.include_paths.end());
    asked.insert(request.cxx_library_paths.begin(), request.cxx_library_paths.end());
    asked.insert(request.system_include_paths.begin(), request.system_include_paths.end());
    for (size_t i = 0; i < request.flags.size(); ++i) {
        const std::string& f = request.flags[i];
        const bool alone = f == "-D" || f == "-U" || f == "-I" || f == "-include";
        if (f == "-I") asked.insert(request.flags[i + 1]);
        else if (f.compare(0, 2, "-I") == 0) asked.insert(f.substr(2));
        i += alone;
    }
    clang::HeaderSearchOptions& search = invocation.getHeaderSearchOpts();
    const std::string own = search.ResourceDir;
    auto& all = search.UserEntries;
    all.erase(std::remove_if(all.begin(), all.end(), [&](const clang::HeaderSearchOptions::Entry& e) {
        return !asked.count(e.Path) && !llvm::StringRef(e.Path).starts_with(own);
    }), all.end());
    search.Sysroot = "/";                                       // SDKROOT
    invocation.getPreprocessorOpts().SourceDateEpoch.reset(); // SOURCE_DATE_EPOCH, which __DATE__ gives
}

// Whether Clang has the same sizes for this target as the core.
std::string contradiction(const clang::ASTContext& c, const Target& target) {
    const Result<AbiFacts> facts = facts_for(target);
    if (!facts) return ""; // the core will say so
    const clang::TargetInfo& info = c.getTargetInfo();
    const clang::LangOptions& lang = c.getLangOpts();
    const auto differ = [&](uint64_t bits, uint64_t bytes) { return bits != bytes * 8; };
    if (differ(c.getTypeSize(c.VoidPtrTy), facts->pointer_size)) return "the size of a pointer";
    if (differ(c.getTypeSize(c.LongTy), facts->long_size)) return "the size of long";
    if (differ(info.getWCharWidth(), facts->wchar_size)) return "the size of wchar_t";
    if (clang::TargetInfo::isTypeSigned(info.getWCharType()) != facts->wchar_signed) return "whether wchar_t is signed";
    if (bool(lang.CharIsSigned) != facts->char_signed) return "whether char is signed";
    if (differ(c.getTypeSize(c.LongDoubleTy), facts->long_double.size)) return "the size of long double";
    return "";
}

// Finds the attributes that Clang does not know in what it reads. It skips them with a warning, which -w or a system header keep back, and
// its tree does not have them.
class SkippedAttributes {
public:
    SkippedAttributes(const clang::Preprocessor& preprocessor, std::vector<Skipped>& all) : preprocessor_(preprocessor), all_(all) {}

    void see(const clang::Token& t) {
        const clang::SourceLocation at = preprocessor_.getSourceManager().getExpansionLoc(t.getLocation());
        if (kind_ == None && t.isOneOf(clang::tok::semi, clang::tok::l_brace, clang::tok::r_brace)) {
            for (; open_ < all_.size(); ++open_) all_[open_].last = at;
            first_ = clang::SourceLocation();
            brace_ = t.is(clang::tok::r_brace) ? at : clang::SourceLocation();
        } else if (first_.isInvalid()) {
            first_ = at;
        }
        if (kind_ == None) {
            if (t.is(clang::tok::kw___attribute)) begin(Gnu);
            else if (t.is(clang::tok::kw___declspec)) begin(Declspec);
            else if (t.is(clang::tok::l_square) && before_ == clang::tok::l_square) begin(Brackets), depth_ = 2;
        } else if (kind_ == Brackets && t.is(clang::tok::r_square) && depth_ <= 2) {
            if (--depth_ == 0) end(true);
        } else if (t.isOneOf(clang::tok::l_paren, clang::tok::l_square, clang::tok::l_brace)) {
            ++depth_;
        } else if (t.isOneOf(clang::tok::r_paren, clang::tok::r_square, clang::tok::r_brace)) {
            if (--depth_ == 0) end(kind_ != Brackets); // [[ was no attribute
        } else if (depth_ == (kind_ == Declspec ? 1 : 2)) {
            name(t);
        } else if (depth_ == 0) {
            end(false);
        }
        before_ = t.getKind();
    }
    // Whether an identifier is now the name of an attribute in __attribute__((x)).
    bool name_is_next() const { return kind_ == Gnu && depth_ == 2 && wanted_; }

private:
    enum Kind { None, Gnu, Declspec, Brackets }; // __attribute__((x)), __declspec(x), [[x]]
    struct Name {
        const clang::IdentifierInfo *scope, *name;
    };
    const clang::Preprocessor& preprocessor_;
    std::vector<Skipped>& all_;
    size_t open_ = 0; // from there on `last` is still to come
    clang::SourceLocation first_, brace_;
    Kind kind_ = None;
    int depth_ = 0;
    bool wanted_ = true, using_ = false; // the next word is a name; [[using gnu: x]]
    const clang::IdentifierInfo* using_scope_ = nullptr;
    clang::tok::TokenKind before_ = clang::tok::unknown;
    std::vector<Name> names_;

    void begin(Kind kind) {
        kind_ = kind;
        depth_ = 0;
        wanted_ = true;
        using_ = false;
        using_scope_ = nullptr;
        names_.clear();
    }
    void name(const clang::Token& t) {
        const clang::IdentifierInfo* const word = t.getIdentifierInfo();
        if (t.is(clang::tok::comma)) wanted_ = true;
        else if (kind_ == Brackets && t.is(clang::tok::kw_using)) using_ = true;
        else if (using_ && word) using_scope_ = word;
        else if (using_ && t.is(clang::tok::colon)) using_ = false;
        else if (kind_ == Brackets && t.is(clang::tok::coloncolon) && !names_.empty()) names_.back().scope = names_.back().name, names_.back().name = nullptr;
        else if (word && !names_.empty() && !names_.back().name) names_.back().name = word;
        else if (word && (wanted_ || kind_ == Declspec)) names_.push_back(Name{using_scope_, word}), wanted_ = false;
    }
    void end(bool complete) {
        for (const Name& n : names_)
            if (complete && n.name && !known(n)) skipped(n);
        kind_ = None;
    }
    bool known(const Name& n) const {
        const clang::LangOptions& lang = preprocessor_.getLangOpts();
        typedef clang::AttributeCommonInfo As;
        const As::Syntax syntax = kind_ == Gnu ? As::AS_GNU : kind_ == Declspec ? As::AS_Declspec : lang.CPlusPlus ? As::AS_CXX11 : As::AS_C23;
        return clang::hasAttribute(syntax, n.scope, n.name, preprocessor_.getTargetInfo(), lang) != 0;
    }
    void skipped(const Name& n) {
        llvm::StringRef bare = n.name->getName();
        if (bare.size() > 4 && bare.starts_with("__") && bare.ends_with("__")) bare = bare.drop_front(2).drop_back(2);
        if (bare == kAssume || is_harmless_when_skipped(bare)) return;
        Skipped s;
        s.name = (n.scope ? n.scope->getName().str() + "::" : "") + bare.str();
        s.first = first_;
        s.brace = brace_;
        all_.push_back(s);
    }
};

// `#pragma scalar_storage_order` for every class behind it.
class SkippedPragma : public clang::PragmaHandler {
public:
    explicit SkippedPragma(std::vector<Message>& said) : PragmaHandler("scalar_storage_order"), said_(said) {}
    void HandlePragma(clang::Preprocessor&, clang::PragmaIntroducer, clang::Token&) override {
        said_.push_back(Message{true, "Clang skips #pragma scalar_storage_order, which changes the order of bytes in the classes behind it"});
    }

private:
    std::vector<Message>& said_;
};

// Words of GCC that Clang reads as something else. They change behind the preprocessor, which could show it: `#ifdef`, `#` and `##`.
class GccWords : public clang::PPCallbacks {
public:
    GccWords(clang::CompilerInstance& compiler, const Target& target, std::vector<Message>& said) : compiler_(compiler), preprocessor_(compiler.getPreprocessor()), said_(said) {
        if (preprocessor_.getLangOpts().CPlusPlus || target.compiler_major < 7) return;
        const bool x87 = target.arch == Arch::X86_64 || target.arch == Arch::X86;
        for (const GccFloat& f : kGccFloats) {
            clang::IdentifierInfo* const word = preprocessor_.getIdentifierInfo(f.name);
            const bool two = f.in_c == GccFloat::LongDouble || (f.in_c == GccFloat::Quad && !x87);
            word->revertIdentifierToTokenID(two ? clang::tok::kw_long : f.in_c == GccFloat::Quad ? clang::tok::kw___float128 : f.in_c == GccFloat::Double ? clang::tok::kw_double : clang::tok::kw_float);
            floats_[word] = two;
        }
    }
    // `t` is what the parser gets next.
    void see(clang::Token& t, const SkippedAttributes& attributes) {
        if (t.isAnnotation() || t.isLiteral()) return;
        const clang::IdentifierInfo* const word = t.getIdentifierInfo();
        if (word && attributes.name_is_next() && (word->isStr("__assume__") || word->isStr("assume"))) t.setIdentifierInfo(preprocessor_.getIdentifierInfo(kAssume));
        const auto found = floats_.find(word);
        if (found != floats_.end()) {
            float_seen_ = true;
            if (found->second) { // long, and behind it
                clang::Token more = t;
                more.setIdentifierInfo(preprocessor_.getIdentifierInfo("double"));
                more.setKind(clang::tok::kw_double);
                preprocessor_.EnterToken(more, /*IsReinject=*/true);
            }
        }
        // To GCC _Float32 is another type than float. That shows only here, and matters outside of the body of a function.
        if (!floats_.empty() && t.isOneOf(clang::tok::kw__Generic, clang::tok::kw___builtin_types_compatible_p) && !(compiler_.hasSema() && compiler_.getSema().CurContext && compiler_.getSema().CurContext->isFunctionOrMethod()))
            asks_ = t.getLocation();
        if (t.is(clang::tok::semi) && asks_.isValid()) {
            const clang::PresumedLoc at = preprocessor_.getSourceManager().getPresumedLoc(asks_);
            if (float_seen_) said_.push_back(Message{true, std::string(at.getFilename()) + ":" + std::to_string(at.getLine()) + ": a question about types where _Float32 or the like is used, which are types of their own for GCC"});
            asks_ = clang::SourceLocation();
        }
    }
    // For __has_builtin, once the declarations of first_for_gcc() are read: as a builtin none could be declared.
    void FileChanged(clang::SourceLocation at, FileChangeReason, clang::SrcMgr::CharacteristicKind, clang::FileID) override {
        const bool first = preprocessor_.getSourceManager().getFileID(at) == preprocessor_.getPredefinesFileID();
        if (!first && first_seen_)
            for (const GccBuiltin& b : kGccBuiltins) preprocessor_.getIdentifierInfo(b.name)->setBuiltinID(clang::Builtin::BI__builtin_isinf_sign);
        first_seen_ |= first;
    }

private:
    clang::CompilerInstance& compiler_;
    clang::Preprocessor& preprocessor_;
    std::vector<Message>& said_;
    std::map<const clang::IdentifierInfo*, bool> floats_; // whether it is `long double`
    clang::SourceLocation asks_;
    bool float_seen_ = false, first_seen_ = false;
};

typedef std::function<void(clang::Sema&)> Reader;

class Consumer : public clang::SemaConsumer {
public:
    Consumer(const Reader& read, bool gcc) : read_(read), gcc_(gcc) {}
    void InitializeSema(clang::Sema& sema) override {
        sema_ = &sema;
        // Minus infinity is -1 for GCC and 1 for Clang, which has GCC's under another name. Clang has filled in its own by now.
        if (gcc_) sema.getPreprocessor().getIdentifierInfo("__builtin_isinf")->setBuiltinID(clang::Builtin::BI__builtin_isinf_sign);
    }
    void ForgetSema() override { sema_ = nullptr; }
    void HandleTranslationUnit(clang::ASTContext& ast) override {
        // Clang is done with the scope of the whole file by now, but what the reader has it make can still declare something there: a class that passes
        // an object through `...` inside decltype gets __builtin_trap, and Clang 18 to 20 would crash without the scope.
        clang::Scope whole(nullptr, clang::Scope::DeclScope, sema_->getDiagnostics());
        whole.setEntity(ast.getTranslationUnitDecl());
        clang::Scope* const was = sema_->TUScope;
        sema_->TUScope = &whole;
        read_(*sema_);
        sema_->TUScope = was;
    }

private:
    const Reader& read_;
    const bool gcc_;
    clang::Sema* sema_ = nullptr;
};

class Action : public clang::ASTFrontendAction {
public:
    Action(const Target& target, const Reader& read, const std::string& first, Pragmas& pragmas, std::vector<Skipped>* skipped, std::vector<Message>& said)
        : target_(target), read_(read), first_(first), pragmas_(pragmas), skipped_(skipped), said_(said) {}
    std::unique_ptr<clang::ASTConsumer> CreateASTConsumer(clang::CompilerInstance& compiler, llvm::StringRef) override {
        clang::Preprocessor& preprocessor = compiler.getPreprocessor();
        const std::string clangs = preprocessor.getPredefines();
        const clang::LangOptions& lang = compiler.getLangOpts();
        const bool gcc = target_.compiler == Compiler::Gcc;
        const std::string own = gcc ? as_gcc(clangs, !lang.CPlusPlus, target_.compiler_major, target_.cxx_std) : target_.compiler == Compiler::Msvc ? as_cl(clangs) : clangs;
        preprocessor.setPredefines((first_.empty() ? "" : "# 1 \"<built-in>\" 3\n" + first_) + own);
        if (gcc || target_.compiler == Compiler::Msvc) preprocessor.AddPragmaHandler(new SkippedPragma(said_)); // which owns it
        const std::shared_ptr<SkippedAttributes> attributes(skipped_ ? new SkippedAttributes(preprocessor, *skipped_) : nullptr);
        GccWords* const words = gcc ? new GccWords(compiler, target_, said_) : nullptr; // the preprocessor owns it
        if (words) preprocessor.addPPCallbacks(std::unique_ptr<clang::PPCallbacks>(words));
        preprocessor.setTokenWatcher([this, attributes, words](const clang::Token& t) {
            if (words && attributes) words->see(const_cast<clang::Token&>(t), *attributes); // it is the token that the parser gets
            if (attributes) attributes->see(t);
            if (t.is(clang::tok::annot_pragma_pack) || t.is(clang::tok::annot_pragma_align)) pragmas_.packs.push_back(t.getLocation());
        });
        return std::make_unique<Consumer>(read_, gcc);
    }

private:
    const Target& target_;
    const Reader& read_;
    const std::string first_; // in front of everything
    Pragmas& pragmas_;
    std::vector<Skipped>* skipped_; // null if the compiler of the library skips the same
    std::vector<Message>& said_;
};

Error failed(const std::string& what, const Messages& messages) { return invalid(what + (messages.all.empty() ? "" : ": " + messages.all.front().text)); }

// Clang on the headers and `behind` them, up to `reader`. What is given to it is filled by then.
Result<bool> start(const HeaderRequest& request, const std::string& behind, const Reader& reader, Pragmas& pragmas, std::vector<Skipped>& skipped, Messages& messages, Inputs* inputs) {
    const Result<std::vector<std::string>> args = arguments(request);
    if (!args) return args.error();
    std::vector<const char*> words;
    for (const std::string& a : *args) words.push_back(a.c_str());
    clang::CreateInvocationOptions how;
    how.Diags = diagnostics_for(messages);
    std::shared_ptr<clang::CompilerInvocation> invocation = clang::createInvocation(words, how);
    if (!invocation || messages.getNumErrors()) return failed("Clang does not take these flags", messages);
    invocation->getPreprocessorOpts().addRemappedFile(kFile, llvm::MemoryBuffer::getMemBufferCopy(source_of(request) + behind, kFile).release());

    forget_the_environment(*invocation, request);
    // In C++20 LLVM's Clang says yes to __has_feature(modules) and Apple's does not: its <arm/_types.h> asks, and __darwin_wchar_t is then
    // wchar_t in place of int.
    if (request.target.compiler == Compiler::AppleClang) invocation->getLangOpts().Modules = false;

    invocation->getDiagnosticOpts().ShowCarets = false; // or Clang writes to stderr how many errors there were
    clang::CompilerInstance compiler;
    compiler.setInvocation(invocation);
    create_diagnostics(compiler, messages);
    if (inputs) compiler.createFileManager(new WatchedFiles(*inputs));
    Action action(request.target, reader, first_for_gcc(request), pragmas, skips_the_same(request.target) ? nullptr : &skipped, messages.all);
    // Clang needs more stack than a thread has on Windows, and more than a caller will know of.
    llvm::thread with_room(std::optional<unsigned>(unsigned(clang::DesiredStackSize)), [&] { compiler.ExecuteAction(action); });
    with_room.join();
    return true;
}
} // namespace

Result<Headers> read_headers(Context& context, const HeaderRequest& request, const std::function<void(const Parsed&)>& look, Inputs* inputs) {
    Headers out;
    Messages messages;
    std::string questions; // behind the headers, the second time
    bool read = false;
    std::string contradicts;
    Pragmas pragmas;
    std::vector<Skipped> skipped;
    const Reader reader = [&](clang::Sema& sema) {
        contradicts = contradiction(sema.Context, request.target);
        if (!contradicts.empty()) return;
        for (const auto* paths : {&request.include_paths, &request.cxx_library_paths, &request.system_include_paths})
            for (const std::string& path : *paths) // Clang takes the next header of the same name without a word
                if (!llvm::sys::fs::is_directory(path)) out.messages.push_back({false, "there is no folder '" + path + "' to look for headers in"});
        const bool by_clang = request.target.compiler == Compiler::Clang || request.target.compiler == Compiler::AppleClang;
        if (!messages.errors.empty() && !by_clang)
            for (const clang::SourceRange& r : readers_of_their_name(sema.Context))
                for (const auto& e : messages.errors)
                    if (e.second.isValid() && !sema.getSourceManager().isBeforeInTranslationUnit(e.second, r.getBegin()) && !sema.getSourceManager().isBeforeInTranslationUnit(r.getEnd(), e.second))
                        messages.all[e.first].is_error = false;
        out.messages.insert(out.messages.end(), messages.all.begin(), messages.all.end()); // what comes later is about our own questions
        // cl takes only one such pragma, so what holds at the end held from there on.
        const auto forms = sema.MSPointerToMemberRepresentationMethod;
        if (forms == clang::LangOptions::PPTMK_FullGeneralityMultipleInheritance || forms == clang::LangOptions::PPTMK_FullGeneralityVirtualInheritance)
            pragmas.member_pointers = sema.ImplicitMSInheritanceAttrLoc;
        Parsed parsed{sema, request.target, pragmas, skipped, {}, {}};
        read_declarations(context, messages.all, parsed);
        const clang::SourceManager& source = sema.getSourceManager();
        for (const Skipped& s : parsed.skipped)
            if (!s.placed) out.messages.push_back({true, source.getPresumedLoc(s.first).getFilename() + (":" + std::to_string(source.getPresumedLoc(s.first).getLine())) + ": the Clang of the reader does not know the attribute " + s.name + ", and what it stands on was not found"});
        if (look) look(parsed);
        out.declarations = std::move(parsed.declarations);
        if (request.macros) out.macros = macros_of(sema, questions);
        read = true;
    };
    const Result<bool> started = start(request, "", reader, pragmas, skipped, messages, inputs);
    if (!started) return started.error();
    if (!contradicts.empty()) return unsupported("Clang has another idea of " + contradicts + " than the core for this target");
    if (!read) return failed("Clang could not start", messages);
    if (questions.empty()) return out;
    // Many are no expressions, so there are errors, and they would be in the way of what the headers themselves declare.
    Messages of_macros;
    const Result<bool> again = start(request, questions, [&](clang::Sema& sema) { read_macros(sema, out.macros); }, pragmas, skipped, of_macros, inputs);
    if (!again) return again.error();
    return out;
}

Result<Headers> read_headers(Context& context, const HeaderRequest& request, const std::string& saved) {
    if (saved.empty()) return read_headers(context, request, nullptr, nullptr);
    if (std::optional<Headers> loaded = load(context, request, saved)) return std::move(*loaded);
    Inputs inputs;
    Result<Headers> read = read_headers(context, request, nullptr, &inputs);
    if (read && !read->has_errors() && !inputs.changed && !save(*read, request, inputs, saved)) read->messages.push_back({false, "could not write '" + saved + "'"});
    return read;
}

} // namespace linkrule
