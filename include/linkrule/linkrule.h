/* The library for hosts that are not written in C++. It is the C++ interface and nothing else: each function here asks the one of the same
   name there (with `_of` behind it where a struct has that name), and each struct has the fields of the same name. What they mean is written once, in abi.hpp, model.hpp, declarations.hpp,
   headers.hpp and wrappers.hpp; here is only what is different in C.

   - Header and library belong together. Until 1.0 structs change between versions: compile a host with the header of its library.
     lr_open() compares LR_VERSION, which LR_TARGET_INIT sets, and refuses another one.
   - The session owns all that it gives out, and it stays where it is until lr_close(). The host frees nothing else. What the host gives in is
     copied before the call returns.
   - A type, class, function... is known by its address, as an `..._id`, for as long as the session. What there is to say of it is asked for by
     lr_type(), lr_record(), lr_function()... Two ids can be one type: compare types with lr_same_type(). Each lr_read_headers() and lr_open_model() makes
     everything anew: the same class has another id in each, and no function says that they are one.
   - Lists are an address and a count. Strings end with a zero, and have their length beside them where a zero can be inside.
   - What can fail returns an lr_status and writes `*out` only with LR_OK. What returns an address fails only for want of memory or without
     its argument, and returns null. lr_message() says why.
   - One thread at a time for each session. */
#ifndef LINKRULE_H
#define LINKRULE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if !defined(_WIN32)
#define LR_API __attribute__((visibility("default")))
#elif defined(LINKRULE_BUILDS_SHARED)
#define LR_API __declspec(dllexport)
#elif defined(LINKRULE_SHARED) /* the library is a DLL. Not LR_SHARED, which windows.h has for itself */
#define LR_API __declspec(dllimport)
#else
#define LR_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Another number with every change of this file. */
#define LR_VERSION 6

typedef struct lr_session lr_session;
typedef struct lr_type_id lr_type_id;
typedef struct lr_record_id lr_record_id;
typedef struct lr_enumeration_id lr_enumeration_id;
typedef struct lr_function_id lr_function_id;
typedef struct lr_function_type_id lr_function_type_id;
typedef struct lr_variable_id lr_variable_id;
typedef struct lr_scope_id lr_scope_id;
typedef struct lr_vtable_entry_id lr_vtable_entry_id;
typedef struct lr_member_pointer_value_id lr_member_pointer_value_id;

typedef enum lr_status {
    LR_OK = 0,
    LR_UNSUPPORTED,   /* Errc::Unsupported */
    LR_UNVERIFIED,    /* Errc::Unverified */
    LR_INVALID_INPUT, /* Errc::InvalidInput */
    LR_NO_MEMORY,
    LR_INTERNAL       /* a mistake in the library */
} lr_status;

/* ---- Who built the other side: target.hpp ---- */

typedef enum lr_arch { LR_ARCH_X86_64, LR_ARCH_AARCH64, LR_ARCH_WASM32, LR_ARCH_X86, LR_ARCH_ARM, LR_ARCH_RISCV64 } lr_arch;
typedef enum lr_os { LR_OS_WINDOWS, LR_OS_LINUX, LR_OS_MACOS, LR_OS_ANDROID, LR_OS_IOS, LR_OS_WASI } lr_os;
typedef enum lr_env { LR_ENV_MSVC, LR_ENV_GNU, LR_ENV_MUSL, LR_ENV_NONE } lr_env;
typedef enum lr_compiler { LR_COMPILER_MSVC, LR_COMPILER_CLANG, LR_COMPILER_GCC, LR_COMPILER_APPLE_CLANG } lr_compiler;
typedef enum lr_flag { LR_FLAG_DEFAULT, LR_FLAG_OFF, LR_FLAG_ON } lr_flag;

typedef struct lr_target {
    unsigned version; /* LR_VERSION */
    lr_arch arch;
    lr_os os;
    lr_env env;
    lr_compiler compiler;
    int compiler_major;
    int compiler_minor;
    int cxx_std;
    lr_flag permissive; /* Target::flags */
    bool accept_unverified;
} lr_target;
#define LR_TARGET_INIT { LR_VERSION, LR_ARCH_X86_64, LR_OS_LINUX, LR_ENV_GNU, LR_COMPILER_GCC, 0, 0, 17, LR_FLAG_DEFAULT, false }

/* Sets arch, os and env of `*out` and leaves the rest as it is: "x86_64-windows-msvc". */
LR_API lr_status lr_parse_target(const char* name, lr_target* out);

/* ---- The session ---- */

LR_API lr_status lr_open(const lr_target* target, lr_session** out);
LR_API void lr_close(lr_session* session); /* null is fine */
/* Ends all answers that were given out, and keeps what was read from headers and made: every `..._id` of those, lr_headers and lr_wrappers. For a
   host that asks about a whole library. Ids that came with virtual tables end, too. */
LR_API void lr_forget(lr_session* session);
/* Why the last call with this session failed, until the next one. Null: of lr_open() and lr_parse_target(), and of calls without a session, for
   each thread. Never null, and empty if nothing failed. */
LR_API const char* lr_message(const lr_session* session);

/* ---- What real compilers have confirmed: evidence.hpp ---- */

