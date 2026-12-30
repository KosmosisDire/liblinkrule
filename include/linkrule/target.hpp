// What code is being linked with (Target), and what that means for the rules (AbiFacts).
//
// facts_for() is the ONLY place that looks at an OS, a compiler, its version or the language standard. Every
// rule reads facts instead. Two compiler versions that behave the same give equal facts, so nothing is written
// twice, and a difference between versions is one named fact.
#pragma once
#include <cstdint>
#include <string>

#include "linkrule/result.hpp"

namespace linkrule {

enum class Arch { X86_64, AArch64, Wasm32, X86, Arm, RiscV64 };
enum class OS { Windows, Linux, MacOS, Android, IOS, Wasi };
enum class Env { Msvc, Gnu, Musl, None }; // Windows: Msvc or Gnu (MinGW). Linux: Gnu or Musl.
enum class Compiler { Msvc, Clang, Gcc, AppleClang }; // clang-cl is Clang with Env::Msvc

struct Target {
    Arch arch = Arch::X86_64;
    OS os = OS::Linux;
    Env env = Env::Gnu;
    Compiler compiler = Compiler::Gcc;
    int compiler_major = 0; // MSVC: the _MSC_VER form, 19.44 is major 19 minor 44
    int compiler_minor = 0;
    int cxx_std = 17; // 11, 14, 17, 20, 23, 26: the standard the OTHER side was compiled with
};

// "x86_64-windows-msvc", "aarch64-linux-gnu", "aarch64-macos", "wasm32-wasi"... Fills arch, os and env only.
Result<Target> parse_target(const std::string& name);
std::string target_name(const Target& target);

enum class CxxAbi { Itanium, Microsoft };
enum class FloatFormat { Binary64, X87, Binary128 };

struct SizeAlign {
    uint64_t size;
    uint64_t align;
};

// When a union whose members are all const can be default constructed.
enum class ConstUnion {
    Ignored,            // it always can
    NotAll,             // not when every member is const, initializer or not
    NotAny,             // not when any is const, unless some member has an initializer
    NotAnyUninitialized // not when any const member has no initializer
};

// An abstract class is never a whole object, so whether its virtual bases can be built, copied, moved or destroyed may not count
// for it (CWG1658).
enum class AbstractRule {
    Count,
    CountDestructor, // they count for the class's destructor, not for its constructors
    Ignore,    // they do not count, but a destructor of theirs that is not trivial still makes the class's own not trivial
    Microsoft, // only a pure function that the class itself declares makes it abstract here; then they do not count at all
};

// GCC and Clang decide some special members before they see that a class inherits a pure virtual function. Its virtual bases
// count for those, whatever AbstractRule says. A class that declares one itself is known to be abstract in time.
enum class InheritedPure {
    UnknownToCopies,   // Clang: to copy and move constructors that are not written
    UnknownToDefaulted // GCC: to constructors and destructors written with = default, and to a destructor that is not written
                       // where a base has a virtual one
};

// GCC and Clang for MinGW lay out bit-fields as Microsoft does, but they do not agree on every detail.
enum class SpannedBases {
    NotEmpty,
    OfTheirSize, // also empty ones; those without bases and fields have no size of their own and count up to their start
    All,         // each with at least one byte
};
enum class BitFields { SystemV, MicrosoftByClang, MicrosoftByGcc };

// When a const object of a class needs no initializer ([dcl.init] 7).
enum class ConstClass {
    Always,
    WrittenConstructor, // only with a user-provided default constructor, the rule before CWG253
    Initialized         // also when nothing in it is left without a value
};

// Whether an empty base counts as a class with fields for standard layout when it has some after all, such as empty
// [[no_unique_address]] ones.
enum class EmptyBases {
    Count,
    CountDirectly,      // but not the bases of a base
    OnlyEmptinessCounts // no empty base counts and every other does, even one that only an alignas keeps from being empty
};

// Where a field that has the type of a base keeps a class from having standard layout.
enum class BaseInField {
    First,   // the first field, compared with the direct bases only
    AtStart, // the first field and those of size zero, and the same of their classes: what the standard says
    Anywhere // every field, the fields of its class and those of bases
};

// How Microsoft names write a deduced result. AsWritten: ?A_P for auto, PEA_P for auto*, and nothing for a function that
// is not a template. Word: always ?<auto>. Unknown: no compiler of that version was seen.
enum class DeducedResults { AsWritten, Word, Unknown };

// How an Itanium construction vtable names the base when the class before it already did. Substituted: like any other type.
// InFull: written again, with substitutions only inside. Unknown: no compiler of that version was seen.
enum class ConstructionBase { Substituted, InFull, Unknown };

struct AbiFacts {
    CxxAbi cxx_abi;
    unsigned pointer_size;
    unsigned long_size;
    unsigned wchar_size;
    bool wchar_signed;
    bool char_signed;
    unsigned align_8byte_scalar; // of long long and double as a member: 4 on 32-bit x86 System V, else 8
    FloatFormat long_double_format;
    SizeAlign long_double;
    bool has_int128;
    bool has_complex; // _Complex in C++
    bool gnu_vectors; // __attribute__((vector_size)); without it only the __m64 to __m512 types exist
    unsigned max_vector_align; // 0 for no limit
    unsigned max_alignas; // a larger alignas is ignored, 0 for no limit
    BitFields bitfields; // Itanium only
    bool anonymous_bitfields_align; // an unnamed bit-field aligns the class like a named one
    bool wide_bitfields_use_int128; // a bit-field wider than its type may take the place of an __int128
    bool packs_every_array;         // the same for an array of such a class, even where the class alone is not moved
    bool packs_bases;                  // packed also takes the alignment of base classes away
    bool packs_every_field;         // packed also moves fields of a class that is not plain data
    unsigned max_register_class; // Microsoft: a class up to this size travels by value even if it has a destructor
    // Plain data for the purpose of layout (RecordTraits::abi_pod), Itanium only:
    bool pod_is_cxx11;                    // trivial and standard-layout, instead of the C++03 rule
    bool pod_forbids_alignas_with_members; // of that: alignas on a class that declares a copy, destructor or default one
    bool pod_allows_defaulted_ctors;      // a constructor that is = default or = delete keeps it
    bool pod_allows_defaulted_members;    // the same for assignments and the destructor
    bool pod_allows_user_move_assign;     // a hand-written move assignment keeps it
    bool pod_allows_field_initializers;
    bool pod_allows_overlapping_fields;   // [[no_unique_address]]
    // Trivially copyable: whether deleted operations are left out and one must be left (CWG1734). Otherwise a deleted one
    // counts as what it would have done.
    bool copyable_ignores_deleted;
    // A class whose part has a move that needs code is not trivial, even where its own move is deleted or was never
    // declared; the same for a deleted copy. Decides how it is passed, too.
    bool unusable_copies_count;
    // A const member of class type makes an implicit move assignment need code, so the class is not trivially copyable.
    bool const_members_move_by_code;
    // Whether a class is passed by address goes by its copy constructor and destructor alone, as before C++11. A move that
    // needs code does not count.
    bool calls_ignore_moves;
    // Passing, Itanium: a class with only deleted copies and moves goes by address.
    bool deleted_copies_by_address;
    // Of that: a copy that was never written counts as usable, unless a written move deletes it.
    bool unwritten_copies_count_as_usable;
    ConstUnion const_union;
    ConstClass const_class;
    bool one_initializer_fills_union;       // of ConstClass::Initialized; otherwise every member needs a value
    bool unnamed_bitfields_need_initializer; // of ConstClass::Initialized
    bool overriders_compare_classes; // of a shared virtual base's function: a class overrides for every copy of its bases
    AbstractRule virtual_bases_of_abstract;
    InheritedPure inherited_pure; // not of AbstractRule::Microsoft
    EmptyBases empty_bases_with_fields;
    BaseInField base_in_field;
    bool unnamed_bitfields_leave_empty; // a class with only unnamed bit-fields is empty, also as a base
    bool unnamed_bitfields_are_nothing; // and for standard layout it has no fields
    bool own_unnamed_bitfields_are_fields; // of the class itself, for its standard layout: they make it one with fields
    bool alignas_ends_empty;            // a class that asks for an alignment above 1 is not empty
    bool vtordisp_ignores_defaulted;    // = default is not a reason for a vtordisp, though a deleted function is
    bool repeated_bases_are_standard;   // a class may be there twice as a base and still have standard layout
    bool bitfields_align_empty_bases;   // an empty class aligned by its `int : 0` keeps that as a base; see
                                        // anonymous_bitfields_align
    bool zero_bitfields_are_fields;     // a base with nothing but `int : 0` is a class with fields for standard layout
    bool unnamed_bitfields_have_access; // an unnamed bit-field counts for standard layout, by its access and as the first
                                        // field
    bool pod_asks_access_of_unnamed_bitfields; // a class with one that is not public is no plain data
    bool packs_wide_bitfields;          // packed and #pragma pack also lower a bit-field wider than its type
    bool bitfield_padding_aligns;       // GCC: the padding of such a bit-field aligns the class like an integer where one of
                                        // its size would be aligned, even in a packed class
    bool has_overlapping_fields;         // knows [[no_unique_address]], or Microsoft's attribute for it
    bool overlapping_fields_are_unknown; // a version of Microsoft's compiler whose rules for them nobody has seen
    bool empty_base_stays_inside;        // Microsoft since 19.51: an empty base that would start at the end of the class, its
                                         // virtual bases aside, starts one byte earlier
    bool nearly_empty_by_parts;          // GCC: a class is nearly empty by what it consists of, however large that makes it
    bool overlapping_class_fields_have_size; // Clang for Microsoft's ABI: an empty class with fields of class type is not
                                         // of size zero as a [[no_unique_address]] field
    bool overlapping_arrays_are_nothing; // GCC 9: a class with only arrays of empty objects as such fields is empty as well
    bool empty_fields_stand_aside;       // GCC: an empty one is placed like a base, apart from the other fields
    bool overlapping_fields_end_at_bits; // GCC: what follows such a field starts right after its last bit-field, which one
                                         // wider than its type ends as if it had the width of the type
    SpannedBases overlapping_fields_span_virtual_bases; // what follows such a field starts after these virtual bases
    bool overlapping_fields_keep_padding; // a class reaches to the end of a [[no_unique_address]] field with its padding
    bool unpackable_field_ends_packed;  // GCC: a class with a field that packed does not reach is not packed itself
    bool declared_empty_bases_move_vbptr; // Microsoft since 19.51: its vbtable pointer follows the last base in memory, not
                                          // the last one declared
    bool declared_empty_bases_hide_edges; // a class with __declspec(empty_bases) never starts or ends with something empty
    bool member_pointers_ask_offsets;   // Microsoft ABI: several bases that all sit at offset zero count as one
    // [[msvc::no_unique_address]] as Microsoft's compiler itself does it, which Clang only approximates.
    bool msvc_overlapping_fields;
    bool overlapping_fields_see_inside; // of that: an empty field also avoids its type inside other fields and those of bases
    bool overlapping_fields_take_room;  // of that: an empty field that did not fit at the start pushes the next one

