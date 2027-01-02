// Internal: every field of what a model in a file holds, one list for each struct. Writing and reading both go through it, so they cannot
// disagree. The order is that of the struct; another order of two fields of one type would only be another name for each. In C++17, as the
// headers module is built, the list also takes the struct apart, so the build stops ("decomposes into 12 elements, but only 11 names were
// provided") when a struct gets a field that is not here. Any change here or in the structs is another format: see kFormat in saved_model.cpp.
#pragma once
#include "linkrule/declarations.hpp"

namespace linkrule {

// (a)(b)(c) becomes `s.a, s.b, s.c`, and for taking apart `a, b, c`. Each name calls the macro for the next; _END swallows the last call.
#define LINKRULE_MEMBERS(list) LINKRULE_ENDED(LINKRULE_MEMBER list)
#define LINKRULE_MEMBER(name) s.name LINKRULE_MEMBER_A
#define LINKRULE_MEMBER_A(name) , s.name LINKRULE_MEMBER_B
#define LINKRULE_MEMBER_B(name) , s.name LINKRULE_MEMBER_A
#define LINKRULE_MEMBER_A_END
#define LINKRULE_MEMBER_B_END
#define LINKRULE_NAMES(list) LINKRULE_ENDED(LINKRULE_NAME list)
#define LINKRULE_NAME(name) name##_ LINKRULE_NAME_A
#define LINKRULE_NAME_A(name) , name##_ LINKRULE_NAME_B
#define LINKRULE_NAME_B(name) , name##_ LINKRULE_NAME_A
#define LINKRULE_NAME_A_END
#define LINKRULE_NAME_B_END
#define LINKRULE_ENDED(...) LINKRULE_ENDED_(__VA_ARGS__)
#define LINKRULE_ENDED_(...) __VA_ARGS__##_END

#if __cplusplus >= 201703L || (defined(_MSVC_LANG) && _MSVC_LANG >= 201703L)
// No template: compilers look at how many names there are only where none is around them.
#define LINKRULE_COUNTED(Struct, list) inline void count_fields(const Struct& s) { [[maybe_unused]] const auto& [LINKRULE_NAMES(list)] = s; }
#else
#define LINKRULE_COUNTED(Struct, list)
#endif

// fields(object, visit) calls visit(field...) with all of them.
#define LINKRULE_FIELDS(Struct, list)                                                                                \
    LINKRULE_COUNTED(Struct, list)                                                                                   \
    template <class Visit> void fields(Struct& s, Visit& visit) { visit(LINKRULE_MEMBERS(list)); }                     \
    template <class Visit> void fields(const Struct& s, Visit& visit) { visit(LINKRULE_MEMBERS(list)); }

// target.hpp
LINKRULE_FIELDS(Flags, (permissive))
LINKRULE_FIELDS(Target, (arch)(os)(env)(compiler)(compiler_major)(compiler_minor)(cxx_std)(flags)(accept_unverified))

// model.hpp
LINKRULE_FIELDS(QualType, (type)(quals))
LINKRULE_FIELDS(Type, (kind)(element)(count)(unsized)(function)(member_of)(record)(enumeration))
LINKRULE_FIELDS(FunctionType, (result)(params)(variadic)(is_noexcept)(conv)(this_quals)(ref_qual))
LINKRULE_FIELDS(TemplateArg, (kind)(type)(deduced_type)(unlike_param)(value)(function)(variable)(name)(scope)(tag)(abi_tags)(pack))
LINKRULE_FIELDS(Scope, (kind)(parent)(name)(record)(enumeration)(function)(abi_tags))
LINKRULE_FIELDS(Function, (name)(scope)(kind)(op)(type)(extern_c)(access)(is_virtual)(is_pure)(is_deleted)(is_final)(is_inline)(is_implicit)
                (friend_of)(is_template)(template_args)(pattern)(deduced_result)(abi_tags)(link_name))
LINKRULE_FIELDS(Variable, (name)(scope)(type)(extern_c)(access)(is_thread_local)(no_thread_wrapper)(abi_tags)(link_name))
LINKRULE_FIELDS(Field, (name)(type)(access)(is_bitfield)(bit_width)(align)(no_unique_address)(has_initializer))
LINKRULE_FIELDS(Base, (record)(is_virtual)(access))
LINKRULE_FIELDS(CopyFunction, (takes)(written)(is_template)(before_usual)(is_explicit)(access))
LINKRULE_FIELDS(EarlierName, (function)(before)(what))
LINKRULE_FIELDS(Record, (name)(scope)(access)(tag)(complete)(is_template)(template_args)(abi_tags)(bases)(fields)(methods)(earlier_names)
                (default_ctor)(copy_ctor)(move_ctor)(copy_assign)(move_assign)(dtor)(default_ctor_access)(copy_ctor_access)(move_ctor_access)
                (copy_assign_access)(move_assign_access)(dtor_access)(friends)(has_other_ctors)(other_ctors)(has_explicit_ctor)(copy_ctor_explicit)
                (move_ctor_explicit)(more_copy_ctors)(more_assigns)(has_qualified_assign)(is_final)(packed)(pack)(align)(empty_bases)(vtordisps)
                (member_pointers_needed)(trivial_abi)(copies_defined_early))
LINKRULE_FIELDS(Enum, (name)(scope)(access)(scoped)(underlying)(abi_tags))

// declarations.hpp
LINKRULE_FIELDS(Value, (kind)(integer)(floating)(text)(size)(is_signed))
LINKRULE_FIELDS(Declaration::Model, (record)(enumeration)(function)(variable)(type))
LINKRULE_FIELDS(Declaration::Constant, (name)(value))
LINKRULE_FIELDS(Declaration::Default, (parameter)(written)(value))
LINKRULE_FIELDS(Declaration, (kind)(name)(file)(line)(dll_import)(is_public)(members_left_out)(symbol)(constants)(value)(defaults)(model))
LINKRULE_FIELDS(Macro, (name)(file)(line)(written)(value))
LINKRULE_FIELDS(Message, (is_error)(text))
LINKRULE_FIELDS(Headers, (declarations)(macros)(messages))
LINKRULE_FIELDS(Error, (code)(message))

// The last enumerator of each enumeration in them: a file may not say another.
inline Arch last_of(Arch) { return Arch::RiscV64; }
inline OS last_of(OS) { return OS::Wasi; }
inline Env last_of(Env) { return Env::None; }
inline Compiler last_of(Compiler) { return Compiler::AppleClang; }
inline Flag last_of(Flag) { return Flag::On; }
inline TypeKind last_of(TypeKind) { return TypeKind::DecltypeAuto; }
inline CallConv last_of(CallConv) { return CallConv::Win64; }
inline RefQual last_of(RefQual) { return RefQual::RValue; }
inline Tag last_of(Tag) { return Tag::Union; }
inline TemplateArg::Kind last_of(TemplateArg::Kind) { return TemplateArg::ParamValue; }
inline ScopeKind last_of(ScopeKind) { return ScopeKind::Function; }
inline Access last_of(Access) { return Access::Private; }
inline Operator last_of(Operator) { return Operator::Coawait; }
inline FunctionKind last_of(FunctionKind) { return FunctionKind::Literal; }
inline Special last_of(Special) { return Special::Deleted; }
inline CopyFunction::Takes last_of(CopyFunction::Takes) { return CopyFunction::ConstMovedRef; }
inline OtherCtors last_of(OtherCtors) { return OtherCtors::DeletedTemplates; }
inline MemberPointersNeeded last_of(MemberPointersNeeded) { return MemberPointersNeeded::BeforeClass; }
inline Vtordisps last_of(Vtordisps) { return Vtordisps::All; }
inline EarlierName::What last_of(EarlierName::What) { return EarlierName::Used; }
inline Value::Kind last_of(Value::Kind) { return Value::Address; }
inline Declaration::Kind last_of(Declaration::Kind) { return Declaration::Other; }
inline Declaration::Symbol last_of(Declaration::Symbol) { return Declaration::InNobody; }
inline Errc last_of(Errc) { return Errc::InvalidInput; }

} // namespace linkrule