typedef enum lr_question {
    LR_QUESTION_SCALARS, LR_QUESTION_LAYOUT, LR_QUESTION_CALLS, LR_QUESTION_LIFETIME, LR_QUESTION_LLVM_VIEWS, LR_QUESTION_NAMES,
    LR_QUESTION_SPECIAL_NAMES, LR_QUESTION_VIRTUAL_TABLES, LR_QUESTION_VIRTUAL_CALLS, LR_QUESTION_TYPE_INFO, LR_QUESTION_MEMBER_POINTERS,
    LR_QUESTION_MEMBER_POINTER_USE
} lr_question;
typedef enum lr_seen { LR_SEEN_NEVER, LR_SEEN_COMPILED, LR_SEEN_RAN } lr_seen;
typedef struct lr_confirmed {
    const char* target; /* as lr_target_name() writes it */
    lr_compiler compiler;
    int first;
    int last;
    const int* standards;
    size_t standard_count;
    const lr_question* ran;
    size_t ran_count;
    const lr_question* compiled;
    size_t compiled_count;
    lr_flag permissive; /* Confirmed::flags */
} lr_confirmed;
/* The whole table, for as long as the program runs. */
LR_API const lr_confirmed* lr_confirmed_rows(size_t* count);
LR_API lr_status lr_how_seen(lr_session* session, lr_question question, lr_seen* out); /* for the target of the session, as the next */
LR_API lr_status lr_target_name(lr_session* session, const char** out);
LR_API const char* lr_question_name(lr_question question); /* "function calls"; null if there is no such question */

/* ---- What is declared: model.hpp ---- */

enum { LR_QUAL_CONST = 1, LR_QUAL_VOLATILE = 2, LR_QUAL_RESTRICT = 4, LR_QUAL_UNALIGNED = 8 }; /* Quals */
typedef struct lr_qual_type {
    const lr_type_id* type;
    unsigned quals; /* the sum of LR_QUAL_... */
} lr_qual_type;

typedef enum lr_type_kind {
    LR_TYPE_VOID, LR_TYPE_BOOL, LR_TYPE_CHAR, LR_TYPE_SCHAR, LR_TYPE_UCHAR, LR_TYPE_WCHAR, LR_TYPE_CHAR8, LR_TYPE_CHAR16, LR_TYPE_CHAR32,
    LR_TYPE_SHORT, LR_TYPE_USHORT, LR_TYPE_INT, LR_TYPE_UINT, LR_TYPE_LONG, LR_TYPE_ULONG, LR_TYPE_LONG_LONG, LR_TYPE_ULONG_LONG,
    LR_TYPE_INT128, LR_TYPE_UINT128, LR_TYPE_FLOAT16, LR_TYPE_FLOAT, LR_TYPE_DOUBLE, LR_TYPE_LONG_DOUBLE, LR_TYPE_FLOAT128,
    LR_TYPE_NULLPTR, /* the last that lr_scalar_type() makes */
    LR_TYPE_COMPLEX, LR_TYPE_ATOMIC, LR_TYPE_VECTOR, LR_TYPE_POINTER, LR_TYPE_LVALUE_REF, LR_TYPE_RVALUE_REF, LR_TYPE_ARRAY,
    LR_TYPE_FUNCTION, LR_TYPE_MEMBER_POINTER, LR_TYPE_RECORD, LR_TYPE_ENUMERATION,
    LR_TYPE_TEMPLATE_PARAM, LR_TYPE_PACK_EXPANSION, LR_TYPE_AUTO, LR_TYPE_DECLTYPE_AUTO /* never in what a host gets */
} lr_type_kind;

typedef enum lr_call_conv {
    LR_CONV_DEFAULT, LR_CONV_CDECL, LR_CONV_STDCALL, LR_CONV_FASTCALL, LR_CONV_THISCALL, LR_CONV_VECTORCALL, LR_CONV_SYSV64, LR_CONV_WIN64
} lr_call_conv;
typedef enum lr_ref_qual { LR_REF_NONE, LR_REF_LVALUE, LR_REF_RVALUE } lr_ref_qual;
typedef struct lr_function_type {
    const lr_function_type_id* id; /* not for lr_function_type_of() */
    lr_qual_type result;
    const lr_qual_type* params;
    size_t param_count;
    bool variadic;
    bool is_noexcept;
    lr_call_conv conv;
    unsigned this_quals;
    lr_ref_qual ref_qual;
} lr_function_type;

typedef struct lr_type_view {
    lr_type_kind kind;
    lr_qual_type element;
    uint64_t count;
    bool unsized;
    const lr_function_type* function; /* null for other kinds, as the next three */
    const lr_record_id* member_of;
    const lr_record_id* record;
    const lr_enumeration_id* enumeration;
} lr_type_view;

typedef enum lr_tag { LR_TAG_STRUCT, LR_TAG_CLASS, LR_TAG_UNION } lr_tag;
typedef enum lr_access { LR_ACCESS_PUBLIC, LR_ACCESS_PROTECTED, LR_ACCESS_PRIVATE } lr_access;
typedef enum lr_scope_kind { LR_SCOPE_NAMESPACE, LR_SCOPE_INLINE_NAMESPACE, LR_SCOPE_RECORD, LR_SCOPE_ENUMERATION, LR_SCOPE_FUNCTION } lr_scope_kind;
typedef struct lr_scope_view {
    lr_scope_kind kind;
    const lr_scope_id* parent; /* null: the global namespace */
    const char* name;
    const lr_record_id* record;
    const lr_enumeration_id* enumeration;
    const lr_function_id* function;
} lr_scope_view;

