// Internal: every field of what a saved model holds, one list for each struct. Writing and reading both go through it, so they cannot
// disagree. The list is also what takes the struct apart, so the build stops ("decomposes into 12 elements, but only 11 names were
// provided") when a struct gets a field that is not here. The order is that of the struct; another order of two fields of one type would
// only be another name for each.
#pragma once
#include "linkrule/headers.hpp"

namespace linkrule {

// fields(object, visit) calls visit(field...) with all of them. count_fields() is there for the build: compilers look at how many names there
// are only where no template is around them.
#define LINKRULE_FIELDS(Struct, ...)                                                                    \
    inline void count_fields(const Struct& s) { [[maybe_unused]] const auto& [__VA_ARGS__] = s; }       \
    template <class Visit> void fields(Struct& s, Visit&& visit) {                                          \
        auto& [__VA_ARGS__] = s;                                                                            \
        visit(__VA_ARGS__);                                                                                 \
    }                                                                                                       \
    template <class Visit> void fields(const Struct& s, Visit&& visit) {                                    \
        const auto& [__VA_ARGS__] = s;                                                                      \
        visit(__VA_ARGS__);                                                                                 \
    }

// What the headers are read for.
LINKRULE_FIELDS(Flags, permissive)
LINKRULE_FIELDS(Target, arch, os, env, compiler, compiler_major, compiler_minor, cxx_std, flags, accept_unverified)
LINKRULE_FIELDS(HeaderRequest, target, c, c_std, headers, code, macros, include_paths, cxx_library_paths, system_include_paths, defines, flags, clang_headers)

// model.hpp
LINKRULE_FIELDS(QualType, type, quals)
LINKRULE_FIELDS(Type, kind, element, count, unsized, function, member_of, record, enumeration)
LINKRULE_FIELDS(FunctionType, result, params, variadic, is_noexcept, conv, this_quals, ref_qual)
LINKRULE_FIELDS(TemplateArg, kind, type, deduced_type, unlike_param, value, function, variable, name, scope, tag, abi_tags, pack)
LINKRULE_FIELDS(Scope, kind, parent, name, record, enumeration, function, abi_tags)
LINKRULE_FIELDS(Function, name, scope, kind, op, type, extern_c, access, is_virtual, is_pure, is_deleted, is_final, is_inline, is_implicit, friend_of, is_template, template_args,
                pattern, deduced_result, abi_tags, link_name)
LINKRULE_FIELDS(Variable, name, scope, type, extern_c, access, is_thread_local, no_thread_wrapper, abi_tags, link_name)
LINKRULE_FIELDS(Field, name, type, access, is_bitfield, bit_width, align, no_unique_address, has_initializer)
LINKRULE_FIELDS(Base, record, is_virtual, access)
LINKRULE_FIELDS(CopyFunction, takes, written, is_template, before_usual, is_explicit, access)
LINKRULE_FIELDS(EarlierName, function, before, what)
LINKRULE_FIELDS(Record, name, scope, access, tag, complete, is_template, template_args, abi_tags, bases, fields_, methods, earlier_names, default_ctor, copy_ctor, move_ctor, copy_assign, move_assign,
                dtor, default_ctor_access, copy_ctor_access, move_ctor_access, copy_assign_access, move_assign_access, dtor_access, friends, has_other_ctors, other_ctors, has_explicit_ctor,
                copy_ctor_explicit, move_ctor_explicit, more_copy_ctors, more_assigns, has_qualified_assign, is_final, packed, pack, align, empty_bases, vtordisps, member_pointers_needed,
                trivial_abi, copies_defined_early)
LINKRULE_FIELDS(Enum, name, scope, access, scoped, underlying, abi_tags)

// headers.hpp
LINKRULE_FIELDS(Value, kind, integer, floating, text, size, is_signed)
LINKRULE_FIELDS(Declaration::Model, record, enumeration, function, variable, type)
LINKRULE_FIELDS(Declaration::Constant, name, value)
LINKRULE_FIELDS(Declaration::Default, parameter, written, value)
LINKRULE_FIELDS(Declaration, kind, name, file, line, dll_import, is_public, members_left_out, symbol, constants, value, defaults, model)
LINKRULE_FIELDS(Macro, name, file, line, written, value)
LINKRULE_FIELDS(Message, is_error, text)
LINKRULE_FIELDS(Headers, declarations, macros, messages)
LINKRULE_FIELDS(Error, code, message)

#undef LINKRULE_FIELDS

} // namespace linkrule
