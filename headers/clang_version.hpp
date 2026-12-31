// What Clang 18 and Clang 20 write differently. The only place in the headers module that looks at Clang's version.
#pragma once
#include <clang/AST/Attr.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Mangle.h>
#include <clang/AST/VTableBuilder.h>
#include <clang/Basic/Version.h>
#include <clang/Frontend/CompilerInstance.h>
#include <llvm/Support/VirtualFileSystem.h>

#include "linkrule/target.hpp"

namespace linkrule {

// Whether what this Clang skips is skipped by the Clang of the target as well. A newer one may know it, and so may Apple's, which has its own.
inline bool skips_the_same(const Target& t) { return t.compiler == Compiler::Clang && t.compiler_major <= CLANG_VERSION_MAJOR; }

inline unsigned bit_width_of(const clang::FieldDecl& f) {
#if CLANG_VERSION_MAJOR >= 20
    return f.getBitWidthValue();
#else
    return f.getBitWidthValue(f.getASTContext());
#endif
}

// The computer's files, where every question whether one is there comes as status(), or by opening it.
class RealFiles : public llvm::vfs::ProxyFileSystem {
public:
    RealFiles() : ProxyFileSystem(llvm::vfs::getRealFileSystem()) {}
#if CLANG_VERSION_MAJOR >= 20
    bool exists(const llvm::Twine& path) override { return FileSystem::exists(path); }
#endif
};

inline llvm::IntrusiveRefCntPtr<clang::DiagnosticsEngine> diagnostics_for(clang::DiagnosticConsumer& consumer) {
#if CLANG_VERSION_MAJOR >= 20
    return clang::CompilerInstance::createDiagnostics(*llvm::vfs::getRealFileSystem(), new clang::DiagnosticOptions, &consumer, false);
#else
    return clang::CompilerInstance::createDiagnostics(new clang::DiagnosticOptions, &consumer, false);
#endif
}

inline void create_diagnostics(clang::CompilerInstance& compiler, clang::DiagnosticConsumer& consumer) {
#if CLANG_VERSION_MAJOR >= 20
    compiler.createDiagnostics(*llvm::vfs::getRealFileSystem(), &consumer, false);
#else
    compiler.createDiagnostics(&consumer, false);
#endif
}

inline void mangle_thunk(clang::MangleContext& mangler, clang::GlobalDecl d, const clang::ThunkInfo& thunk, llvm::raw_ostream& out) {
    const auto* dtor = clang::dyn_cast<clang::CXXDestructorDecl>(d.getDecl());
#if CLANG_VERSION_MAJOR >= 20
    if (dtor) mangler.mangleCXXDtorThunk(dtor, d.getDtorType(), thunk, true, out);
    else mangler.mangleThunk(clang::cast<clang::CXXMethodDecl>(d.getDecl()), thunk, true, out);
#else
    if (dtor) mangler.mangleCXXDtorThunk(dtor, d.getDtorType(), thunk.This, out);
    else mangler.mangleThunk(clang::cast<clang::CXXMethodDecl>(d.getDecl()), thunk, out);
#endif
}

// `A` of `template <class T = A>`.
inline clang::QualType default_of(const clang::TemplateTypeParmDecl& p) {
#if CLANG_VERSION_MAJOR >= 20
    return p.getDefaultArgument().getArgument().getAsType();
#else
    return p.getDefaultArgument();
#endif
}

// The attributes for is_harmless() in attributes.hpp that Clang 18 does not have.
inline bool is_harmless_and_new(clang::attr::Kind kind) {
#if CLANG_VERSION_MAJOR >= 20
    switch (kind) {
    case clang::attr::Allocating:
    case clang::attr::Blocking:
    case clang::attr::CoroAwaitElidable:
    case clang::attr::CoroAwaitElidableArgument:
    case clang::attr::CountedByOrNull:
    case clang::attr::ExplicitInit:
    case clang::attr::LifetimeCaptureBy:
    case clang::attr::NoConvergent:
    case clang::attr::NoSpecializations:
    case clang::attr::NoTrivialAutoVarInit:
    case clang::attr::NonAllocating:
    case clang::attr::NonBlocking:
    case clang::attr::SizedBy:
    case clang::attr::SizedByOrNull:
    case clang::attr::VTablePointerAuthentication: return true; // Clang gives it to std::type_info itself; only arm64e, which nobody can ask for here, signs pointers
    default: return false;
    }
#else
    (void)kind;
    return false;
#endif
}

} // namespace linkrule