typedef enum lr_template_arg_kind {
    LR_ARG_TYPE, LR_ARG_INTEGRAL, LR_ARG_FUNCTION_ADDRESS, LR_ARG_VARIABLE_ADDRESS, LR_ARG_NULL_POINTER, LR_ARG_TEMPLATE, LR_ARG_PACK,
    LR_ARG_PARAM_VALUE /* never in what a host gets */
} lr_template_arg_kind;
typedef struct lr_template_arg {
    lr_template_arg_kind kind;
    lr_qual_type type;
    int64_t value;
    const lr_function_id* function;
    const lr_variable_id* variable;
    const char* name; /* LR_ARG_TEMPLATE, in `scope` */
    const lr_scope_id* scope;
    const struct lr_template_arg* pack;
    size_t pack_count;
} lr_template_arg;

typedef enum lr_operator {
    LR_OP_NONE, LR_OP_NEW, LR_OP_NEW_ARRAY, LR_OP_DELETE, LR_OP_DELETE_ARRAY, LR_OP_PLUS, LR_OP_MINUS, LR_OP_STAR, LR_OP_SLASH,
    LR_OP_PERCENT, LR_OP_CARET, LR_OP_AMP, LR_OP_PIPE, LR_OP_TILDE, LR_OP_EXCLAIM, LR_OP_EQUAL, LR_OP_LESS, LR_OP_GREATER,
    LR_OP_PLUS_EQUAL, LR_OP_MINUS_EQUAL, LR_OP_STAR_EQUAL, LR_OP_SLASH_EQUAL, LR_OP_PERCENT_EQUAL, LR_OP_CARET_EQUAL, LR_OP_AMP_EQUAL,
    LR_OP_PIPE_EQUAL, LR_OP_LESS_LESS, LR_OP_GREATER_GREATER, LR_OP_LESS_LESS_EQUAL, LR_OP_GREATER_GREATER_EQUAL, LR_OP_EQUAL_EQUAL,
    LR_OP_EXCLAIM_EQUAL, LR_OP_LESS_EQUAL, LR_OP_GREATER_EQUAL, LR_OP_SPACESHIP, LR_OP_AMP_AMP, LR_OP_PIPE_PIPE, LR_OP_PLUS_PLUS,
    LR_OP_MINUS_MINUS, LR_OP_COMMA, LR_OP_ARROW_STAR, LR_OP_ARROW, LR_OP_CALL, LR_OP_SUBSCRIPT, LR_OP_COAWAIT
} lr_operator;
typedef enum lr_function_kind {
    LR_FUNCTION_FREE, LR_FUNCTION_METHOD, LR_FUNCTION_STATIC_METHOD, LR_FUNCTION_CONSTRUCTOR, LR_FUNCTION_DESTRUCTOR, LR_FUNCTION_CONVERSION,
    LR_FUNCTION_LITERAL
} lr_function_kind;
/* Who has the symbol of a function or variable. IN_EACH_FILE: each source file for itself, so it has none to link with; only a wrapper can reach it. */
typedef enum lr_symbol { LR_SYMBOL_IN_LIBRARY, LR_SYMBOL_IN_USERS, LR_SYMBOL_IN_EVERYBODY, LR_SYMBOL_IN_EACH_FILE, LR_SYMBOL_IN_NOBODY } lr_symbol;
typedef struct lr_function_view {
    const char* name;
    const lr_scope_id* scope;
    lr_function_kind kind;
    lr_operator op;
    lr_function_type type;
    bool extern_c;
    lr_access access;
    bool is_virtual, is_pure, is_deleted, is_final, is_inline, is_implicit;
    const lr_record_id* friend_of;
    lr_symbol symbol;
    bool is_template;
    const lr_template_arg* template_args;
    size_t template_arg_count;
} lr_function_view;

typedef struct lr_variable_view {
    const char* name;
    const lr_scope_id* scope;
    lr_qual_type type;
    bool extern_c;
    lr_access access;
    bool is_thread_local;
    lr_symbol symbol;
} lr_variable_view;

typedef struct lr_field {
    const char* name;
    lr_qual_type type;
    lr_access access;
    bool is_bitfield;
    unsigned bit_width;
} lr_field;
typedef struct lr_base {
    const lr_record_id* record;
    bool is_virtual;
    lr_access access;
} lr_base;
typedef struct lr_record_view {
    const char* name;
    const lr_scope_id* scope;
    lr_access access;
    lr_tag tag;
    bool complete;
    bool is_final;
    bool is_template;
    const lr_template_arg* template_args;
    size_t template_arg_count;
    const lr_base* bases;
    size_t base_count;
    const lr_field* fields;
    size_t field_count;
    const lr_function_id* const* methods;
    size_t method_count;
} lr_record_view;

typedef struct lr_enumeration_view {
    const char* name;
    const lr_scope_id* scope;
    lr_access access;
    bool scoped;
    lr_qual_type underlying;
} lr_enumeration_view;