    // Names
    bool underscore_prefix;     // every symbol starts with one more '_'
    bool noexcept_in_names;     // of function types: part of the type since C++17
    bool convs_in_names;        // ms_abi and sysv_abi are written where they are not the default
    bool win64_is_default_conv; // which of ms_abi and sysv_abi is the ordinary convention
    bool windows_entry_points;  // wmain, WinMain, wWinMain and DllMain are C names, as main is everywhere
    bool thread_locals_emulated; // perhaps: then the symbol of one is __emutls_v.NAME, but only the system's version or how
                                 // the compiler was built tells
    // Microsoft names
    bool has_vectorcall;          // a convention of its own, not another word for the ordinary one
    bool intel_vectors_in_names;  // __m128 and the like have names of their own
    bool restrict_tells_params;   // void(int* __restrict) and void(int*) are different types to a back-reference
    bool array_quals_in_variables; // `const int (*v)[2]` ends with the const of the elements
    bool c_scopes_are_plain;       // a name in an extern "C" function: Clang writes that function the same way for all
    unsigned longest_name;         // a longer symbol is replaced by its hash
    bool reference_args_differ;    // a variable that a template argument refers to is $E, not $1 as for a pointer to it
    DeducedResults deduced_results;
    // As a template argument, a null pointer to a data member is written as 0 where one of these says so, else as -1.
    bool null_data_member_by_class;    // for a class that has virtual functions
    bool null_data_member_by_template; // for a function template, whatever the class
    bool compiler_names_counted;       // $TSS0 and $RT1 are names that later ones refer back to, as they do to any other
    bool guards_follow_linkage; // a thread_local is not shared if the outermost function, or one around a class in the template
                                // arguments, is in one file: cl only looks at the function itself
    bool covariant_thunks_are_public;  // whatever the access of the function
    bool type_info_keeps_array_quals;  // typeid(const int[3]) is not typeid(int[3])
    bool static_members_start_over; // as template arguments they neither use nor make back-references
    bool temporaries_counted_by_file; // the temporary of a reference has a number that depends on the whole source file
    // The rest is about Itanium names, where compilers differ from each other.
    bool default_conv_unclear;     // whether sysv_abi or ms_abi is written where it is the default depends on the rest
                                   // of the source file
    bool converted_args_written;   // how a template argument becomes the parameter's type: that an array decays, and for
                                   // function templates any other conversion
    bool auto_is_component;        // auto and decltype(auto) in a result take a substitution number, as a class does
    bool nullptr_arg_has_zero;     // nullptr as a template argument is LDn0E, not LDnE
    bool unified_structor_locals;  // a local name in a constructor says C4 (all variants), not C1
    bool long_double_is_float128;  // long double is written 'g', as __float128 is
    bool linkage_in_names;         // tags implied by a type are only written with external linkage, and a constant
                                   // without it is marked L
    bool volatile_constants_marked; // const volatile counts as a constant there
    bool implied_tags_unclear;     // those of a type with several or with a tagged template, and in local names,
                                   // conversions and thunks
    bool tags_by_declaration;      // which ABI tags a name already has: GCC looks at the declarations and their scopes,
                                   // Clang at the text it wrote, where a substitution hides them
    bool member_template_args_new; // a member template as an argument is not the component it is in front of its own
                                   // arguments, so neither replaces the other
    bool tags_on_template_args;    // a template as an argument is written with its ABI tags
    bool tags_on_unscoped_templates; // so is a function template directly in the global namespace or std
    ConstructionBase construction_base;
    bool temporaries_guarded;      // the temporary of a reference has a guard variable of its own
    bool c_variables_keep_scope;   // the guard or thread wrapper of an extern "C" variable has its namespace in the name
    bool anonymous_names_marked;   // a name with L for being internal: also functions, their templates and variables in
                                   // an anonymous namespace, not only constants
};

Result<AbiFacts> facts_for(const Target& target);

} // namespace linkrule
