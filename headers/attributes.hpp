// What each attribute of Clang means for a declaration that is only linked with. What is not listed is a reason to decline, so an
// attribute that a newer Clang adds is one until somebody has looked at it.
#pragma once
#include "clang_version.hpp"
#include <clang/AST/Attr.h>
#include <llvm/ADT/StringSet.h>

namespace linkrule {

// The reader looks at these itself, or Clang puts what they say into the type, where the reader finds it.
inline bool is_read(clang::attr::Kind kind) {
    switch (kind) {
    case clang::attr::AbiTag:
    case clang::attr::AlignMac68k:
    case clang::attr::Aligned:
    case clang::attr::Annotate:
    case clang::attr::AsmLabel:
    case clang::attr::CPUDispatch:
    case clang::attr::CPUSpecific:
    case clang::attr::ConstInit:
    case clang::attr::DLLExport:
    case clang::attr::DLLImport:
    case clang::attr::EmptyBases:
    case clang::attr::EnableIf:
    case clang::attr::Final:
    case clang::attr::InternalLinkage:
    case clang::attr::LayoutVersion:
    case clang::attr::MSInheritance:
    case clang::attr::MSStruct:
    case clang::attr::MSVtorDisp:
    case clang::attr::MaxFieldAlignment:
    case clang::attr::Mode:
    case clang::attr::NoEscape:
    case clang::attr::NoUniqueAddress:
    case clang::attr::Overloadable:
    case clang::attr::Packed:
    case clang::attr::RandomizeLayout:
    case clang::attr::Target:
    case clang::attr::TargetClones:
    case clang::attr::TargetVersion:
    case clang::attr::Thread:
    case clang::attr::TrivialABI:
    // Conventions and pointers of 32 bits, which are in the type.
    case clang::attr::AArch64VectorPcs:
    case clang::attr::AddressSpace:
    case clang::attr::CDecl:
    case clang::attr::FastCall:
    case clang::attr::MSABI:
    case clang::attr::PreserveAll:
    case clang::attr::PreserveMost:
    case clang::attr::Ptr32:
    case clang::attr::Ptr64:
    case clang::attr::RegCall:
    case clang::attr::SPtr:
    case clang::attr::StdCall:
    case clang::attr::SysVABI:
    case clang::attr::ThisCall:
    case clang::attr::UPtr:
    case clang::attr::VectorCall: return true;
    default: return false;
    }
}

// Neither a name nor a layout nor a call depends on these.
inline bool is_harmless(clang::attr::Kind kind) {
    switch (kind) {
    // Warnings, and what is said to people and to other tools.
    case clang::attr::AcquireHandle:
    case clang::attr::AnnotateType:
    case clang::attr::ArgumentWithTypeTag:
    case clang::attr::Availability:
    case clang::attr::AvailableOnlyInDefaultEvalMethod:
    case clang::attr::BTFDeclTag:
    case clang::attr::BTFTypeTag:
    case clang::attr::CalledOnce:
    case clang::attr::CoroDisableLifetimeBound:
    case clang::attr::CoroLifetimeBound:
    case clang::attr::CoroOnlyDestroyWhenComplete:
    case clang::attr::CoroReturnType:
    case clang::attr::CoroWrapper:
    case clang::attr::CountedBy:
    case clang::attr::Deprecated:
    case clang::attr::DiagnoseAsBuiltin:
    case clang::attr::DiagnoseIf:
    case clang::attr::EnforceTCB:
    case clang::attr::EnforceTCBLeaf:
    case clang::attr::EnumExtensibility:
    case clang::attr::Error:
    case clang::attr::ExternalSourceSymbol:
    case clang::attr::FlagEnum:
    case clang::attr::Format:
    case clang::attr::FormatArg:
    case clang::attr::LifetimeBound:
    case clang::attr::NoDebug:
    case clang::attr::NoDeref:
    case clang::attr::NonNull:
    case clang::attr::Override:
    case clang::attr::Owner:
    case clang::attr::Ownership:
    case clang::attr::Pointer:
    case clang::attr::PreferredName:
    case clang::attr::PreferredType:
    case clang::attr::Reinitializes:
    case clang::attr::ReleaseHandle:
    case clang::attr::ReturnsNonNull:
    case clang::attr::Sentinel:
    case clang::attr::StandaloneDebug:
    case clang::attr::Suppress:
    case clang::attr::TypeNonNull:
    case clang::attr::TypeNullUnspecified:
    case clang::attr::TypeNullable:
    case clang::attr::TypeNullableResult:
    case clang::attr::TypeTagForDatatype:
    case clang::attr::Unavailable:
    case clang::attr::UnsafeBufferUsage:
    case clang::attr::Unused:
    case clang::attr::UseHandle:
    case clang::attr::Uuid:
    case clang::attr::WarnUnused:
    case clang::attr::WarnUnusedResult:
    // The analysis of locks and of the states of objects.
    case clang::attr::AcquireCapability:
    case clang::attr::AcquiredAfter:
    case clang::attr::AcquiredBefore:
    case clang::attr::AssertCapability:
    case clang::attr::AssertExclusiveLock:
    case clang::attr::AssertSharedLock:
    case clang::attr::CallableWhen:
    case clang::attr::Capability:
    case clang::attr::Consumable:
    case clang::attr::ConsumableAutoCast:
    case clang::attr::ConsumableSetOnRead:
    case clang::attr::ExclusiveTrylockFunction:
    case clang::attr::GuardedBy:
    case clang::attr::GuardedVar:
    case clang::attr::LockReturned:
    case clang::attr::LocksExcluded:
    case clang::attr::NoThreadSafetyAnalysis:
    case clang::attr::ParamTypestate:
    case clang::attr::PtGuardedBy:
    case clang::attr::PtGuardedVar:
    case clang::attr::ReleaseCapability:
    case clang::attr::RequiresCapability:
    case clang::attr::ReturnTypestate:
    case clang::attr::ScopedLockable:
    case clang::attr::SetTypestate:
    case clang::attr::SharedTrylockFunction:
    case clang::attr::TestTypestate:
    case clang::attr::TryAcquireCapability:
    // How the code of a function is made, on either side of the call.
    case clang::attr::AlignValue:
    case clang::attr::AllocAlign:
    case clang::attr::AllocSize:
    case clang::attr::AlwaysInline:
    case clang::attr::AnalyzerNoReturn:
    case clang::attr::Artificial:
    case clang::attr::AssumeAligned:
    case clang::attr::Builtin:
    case clang::attr::C11NoReturn:
    case clang::attr::CFGuard:
    case clang::attr::CFICanonicalJumpTable:
    case clang::attr::CXX11NoReturn:
    case clang::attr::Callback:
    case clang::attr::CarriesDependency:
    case clang::attr::Cold:
    case clang::attr::Const:
    case clang::attr::Convergent:
    case clang::attr::DisableSanitizerInstrumentation:
    case clang::attr::DisableTailCalls:
    case clang::attr::Flatten:
    case clang::attr::FunctionReturnThunks:
    case clang::attr::Hot:
    case clang::attr::Leaf:
    case clang::attr::MSAllocator:
    case clang::attr::MSConstexpr:
    case clang::attr::MayAlias:
    case clang::attr::MinSize:
    case clang::attr::MinVectorWidth:
    case clang::attr::NoAlias:
    case clang::attr::NoBuiltin:
    case clang::attr::NoDuplicate:
    case clang::attr::NoInline:
    case clang::attr::NoInstrumentFunction:
    case clang::attr::NoMerge:
    case clang::attr::NoProfileFunction:
    case clang::attr::NoRandomizeLayout:
    case clang::attr::NoReturn:
    case clang::attr::NoSanitize:
    case clang::attr::NoSpeculativeLoadHardening:
    case clang::attr::NoSplitStack:
    case clang::attr::NoStackProtector:
    case clang::attr::NoThrow:
    case clang::attr::NoUwtable:
    case clang::attr::NotTailCalled:
    case clang::attr::OptimizeNone:
    case clang::attr::PatchableFunctionEntry:
    case clang::attr::Pure:
    case clang::attr::Restrict:
    case clang::attr::ReturnsTwice:
    case clang::attr::SpeculativeLoadHardening:
    case clang::attr::StrictFP:
    case clang::attr::StrictGuardStackCheck:
    case clang::attr::X86ForceAlignArgPointer:
    case clang::attr::XRayInstrument:
    case clang::attr::XRayLogArgs:
    case clang::attr::ZeroCallUsedRegs:
    // Where and whether something is defined. Its symbol is the same.
    case clang::attr::Alias:
    case clang::attr::AlwaysDestroy:
    case clang::attr::CodeSeg:
    case clang::attr::Common:
    case clang::attr::Constructor:
    case clang::attr::Destructor:
    case clang::attr::ExcludeFromExplicitInstantiation:
    case clang::attr::GNUInline:
    case clang::attr::IFunc:
    case clang::attr::InitPriority:
    case clang::attr::InitSeg:
    case clang::attr::LTOVisibilityPublic:
    case clang::attr::MSNoVTable:
    case clang::attr::Naked:
    case clang::attr::NoCommon:
    case clang::attr::NoDestroy:
    case clang::attr::PragmaClangBSSSection:
    case clang::attr::PragmaClangDataSection:
    case clang::attr::PragmaClangRelroSection:
    case clang::attr::PragmaClangRodataSection:
    case clang::attr::PragmaClangTextSection:
    case clang::attr::Retain:
    case clang::attr::Section:
    case clang::attr::SelectAny:
    case clang::attr::TLSModel:
    case clang::attr::TypeVisibility:
    case clang::attr::Used:
    case clang::attr::UsingIfExists:
    case clang::attr::Visibility:
    case clang::attr::Weak:
    case clang::attr::WeakImport:
    case clang::attr::WeakRef:
    // What Apple's headers tell Objective-C and Swift. NSConsumed and its like are in the type of the function, too, where they are a reason.
    case clang::attr::CFAuditedTransfer:
    case clang::attr::CFConsumed:
    case clang::attr::CFReturnsNotRetained:
    case clang::attr::CFReturnsRetained:
    case clang::attr::CFUnknownTransfer:
    case clang::attr::NSConsumed:
    case clang::attr::NSErrorDomain:
    case clang::attr::NSReturnsAutoreleased:
    case clang::attr::NSReturnsNotRetained:
    case clang::attr::NSReturnsRetained:
    case clang::attr::OSConsumed:
    case clang::attr::OSConsumesThis:
    case clang::attr::OSReturnsNotRetained:
    case clang::attr::OSReturnsRetained:
    case clang::attr::OSReturnsRetainedOnNonZero:
    case clang::attr::OSReturnsRetainedOnZero:
    case clang::attr::ObjCBoxable:
    case clang::attr::ObjCBridge:
    case clang::attr::ObjCBridgeMutable:
    case clang::attr::ObjCBridgeRelated:
    case clang::attr::ObjCIndependentClass:
    case clang::attr::ObjCNSObject:
    case clang::attr::SwiftAsyncError:
    case clang::attr::SwiftAsyncName:
    case clang::attr::SwiftAttr:
    case clang::attr::SwiftBridge:
    case clang::attr::SwiftBridgedTypedef:
    case clang::attr::SwiftError:
    case clang::attr::SwiftImportAsNonGeneric:
    case clang::attr::SwiftImportPropertyAsAccessors:
    case clang::attr::SwiftName:
    case clang::attr::SwiftNewType:
    case clang::attr::SwiftPrivate:
    case clang::attr::SwiftVersionedAddition:
    case clang::attr::SwiftVersionedRemoval: return true;
    default: return is_harmless_and_new(kind);
    }
}

// Attributes of cl, GCC and other Clangs that this Clang does not know and skips, without `__` around them, and that do not matter for linking. Any other name is
// a reason of the declaration that it stands on.
inline bool is_harmless_when_skipped(llvm::StringRef name) {
    static const llvm::StringSet<> names = {
        // GCC: what the optimizer and warnings are told.
        "access", "copy", "designated_init", "externally_visible", "fd_arg", "fd_arg_read", "fd_arg_write", "flag_enum", "hot", "no_reorder", "noclone", "noipa",
        "force_align_arg_pointer", "function_return", /* of x86, about the code inside: Clang skips them for other processors */
        "nonstring", "null_terminated_string_arg", "optimize", "stack_protect", "tainted_args", "warn_if_not_aligned",
        // cl.
        "deprecated", "no_init_all" /* locals are not filled with zeros: CONTEXT in winnt.h */, "noalias", "no_unique_address" /* cl ignores it, only its own [[msvc::no_unique_address]] counts */, "safebuffers", "spectre",
    };
    return names.contains(name);
}

} // namespace linkrule