LR_API const lr_type_view* lr_type(lr_session* session, const lr_type_id* type);
LR_API const lr_record_view* lr_record(lr_session* session, const lr_record_id* record);
LR_API const lr_enumeration_view* lr_enumeration(lr_session* session, const lr_enumeration_id* enumeration);
LR_API const lr_function_view* lr_function(lr_session* session, const lr_function_id* function);
LR_API const lr_variable_view* lr_variable(lr_session* session, const lr_variable_id* variable);
LR_API const lr_scope_view* lr_scope(lr_session* session, const lr_scope_id* scope);

/* Types that no header wrote, as of variadic arguments: Context. */
LR_API const lr_type_id* lr_scalar_type(lr_session* session, lr_type_kind kind);
LR_API const lr_type_id* lr_pointer_type(lr_session* session, lr_qual_type to);
LR_API const lr_type_id* lr_lvalue_ref_type(lr_session* session, lr_qual_type to);
LR_API const lr_type_id* lr_rvalue_ref_type(lr_session* session, lr_qual_type to);
LR_API const lr_type_id* lr_array_type(lr_session* session, lr_qual_type of, uint64_t count);
LR_API const lr_type_id* lr_record_type(lr_session* session, const lr_record_id* record);
LR_API const lr_type_id* lr_enumeration_type(lr_session* session, const lr_enumeration_id* enumeration);
LR_API const lr_type_id* lr_member_pointer_type(lr_session* session, const lr_record_id* of, lr_qual_type to);
LR_API const lr_type_id* lr_function_type_of(lr_session* session, const lr_function_type* signature);

LR_API lr_status lr_same_type(lr_session* session, lr_qual_type a, lr_qual_type b, bool* out);
LR_API lr_status lr_same_parameters(lr_session* session, const lr_function_type_id* a, const lr_function_type_id* b, bool* out);
LR_API lr_status lr_type_name(lr_session* session, lr_qual_type type, const char** out);
LR_API bool lr_char_is_signed(const lr_session* session); /* whether `char` is, for the target */

/* ---- Headers: headers.hpp and declarations.hpp ---- */

/* HeaderRequest. They are read for the target of the session. */
typedef struct lr_header_request {
    const char* const* headers;
    size_t header_count;
    const char* code; /* null: nothing */
    bool c;
    int c_std;
    bool macros;
    const char* const* include_paths;
    size_t include_path_count;
    const char* const* cxx_library_paths;
    size_t cxx_library_path_count;
    const char* const* system_include_paths;
    size_t system_include_path_count;
    const char* const* defines;
    size_t define_count;
    const char* const* flags;
    size_t flag_count;
    const char* clang_headers; /* null: where they were when the library was built */
} lr_header_request;
#define LR_HEADER_REQUEST_INIT { NULL, 0, NULL, false, 17, false, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL, 0, NULL }

typedef enum lr_value_kind { LR_VALUE_UNKNOWN, LR_VALUE_INTEGER, LR_VALUE_FLOATING, LR_VALUE_STRING, LR_VALUE_ADDRESS } lr_value_kind;
typedef struct lr_value {
    lr_value_kind kind;
    uint64_t integer;
    double floating;
    const char* text;
    size_t text_length;
    unsigned size;
    bool is_signed;
} lr_value;

typedef enum lr_declaration_kind {
    LR_DECLARATION_CLASS, LR_DECLARATION_ENUMERATION, LR_DECLARATION_TYPEDEF, LR_DECLARATION_FUNCTION, LR_DECLARATION_VARIABLE,
    LR_DECLARATION_TEMPLATE, LR_DECLARATION_OTHER
} lr_declaration_kind;
typedef struct lr_constant {
    const char* name;
    uint64_t value;
} lr_constant;
typedef struct lr_default_argument {
    unsigned parameter;
    const char* written;
    lr_value value;
} lr_default_argument;

typedef struct lr_declaration {
    lr_declaration_kind kind;
    const char* name;
    const char* file;
    unsigned line;
    bool dll_import;
    bool is_public;
    bool members_left_out;
    const lr_constant* constants;
    size_t constant_count;
    lr_value value;
    const lr_default_argument* defaults;
    size_t default_count;
    /* Declaration::model. With another status than LR_OK `message` says why, and the rest is null. */
    lr_status status;
    const char* message;
    const lr_record_id* record;
    const lr_enumeration_id* enumeration;
    const lr_function_id* function;
    const lr_variable_id* variable;
    lr_qual_type type;
} lr_declaration;

typedef struct lr_macro {
    const char* name;
    const char* file;
    unsigned line;
    const char* written;
    lr_value value;
} lr_macro;
typedef struct lr_header_message {
    bool is_error;
    const char* text;
} lr_header_message;

typedef struct lr_headers {
    const lr_declaration* declarations;
    size_t declaration_count;
    const lr_macro* macros;
    size_t macro_count;
    const lr_header_message* messages;
    size_t message_count;
    bool has_errors;
} lr_headers;

/* `saved` is null or the file that keeps the answer. LR_UNSUPPORTED if the library was built without Clang (CMake: LINKRULE_HEADERS). */
LR_API lr_status lr_read_headers(lr_session* session, const lr_header_request* request, const char* saved, const lr_headers** out);

/* ---- Models: declarations.hpp. Headers that were read once, for every host without Clang. ---- */

