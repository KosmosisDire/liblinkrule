// Starts Clang for the target that was asked for, on one file that includes the headers.
#include <memory>

#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/Stack.h>
#include <clang/Basic/TargetInfo.h>
#include <clang/Basic/Version.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/CompilerInvocation.h>
#include <clang/Frontend/FrontendAction.h>
#include <clang/Frontend/Utils.h>
#include <clang/Lex/PreprocessorOptions.h>
#include <clang/Sema/Sema.h>
#include <clang/Sema/SemaConsumer.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/thread.h>

#include "headers/clang_version.hpp"
#include "headers/reader.hpp"

namespace linkrule {

namespace {
const char* const kFile = "linkrule-headers";

class Messages : public clang::DiagnosticConsumer {
public:
    std::vector<Message> all;

    void HandleDiagnostic(clang::DiagnosticsEngine::Level level, const clang::Diagnostic& info) override {
        DiagnosticConsumer::HandleDiagnostic(level, info); // counts them
        if (level < clang::DiagnosticsEngine::Warning) return;
        llvm::SmallString<200> what;
        info.FormatDiagnostic(what);
        std::string where;
        if (info.hasSourceManager() && info.getLocation().isValid()) {
            const clang::PresumedLoc at = info.getSourceManager().getPresumedLoc(info.getLocation());
            if (at.isValid()) where = std::string(at.getFilename()) + ":" + std::to_string(at.getLine()) + ":" + std::to_string(at.getColumn()) + ": ";
        }
        // __malloc__(free, 1) is GCC's from version 11 on, whose C library uses it. It says nothing about the binary interface.
        const bool harmless = what == "'__malloc__' attribute takes no arguments";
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

Result<std::vector<std::string>> arguments(const HeaderRequest& request) {
    const Target& t = request.target;
    const Result<std::string> name = triple(t);
    if (!name) return name.error();
    std::vector<std::string> args = {"clang++", request.c ? "-xc" : "-xc++", "-fsyntax-only", "--target=" + *name, "--no-default-config", "-nostdlibinc", "-ferror-limit=0"};
    if (!request.c) args.push_back("-std=c++" + std::to_string(t.cxx_std));
    const std::string version = std::to_string(t.compiler_major) + "." + std::to_string(t.compiler_minor);
    if (t.compiler == Compiler::Msvc) args.push_back("-fms-compatibility-version=" + version);
    if (t.compiler == Compiler::Gcc) args.push_back("-fgnuc-version=" + version);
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
    if (request.c && t.compiler == Compiler::Gcc && t.compiler_major >= 7) { // words of the language there, which Clang does not know
        const bool x87 = t.arch == Arch::X86_64 || t.arch == Arch::X86;
        for (const char* same : {"_Float32=float", "_Float64=double", "_Float32x=double", "_Float64x=long double"}) args.push_back(std::string("-D") + same);
        args.push_back(std::string("-D_Float128=") + (x87 ? "__float128" : "long double"));
    }
    each("-D", request.defines);
    args.insert(args.end(), request.flags.begin(), request.flags.end());
    args.push_back(kFile);
    return args;
}

// A flag can change what the core takes from the target alone.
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

typedef std::function<void(clang::Sema&)> Reader;

class Consumer : public clang::SemaConsumer {
public:
    explicit Consumer(const Reader& read) : read_(read) {}
    void InitializeSema(clang::Sema& sema) override { sema_ = &sema; }
    void ForgetSema() override { sema_ = nullptr; }
    void HandleTranslationUnit(clang::ASTContext&) override { read_(*sema_); }

private:
    const Reader& read_;
    clang::Sema* sema_ = nullptr;
};

class Action : public clang::ASTFrontendAction {
public:
    explicit Action(const Reader& read) : read_(read) {}
    std::unique_ptr<clang::ASTConsumer> CreateASTConsumer(clang::CompilerInstance&, llvm::StringRef) override {
        return std::make_unique<Consumer>(read_);
    }

private:
    const Reader& read_;
};
} // namespace

Result<Headers> read_headers(Context& context, const HeaderRequest& request, const std::function<void(const Parsed&)>& look) {
    const Result<std::vector<std::string>> args = arguments(request);
    if (!args) return args.error();
    std::vector<const char*> words;
    for (const std::string& a : *args) words.push_back(a.c_str());

    Headers out;
    Messages messages;
    const auto failed = [&](const std::string& what) {
        return invalid(what + (messages.all.empty() ? "" : ": " + messages.all.front().text));
    };
    clang::CreateInvocationOptions how;
    how.Diags = diagnostics_for(messages);
    std::shared_ptr<clang::CompilerInvocation> invocation = clang::createInvocation(words, how);
    if (!invocation || messages.getNumErrors()) return failed("Clang does not take these flags");
    const std::string source = source_of(request);
    invocation->getPreprocessorOpts().addRemappedFile(kFile, llvm::MemoryBuffer::getMemBufferCopy(source, kFile).release());

    bool read = false;
    std::string contradicts;
    const Reader reader = [&](clang::Sema& sema) {
        contradicts = contradiction(sema.Context, request.target);
        if (!contradicts.empty()) return;
        for (const auto* paths : {&request.include_paths, &request.cxx_library_paths, &request.system_include_paths})
            for (const std::string& path : *paths) // Clang takes the next header of the same name without a word
                if (!llvm::sys::fs::is_directory(path)) out.messages.push_back({false, "there is no folder '" + path + "' to look for headers in"});
        out.messages.insert(out.messages.end(), messages.all.begin(), messages.all.end()); // what comes later is about our own questions
        Parsed parsed{sema, {}, {}};
        read_declarations(context, messages.all, parsed);
        if (look) look(parsed);
        out.declarations = std::move(parsed.declarations);
        read = true;
    };
    clang::CompilerInstance compiler;
    compiler.setInvocation(invocation);
    create_diagnostics(compiler, messages);
    Action action(reader);
    // Clang needs more stack than a thread has on Windows, and more than a caller will know of.
    llvm::thread with_room(std::optional<unsigned>(unsigned(clang::DesiredStackSize)), [&] { compiler.ExecuteAction(action); });
    with_room.join();
    if (!contradicts.empty()) return invalid("the flags change " + contradicts + ", which Target cannot say");
    if (!read) return failed("Clang could not start");
    return out;
}

Result<Headers> read_headers(Context& context, const HeaderRequest& request) { return read_headers(context, request, nullptr); }

} // namespace linkrule