/* `headers` as bytes, for the host to write into a file. They end with lr_forget(). LR_UNSUPPORTED if types are nested deeper, or texts repeated more, than lr_open_model() takes. */
LR_API lr_status lr_save_model(lr_session* session, const lr_headers* headers, const void** bytes, size_t* size);
/* Whom to call lr_open() for, before there is a session. It fills all of `*out`; accept_unverified is false. lr_message(NULL) has the reason. */
LR_API lr_status lr_model_target(const void* bytes, size_t size, lr_target* out);
/* The bytes of such a file; they are not needed afterwards. The answer is what lr_read_headers() gave. LR_UNSUPPORTED: another version of the format, nested too deep, or too much repeated text.
   LR_INVALID_INPUT: a model for another target than the session's, or cut, damaged or none. */
LR_API lr_status lr_open_model(lr_session* session, const void* bytes, size_t size, const lr_headers** out);

/* ---- Layout: abi.hpp, as all that follows ---- */

typedef struct lr_size_align {
    uint64_t size;
    uint64_t align;
} lr_size_align;
LR_API lr_status lr_layout_of(lr_session* session, lr_qual_type type, lr_size_align* out);

typedef struct lr_virtual_base {
    const lr_record_id* record;
    uint64_t offset;
} lr_virtual_base;
typedef struct lr_record_layout {
    uint64_t size;
    uint64_t align;
    uint64_t data_size;
    const uint64_t* field_bit_offsets; /* one for each of lr_record_view::fields */
    size_t field_count;
    const uint64_t* base_offsets; /* one for each of lr_record_view::bases */
    size_t base_count;
    const lr_virtual_base* virtual_bases;
    size_t virtual_base_count;
    int64_t vptr_offset;
    int64_t vbptr_offset;
} lr_record_layout;
LR_API lr_status lr_record_layout_of(lr_session* session, const lr_record_id* record, const lr_record_layout** out);

typedef enum lr_member_state { LR_MEMBER_ABSENT, LR_MEMBER_DELETED, LR_MEMBER_USABLE } lr_member_state;
typedef struct lr_record_member {
    lr_member_state state;
    bool trivial;
} lr_record_member;
typedef struct lr_record_traits {
    lr_record_member default_ctor;
    lr_record_member copy_ctor;
    lr_record_member move_ctor;
    lr_record_member copy_assign;
    lr_record_member move_assign;
    lr_record_member dtor;
    bool empty;
    bool polymorphic;
    bool dynamic;
    bool abstract;
    bool standard_layout;
    bool trivially_copyable;
    bool abi_pod;
    bool trivial_for_calls;
} lr_record_traits;
LR_API lr_status lr_record_traits_of(lr_session* session, const lr_record_id* record, lr_record_traits* out);

/* ---- Calls ---- */

typedef enum lr_reg_class { LR_REG_INT, LR_REG_FLOAT, LR_REG_X87 } lr_reg_class;
typedef enum lr_place { LR_PLACE_REGISTER, LR_PLACE_STACK } lr_place;
typedef enum lr_extend { LR_EXTEND_NONE, LR_EXTEND_ZERO, LR_EXTEND_SIGN } lr_extend;
typedef struct lr_part {
    lr_place place;
    lr_reg_class reg_class;
    unsigned reg;
    uint64_t stack_offset;
    uint64_t value_offset;
    uint64_t size;
    lr_extend extend;
    unsigned extend_to;
} lr_part;

typedef enum lr_arg_mode { LR_MODE_IGNORE, LR_MODE_DIRECT, LR_MODE_POINTER } lr_arg_mode;
typedef struct lr_arg_plan {
    lr_arg_mode mode;
    const lr_part* parts;
    size_t part_count;
    uint64_t temporary_align;
    uint64_t temporary_size;
    bool callee_destroys;
} lr_arg_plan;

typedef enum lr_hidden { LR_HIDDEN_RETURN_SLOT, LR_HIDDEN_THIS, LR_HIDDEN_VTT, LR_HIDDEN_MOST_DERIVED, LR_HIDDEN_DELETING_FLAGS } lr_hidden;
typedef struct lr_hidden_arg {
    lr_hidden what;
    lr_part part;
} lr_hidden_arg;
typedef struct lr_call_plan {
    const lr_hidden_arg* hidden;
    size_t hidden_count;
    const lr_arg_plan* args;
    size_t arg_count;
    lr_arg_plan result;
    bool returns_this;
    uint64_t stack_size;
    uint64_t stack_used;
    uint64_t stack_align;
    uint64_t callee_pops;
    bool set_vector_count;
} lr_call_plan;

typedef enum lr_structor_variant { LR_COMPLETE, LR_BASE, LR_DELETING, LR_VECTOR_DELETING } lr_structor_variant;

/* `variadic` are the types that are passed for `...`, null and 0 for none. */
LR_API lr_status lr_function_call_plan(lr_session* session, const lr_function_id* function, lr_structor_variant variant,
                                       const lr_qual_type* variadic, size_t variadic_count, const lr_call_plan** out);
/* Of a type alone, as for a pointer to a function. `self` is the class for a member function that is not static, else null. */
LR_API lr_status lr_type_call_plan(lr_session* session, const lr_function_type_id* type, const lr_record_id* self, const lr_qual_type* variadic,
                                   size_t variadic_count, const lr_call_plan** out);

typedef enum lr_llvm_kind { LR_LLVM_INTEGER, LR_LLVM_FLOAT, LR_LLVM_VECTOR, LR_LLVM_POINTER } lr_llvm_kind;
typedef struct lr_llvm_type {
    lr_llvm_kind kind;
    unsigned bits;
} lr_llvm_type;
typedef enum lr_llvm_what {
    LR_LLVM_VALUE, LR_LLVM_ADDRESS, LR_LLVM_RETURN_SLOT, LR_LLVM_THIS, LR_LLVM_VTT, LR_LLVM_MOST_DERIVED, LR_LLVM_DELETING_FLAGS, LR_LLVM_UNUSED
} lr_llvm_what;
typedef struct lr_llvm_value {
    lr_llvm_what what;
    size_t arg;
    lr_llvm_type type;
    unsigned count;
    uint64_t offset;
    uint64_t size;
    uint64_t align;
    lr_extend extend;
    bool inreg;
    bool sret;
    bool byval;
} lr_llvm_value;
typedef enum lr_llvm_conv { LR_LLVM_C = 0, LR_LLVM_SYSV64 = 78, LR_LLVM_WIN64 = 79, LR_LLVM_VECTORCALL = 80 } lr_llvm_conv;
typedef struct lr_llvm_call {
    lr_llvm_conv conv;
    const lr_llvm_value* params;
    size_t param_count;
    bool variadic;
    size_t fixed;
    const lr_llvm_value* result;
    size_t result_count;
} lr_llvm_call;
/* `plan` is one of this session, for `type`. */
LR_API lr_status lr_llvm_call_of(lr_session* session, const lr_function_type_id* type, const lr_call_plan* plan, const lr_llvm_call** out);

/* ---- Names ---- */

LR_API lr_status lr_function_symbol(lr_session* session, const lr_function_id* function, lr_structor_variant variant, const char** out);
LR_API lr_status lr_variable_symbol(lr_session* session, const lr_variable_id* variable, const char** out);

typedef enum lr_special_kind {
    LR_SPECIAL_VTABLE, LR_SPECIAL_VTT, LR_SPECIAL_CONSTRUCTION_VTABLE, LR_SPECIAL_VIRTUAL_BASE_TABLE, LR_SPECIAL_BASE_DESCRIPTOR,
    LR_SPECIAL_BASE_ARRAY, LR_SPECIAL_CLASS_HIERARCHY, LR_SPECIAL_OBJECT_LOCATOR, LR_SPECIAL_TYPE_INFO, LR_SPECIAL_TYPE_INFO_NAME,
    LR_SPECIAL_GUARD, LR_SPECIAL_REFERENCE_TEMPORARY, LR_SPECIAL_REFERENCE_TEMPORARY_GUARD, LR_SPECIAL_THREAD_WRAPPER,
    LR_SPECIAL_THREAD_INIT, LR_SPECIAL_THUNK, LR_SPECIAL_VIRTUAL_CALL_THUNK, LR_SPECIAL_PURE_VIRTUAL, LR_SPECIAL_DELETED_VIRTUAL
} lr_special_kind;
typedef struct lr_special_symbol {
    lr_special_kind kind;
    const lr_record_id* record;
    const lr_record_id* const* path;
    size_t path_count;
    lr_qual_type type;
    const lr_variable_id* variable;
    unsigned index;
    const lr_function_id* function;
    lr_structor_variant variant;
    int64_t offset;
    int64_t vcall_offset;
    int64_t result_offset;
    int64_t result_vbase_offset;
    lr_qual_type adjusted_result;
    int64_t vtordisp_offset;
    bool unknown;
    int64_t vbptr_offset;
    int64_t vbtable_offset;
    unsigned attributes;
} lr_special_symbol;
/* For one that the host names itself. Those in answers are complete. */
#define LR_SPECIAL_SYMBOL_INIT { LR_SPECIAL_VTABLE, NULL, NULL, 0, { NULL, 0 }, NULL, 0, NULL, LR_COMPLETE, 0, 0, 0, 0, { NULL, 0 }, 0, false, -1, 0, 0 }
LR_API lr_status lr_special_symbol_name(lr_session* session, const lr_special_symbol* symbol, const char** out);

/* ---- Virtual functions ---- */

typedef enum lr_step_kind { LR_STEP_ADD, LR_STEP_ADD_LOADED, LR_STEP_SUB_STORED } lr_step_kind;
typedef struct lr_pointer_step {
    lr_step_kind kind;
    int64_t offset;
    unsigned size;
    int field;
} lr_pointer_step;
typedef struct lr_virtual_call {
    const lr_pointer_step* to_vptr;
    size_t to_vptr_count;
    int64_t slot;
    const lr_pointer_step* to_this;
    size_t to_this_count;
    int flags;
    int64_t this_in_class;
} lr_virtual_call;
LR_API lr_status lr_virtual_call_of(lr_session* session, const lr_record_id* record, const lr_function_id* function, lr_structor_variant variant,
                                    const lr_virtual_call** out);

typedef enum lr_vtable_entry_kind {
    LR_ENTRY_VCALL_OFFSET, LR_ENTRY_VBASE_OFFSET, LR_ENTRY_OFFSET_TO_TOP, LR_ENTRY_TYPE_INFO, LR_ENTRY_FUNCTION, LR_ENTRY_PURE,
    LR_ENTRY_DELETED, LR_ENTRY_ZERO
} lr_vtable_entry_kind;
typedef struct lr_vtable_entry {
    const lr_vtable_entry_id* id; /* for lr_vtable_entry_symbol() */
    lr_vtable_entry_kind kind;
    int64_t offset;
    int64_t value;
    const lr_record_id* base;
    const lr_function_id* function;
    lr_structor_variant variant;
    const lr_pointer_step* this_way;
    size_t this_way_count;
    const lr_pointer_step* result_way;
    size_t result_way_count;
    lr_special_symbol symbol;
} lr_vtable_entry;
typedef struct lr_vtable {
    uint64_t vptr_offset;
    lr_special_symbol symbol;
    uint64_t address_point;
    const lr_vtable_entry* entries;
    size_t entry_count;
} lr_vtable;
typedef struct lr_vbtable {
    uint64_t vbptr_offset;
    lr_special_symbol symbol;
    const lr_record_id* const* bases;
    size_t base_count;
    const int32_t* entries;
    size_t entry_count;
} lr_vbtable;
typedef struct lr_vtordisp {
    const lr_record_id* base;
    uint64_t offset;
} lr_vtordisp;
typedef struct lr_construction_vtables {
    const lr_record_id* base;
    uint64_t offset;
    lr_special_symbol symbol;
    const lr_vtable* tables;
    size_t table_count;
} lr_construction_vtables;
typedef struct lr_vtt_entry {
    int construction;
    unsigned table;
} lr_vtt_entry;
typedef struct lr_sub_vtt {
    const lr_record_id* base;
    uint64_t offset;
    unsigned first;
} lr_sub_vtt;
typedef struct lr_virtual_tables {
    const lr_vtable* vtables;
    size_t vtable_count;
    const lr_vbtable* vbtables;
    size_t vbtable_count;
    const lr_vtordisp* vtordisps;
    size_t vtordisp_count;
    const lr_construction_vtables* constructions;
    size_t construction_count;
    const lr_vtt_entry* vtt;
    size_t vtt_count;
    const lr_sub_vtt* sub_vtts;
    size_t sub_vtt_count;
} lr_virtual_tables;
LR_API lr_status lr_virtual_tables_of(lr_session* session, const lr_record_id* record, const lr_virtual_tables** out);
LR_API lr_status lr_vtable_entry_symbol(lr_session* session, const lr_vtable_entry_id* entry, const char** out);

/* A class of the host's own: derived_class(). */
typedef struct lr_derived_class {
    const lr_record_id* record;
    const lr_function_id* const* functions; /* one for each that was asked for */
    size_t function_count;
} lr_derived_class;
LR_API lr_status lr_derived_class_of(lr_session* session, const char* name, const lr_record_id* base, const lr_function_id* const* functions,
                                 size_t function_count, const lr_derived_class** out);

/* ---- Pointers to members ---- */

typedef enum lr_member_pointer_field_kind {
    LR_MEMBER_POINTER_FUNCTION, LR_MEMBER_POINTER_OFFSET, LR_MEMBER_POINTER_VBPTR_OFFSET, LR_MEMBER_POINTER_VBTABLE_OFFSET
} lr_member_pointer_field_kind;
typedef struct lr_member_pointer_field {
    lr_member_pointer_field_kind kind;
    unsigned offset;
    unsigned size;
    int64_t null;
} lr_member_pointer_field;
typedef struct lr_member_pointer_layout {
    const lr_member_pointer_field* fields;
    size_t field_count;
} lr_member_pointer_layout;
typedef struct lr_member_pointer_use {
    int virtual_field;
    const lr_pointer_step* way;
    size_t way_count;
    int skip_unless;
    unsigned shift;
} lr_member_pointer_use;
typedef struct lr_member_pointer_value {
    const lr_member_pointer_value_id* id; /* for lr_member_pointer_symbol() */
    const int64_t* numbers;
    size_t number_count;
    const lr_function_id* function;
    lr_special_symbol thunk;
} lr_member_pointer_value;
typedef struct lr_member_pointer_case {
    int64_t from_vbtable_offset;
    int64_t add;
    int64_t vbptr_offset;
    int64_t vbtable_offset;
} lr_member_pointer_case;
typedef struct lr_member_pointer_conversion {
    const lr_member_pointer_case* cases;
    size_t case_count;
} lr_member_pointer_conversion;
LR_API lr_status lr_member_pointer_layout_of(lr_session* session, lr_qual_type type, const lr_member_pointer_layout** out);
LR_API lr_status lr_member_pointer_use_of(lr_session* session, lr_qual_type type, const lr_member_pointer_use** out);
/* member_pointer_to(), to a function and to what is at `offset` in `in`. */
LR_API lr_status lr_member_pointer_to_function(lr_session* session, lr_qual_type type, const lr_function_id* function,
                                               const lr_member_pointer_value** out);
LR_API lr_status lr_member_pointer_to_field(lr_session* session, lr_qual_type type, const lr_record_id* in, uint64_t offset,
                                            const lr_member_pointer_value** out);
LR_API lr_status lr_member_pointer_symbol(lr_session* session, const lr_member_pointer_value_id* value, const char** out);
LR_API lr_status lr_member_pointer_conversion_of(lr_session* session, lr_qual_type from, lr_qual_type to, const lr_member_pointer_conversion** out);

/* ---- Constructors, destructors and arrays ---- */

typedef enum lr_object_role { LR_ROLE_COMPLETE, LR_ROLE_BASE } lr_object_role;
typedef struct lr_structor_call {
    lr_structor_variant variant;
    int64_t this_offset;
    int most_derived;
    bool leaves_virtual_bases;
} lr_structor_call;
LR_API lr_status lr_structor_call_of(lr_session* session, const lr_record_id* record, lr_function_kind kind, lr_object_role role, lr_structor_call* out);
LR_API lr_status lr_unwritten_structor(lr_session* session, const lr_record_id* record, lr_function_kind kind, const lr_function_id** out);

typedef struct lr_array_cookie {
    uint64_t size;
    int64_t count_offset;
    int64_t element_size_offset;
} lr_array_cookie;
LR_API lr_status lr_array_cookie_of(lr_session* session, lr_qual_type element, lr_array_cookie* out);

typedef struct lr_allocation {
    const lr_function_id* function;
    uint64_t fixed_size; /* Allocation::size() is fixed_size + count * size_per_element */
    uint64_t size_per_element;
    uint64_t align;
} lr_allocation;
LR_API lr_status lr_allocation_of(lr_session* session, lr_qual_type type, lr_operator which, const lr_allocation** out);

/* ---- Type info ---- */

typedef enum lr_linking { LR_LINKING_SHARED, LR_LINKING_INTERNAL, LR_LINKING_RUNTIME } lr_linking;
typedef enum lr_type_info_field_kind {
    LR_TYPE_INFO_VTABLE, LR_TYPE_INFO_NAME, LR_TYPE_INFO_FLAGS, LR_TYPE_INFO_BASE_COUNT, LR_TYPE_INFO_BASE_TYPE, LR_TYPE_INFO_BASE_OFFSET,
    LR_TYPE_INFO_POINTEE, LR_TYPE_INFO_MEMBER_OF, LR_TYPE_INFO_SPARE, LR_TYPE_INFO_SIGNATURE, LR_TYPE_INFO_TABLE_OFFSET,
    LR_TYPE_INFO_VTORDISP, LR_TYPE_INFO_TYPE, LR_TYPE_INFO_HIERARCHY, LR_TYPE_INFO_SELF, LR_TYPE_INFO_HIERARCHY_FLAGS, LR_TYPE_INFO_BASES,
    LR_TYPE_INFO_DESCRIPTOR, LR_TYPE_INFO_CONTAINED_BASES, LR_TYPE_INFO_OFFSET_IN_BASE, LR_TYPE_INFO_VBPTR_OFFSET,
    LR_TYPE_INFO_VBTABLE_OFFSET, LR_TYPE_INFO_ATTRIBUTES
} lr_type_info_field_kind;
typedef enum lr_type_info_form { LR_FORM_NUMBER, LR_FORM_ADDRESS, LR_FORM_IMAGE_RELATIVE } lr_type_info_form;
typedef struct lr_type_info_field {
    lr_type_info_field_kind kind;
    lr_type_info_form form;
    unsigned offset;
    unsigned size;
    int64_t value;
    lr_special_symbol symbol;
} lr_type_info_field;
typedef struct lr_type_info_object {
    lr_special_symbol symbol;
    lr_linking linking;
    const lr_type_info_field* fields;
    size_t field_count;
    const char* text;
    size_t text_length;
} lr_type_info_object;
typedef struct lr_type_info {
    const lr_type_info_object* objects;
    size_t object_count;
} lr_type_info;
LR_API lr_status lr_type_info_of(lr_session* session, lr_qual_type type, const lr_type_info** out);

/* ---- Wrappers: wrappers.hpp ---- */

typedef struct lr_result_layout {
    uint64_t size;
    uint64_t align;
    uint64_t state_offset;
    unsigned state_size;
    int64_t value_state;
    int64_t exception_state;
    int64_t other_state;
    uint64_t value_offset;
    uint64_t text_offset;
    uint64_t length_offset;
} lr_result_layout;
typedef enum lr_wrapper_way { LR_WAY_CALLS, LR_WAY_DEFINES, LR_WAY_DEFINES_OWN, LR_WAY_CALLS_FOR_PART } lr_wrapper_way;
typedef struct lr_wrapper_item {
    const lr_function_id* function; /* or */
    const lr_variable_id* variable; /* the wrapper returns its address. With LR_SYMBOL_IN_EACH_FILE: of the one in the wrappers' own file, another object than the library's */
    const lr_result_layout* result; /* null: the usual one */
    lr_wrapper_way way;
} lr_wrapper_item;
typedef struct lr_wrapper_request {
    const char* unit;
    const char* const* includes;
    size_t include_count;
    const lr_wrapper_item* items;
    size_t item_count;
    const char* error; /* null: ::std::runtime_error */
} lr_wrapper_request;
typedef struct lr_wrapper {
    lr_status status; /* with another than LR_OK `message` says why it is not in the source, and the rest is null */
    const char* message;
    const lr_function_id* function;
    const lr_function_id* defined;
    lr_result_layout result;
} lr_wrapper;
typedef struct lr_wrappers {
    const char* source;
    size_t source_length;
    const lr_wrapper* items; /* one for each that was asked for */
    size_t item_count;
} lr_wrappers;
LR_API lr_status lr_write_wrappers(lr_session* session, const lr_wrapper_request* request, const lr_wrappers** out);

#ifdef __cplusplus
}
#endif
#endif
