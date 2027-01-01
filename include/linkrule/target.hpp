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

enum class Flag { Default, Off, On };

// Compiler flags that change answers. Default is what the compiler does by itself with that standard.
struct Flags {
    // MSVC: On is /permissive, Off is /permissive-, which it has by itself from C++20 on and new Visual Studio projects in every standard.
    // It changes the size of some classes with unnamed bit-fields or [[msvc::no_unique_address]].
    Flag permissive = Flag::Default;
};

struct Target {
    Arch arch = Arch::X86_64;
    OS os = OS::Linux;
    Env env = Env::Gnu;
    Compiler compiler = Compiler::Gcc;
    int compiler_major = 0; // MSVC: the _MSC_VER form, 19.44 is major 19 minor 44
    int compiler_minor = 0;
    int cxx_std = 17; // 11, 14, 17, 20, 23, 26: the standard the OTHER side was compiled with
    Flags flags;      // and its flags
    // Answer also where no compiler has confirmed this kind of answer (evidence.hpp), such as for one that is newer than this
    // library. Without it that is Errc::Unverified. What is known to be wrong stays declined with it, too.
    bool accept_unverified = false;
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

// The document that says where arguments travel.
enum class CallRules { Win64, SysV64, Aapcs64, Unknown };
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

// Of which template parameters with `auto` a Microsoft name says the type of the value, $MH04 and not $04 for 5. Plain: of `auto`
// itself, not of `auto*`, `auto&` or an empty pack. Unknown: no compiler of that version was seen.
enum class AutoArgs { All, Plain, Unknown };

// AArch64: how a homogeneous class is aligned on the stack. Natural: as AAPCS64 5.6 says, see bases_align_args. Elements: as
// one of its elements. Larger: as whichever of the two asks for more. va_arg always looks for the natural one.
enum class HomogeneousAlign { Natural, Elements, Larger };

// How an Itanium construction vtable names the base when the class before it already did. Substituted: like any other type.
// InFull: written again, with substitutions only inside. Unknown: no compiler of that version was seen.
enum class ConstructionBase { Substituted, InFull, Unknown };

// What new[] keeps in front of an array whose elements need a destructor. Itanium: the count, right in front of the first
// element. ItaniumWithSize: the size of an element at the start of the memory and the count behind it. Microsoft: the count at
// the start of the memory.
enum class ArrayCookies { Itanium, ItaniumWithSize, Microsoft };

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
    bool has_float128; // __float128 as a type of its own
    bool has_float16;  // _Float16 in C++

    CallRules call_rules;              // of a function without a calling convention attribute
    bool has_sysv_abi, has_ms_abi;     // the attributes that choose a convention on x86-64
    bool has_vectorcall;               // as a convention of its own, not another word for the ordinary one
    bool vectorcall_returns_any_class; // homogeneous classes come back in vector registers whatever their constructors, and
                                       // from member functions too; else only those that would come back in rax
    bool vectorcall_heeds_copies;      // a homogeneous class with a copy of its own goes by address, as everywhere else
    bool vectorcall_keeps_late_slots;  // homogeneous classes past the sixth argument have a slot on the stack even
                                       // when they travel in registers
    bool vectorcall_loses_sixth_vector; // a vector as sixth argument: with /EHsc the caller passes its address if another
                                        // argument is a temporary with a destructor, but the callee still reads xmm5
    bool vectorcall_counts_written;    // homogeneous classes get what the first six written arguments and `this` leave,
                                       // although behind a return slot the sixth of them is on the stack
    bool args_extended_to_int;         // the sender extends bool, char and short arguments to 32 bits (never in Win64)
    bool scoped_enums_extended;        // whether that includes a small enum class
    bool results_extended_to_int;      // the same for returned values
    bool win64_float128_in_memory;     // a returned __float128 goes to the return slot, not to xmm0
    bool win64_long_double_in_memory;  // the same for the 80-bit long double; else it comes back in st(0)
    bool win64_named_floats_twice;     // in a variadic function named floating-point arguments, too, also travel in the
                                       // integer register; those for `...` always do
    bool win64_unnamed_floats_once;    // but not if the function has no named parameter at all: then not even those
    bool win64_empty_args_skip_stack;  // a class without data takes a register but no room on the stack,
                                       // and is not returned at all
    bool win64_small_vectors_by_address; // an 8-byte vector argument, in 16 aligned bytes; it is returned in xmm0
    bool win64_float_pairs_by_address;    // the same for a vector of two floats only, which is returned in rax
    bool win64_int_vectors_widened;       // an 8-byte vector of integers has elements of twice the size on its way
    bool win64_lone_floats_in_xmm;        // a struct of one float or double travels like that number, not like an integer
    bool float_pairs_in_classes_are_memory; // System V: a class with a vector of two floats has class MEMORY
    bool win64_int128_by_address;         // else by value, in a way of the compiler's own, about which nothing is known
    bool vectors_are_classes;            // __m128 is a union: a member function returns it through the slot
    bool results_need_trivial_copy;      // Microsoft: plain data whose copy needs code is not returned in rax
    bool unnamed_bitfields_are_integers; // System V tells to ignore them; GCC does not, if they have a width. A class with
                                         // nothing else then travels, too, while in Win64 the same GCC takes it for empty
    bool zero_bitfields_fill_unions;     // in a union even one of no width is an integer
    bool homogeneous_counts_unnamed;     // AArch64 and __vectorcall: a union of a float and an unnamed bit-field is not
    bool homogeneous_counts_empty;       // AArch64 and __vectorcall: a union with an empty class in it is not homogeneous
    bool homogeneous_counts_empty_bases; // nor is a class with an empty base anywhere in it
    bool homogeneous_counts_empty_fields; // nor one with an empty [[no_unique_address]] member
    bool homogeneous_lone_vectors;        // but a struct of a single vector travels like that vector even then
    unsigned empty_args_on_stack_above;  // System V: a class without data takes no place, unless it is larger than this:
                                         // then it takes its size on the stack. As a result only above 16 bytes
    bool va_arg_skips_empty;             // System V: va_arg goes past room for a class without data that was not passed
    bool nullptr_stays_unnamed;          // a nullptr_t for `...` does not become a void*, so the next holds for it as well
    bool nullptr_is_memory;              // System V: nullptr_t has class MEMORY. A class with one goes on the stack. Alone it
                                         // still takes a register, but one the compiler does not count: a later value for
                                         // which it then expects room is torn apart
    bool atomics_are_memory;             // System V: Clang does not look inside _Atomic: a class with such a field has class MEMORY, and alone
                                         // it is not counted either, see nullptr_is_memory
    bool float128_is_memory;             // System V: the same for __float128, and va_arg does not find it either
    bool half_empty_floats_uncounted;    // System V: the same for a class with floating-point data in its second 8 bytes only
    bool va_arg_misreads_half_empty;     // System V: va_arg gets the first 8 bytes of a class that only has data in the second
    bool vector_bases_in_registers;    // System V: so does a class above 16 bytes whose only data are vectors in its bases,
                                       // or numbers in one before them; the document sends it to memory
    bool sysv_int128_stays_whole;      // System V: an __int128 without two registers left goes to the stack, on 16 bytes, and
                                       // the last register to a later value; else nothing is known about it
    bool sysv_x87_results_moved;       // System V: a returned long double does not come back in st(0), but through a hidden
                                       // slot in the first argument's register
    bool lone_x87up_is_sse;            // System V: the upper half of a long double that shares its lower half with something
                                       // else; since revision 0.98 the whole value goes to memory instead
    bool wide_args_start_even;         // AArch64: a 16-byte aligned argument starts at an even x register
    bool bases_align_args;             // for that, the alignment of a base counts as that of a member does
    bool empty_bases_align_args;       // and so does that of an empty base
    bool empty_fields_align_args;      // and that of an empty [[no_unique_address]] member
    HomogeneousAlign homogeneous_align;
    bool lone_element_aligns_twice;    // of one element: without optimization it is aligned as that, with it naturally
    bool va_arg_aligns_above_16;       // of a homogeneous class for `...`: va_arg looks at a multiple of 32 or more if it is
                                       // aligned so, but nobody aligns the stack to more than 16
    bool va_start_misses_padding;      // of a class aligned to more than 16, a named one: the room left before it on the stack
    bool stack_args_packed;            // named scalars on the stack only take their own size, not 8 bytes
    bool empty_args_ignored;           // AArch64: a class without data takes no place, instead of a register
    bool empty_args_are_a_byte;        // AArch64: an empty class travels as one byte, whatever its size. One with nothing but
                                       // unnamed bit-fields counts as empty here and in the next
    bool empty_results_ignored;        // AArch64: such a class is not returned at all, instead of by its size
    bool variadic_args_on_stack;       // all of them, even with registers left
    bool has_complex; // _Complex in C++
    unsigned max_padded_atomic; // _Atomic(T) up to this size takes a power of two, and is aligned to it; 0: C++ has no _Atomic here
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
    bool pod_allows_atomics;              // a field of _Atomic(T). By the C++11 rule it never matters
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
    // GCC works out what an implicit copy, move or assignment does when it is first used. If that calls a template of a part, the
    // class stops being trivially copyable there, and not before: declined.
    bool template_copies_seen_late;
    // Clang: a deleted copy that takes the class by value, or a deleted move from `const T&&`, counts as one that needs code.
    bool unusual_copies_need_code;
    // Clang: only a defaulted copy that takes `const T&` can do without code, not one that takes `T&` or `const volatile T&`.
    // Before 15 (CWG 2171, -fclang-abi-compat=14), and Apple's still.
    bool other_copies_need_code;
    // A class with an anonymous union whose move cannot exist has none itself, and is not trivially copyable for that. Else, and
    // with a named union always, it copies the union.
    bool anonymous_members_are_own;
    bool nested_anonymous_unknown; // Clang does so only at some depths of anonymous members in others, so those are declined
    bool anonymous_assigns_unknown; // Clang before 8 can take a class for assignable whose anonymous member is not; declined
    // Microsoft's compiler: whether a class is passed by address goes by the copy constructor that is declared last. Else one that
    // needs no code is enough.
    bool last_copy_decides_calls;
    // `T& operator=(T)`: it is no choice where no constructor of T takes the object, say a const one if there is only T(T&).
    bool assigned_values_ask_ctors;
    bool assigned_values_are_destroyed; // and T cannot be assigned if its destructor cannot be used
    bool explicit_ctors_end_pod; // for plain data: so does any constructor that is `explicit`, also a defaulted or deleted one
    bool deleted_templates_are_ctors; // for plain data: a deleted constructor template is as good as a constructor
    // Microsoft's compiler: in a union an array without a size, or of size 0, takes the room of one element.
    bool empty_arrays_fill_unions;
    // Whether a class is passed by address goes by its copy constructor and destructor alone, as before C++11. A move that
    // needs code does not count.
    bool calls_ignore_moves;
    bool has_trivial_abi; // knows [[clang::trivial_abi]]
    // A const member of class type makes an implicit move assignment need code, so the class is not trivially copyable.
    bool const_members_move_by_code;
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
    // Virtual tables. GCC writes 0 for the destructors of an abstract class and of a class under construction.
    bool unusable_destructors_are_zero = false;
    bool constructions_have_vcall_offsets = false; // Clang, for a virtual base, although nothing uses them there
    // Clang: `void f()` and `void f() __restrict` have a vcall offset each, though one overrides the other.
    bool restrict_splits_vcall_offsets = false;
    // GCC: which slots nobody calls through is seen in the class by itself, also while it is under construction in another.
    bool constructions_keep_own_slots = false;
    bool converting_slots_follow_their_class = false; // GCC: and in a slot whose result is converted, by the class it is from
    // cl leaves out parts of what a thunk needs while an object is being constructed. Which ones is only known for some, and
    // the others have no name here (docs/verification.md).
    bool vtordisp_thunks_are_partial = false;
    // cl: where a virtual base is reached in several ways and a class off the first one converts a result, a slot is there twice or
    // loses its conversion. Such classes are declined.
    bool covariant_ways_are_mixed_up = false;
    // Microsoft: once an override has got a slot of its own because its result needs converting, each one below gets another.
    // Without this only one whose result is another type.
    bool covariant_slots_repeat = false;
    // The order of a virtual table, see Record::earlier_names.
    bool mentioned_classes_move_slots = false; // `struct f *p;` counts like a declaration of f in the class
    bool used_names_hide_functions = false;    // after `using B::t;` of what is no function a virtual function t cannot be called and has no slot
    bool implicit_equality_is_first = false;   // of the new functions of a class, not the last one
    // Clang for Windows: the types of vectors have their alignment from an attribute, as __m128 does, and #pragma pack does not
    // lower that. An array of them loses it before 11. Before 8 a single one can, too, depending on how the type is written.
    bool vector_arrays_lose_alignment = false;
    bool vector_alignment_is_unknown = false;
    bool tables_have_scalar_destructors = false; // ??_G, where nothing is adjusted; the others have ??_E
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
    // A field or base that cannot be where it should, because an empty class there would meet another of its type, moves on by
    // the alignment that its type has without packing (GCC), or by the one it has in this class.
    bool moved_parts_ignore_packing;
    bool overlapping_fields_end_at_bits; // GCC: what follows such a field starts right after its last bit-field, which one
                                         // wider than its type ends as if it had the width of the type
    SpannedBases overlapping_fields_span_virtual_bases; // what follows such a field starts after these virtual bases
    bool overlapping_fields_keep_padding; // a class reaches to the end of a [[no_unique_address]] field with its padding
    bool aligned_empty_fields_unknown; // GCC 9 leaves out the alignas of an empty [[no_unique_address]] field; declined
    bool unpackable_field_ends_packed;  // GCC: a class with a field that packed does not reach is not packed itself
    bool declared_empty_bases_move_vbptr; // Microsoft since 19.51: its vbtable pointer follows the last base in memory, not
                                          // the last one declared
    // Clang for Windows before 18: every empty base of such a class is at 0, also one that still takes room behind the others
    // because it has several empty ones itself. Since then, and with Microsoft's, that one is where it takes the room.
    bool declared_empty_bases_start_at_zero;
    bool declared_empty_bases_hide_edges; // a class with __declspec(empty_bases) never starts or ends with something empty
    bool virtual_bit_in_offset;         // Itanium, Arm and WebAssembly: a pointer to member function marks a virtual one in
                                        // the lowest bit of the offset, not of the address, which may be odd there
    bool null_data_member_by_class;     // Microsoft ABI: a null pointer to a data member of a class that has virtual
                                        // functions is 0, where the vtable pointer is, not -1. Not if it has several fields
    bool converted_pointers_have_vbptr; // Microsoft's compiler: a pointer to member converted between two classes with virtual
                                        // bases has the place of the vbtable pointer also where nothing reads it
    // Clang for Microsoft's ABI works out a wrong pointer to member where it needs a constant, though it converts right when the
    // program runs: it loses the way over several levels of bases, and between data pointers with several fields any way at all.
    bool constant_conversions_lose_levels, constant_conversions_lose_fields;
    bool member_pointers_ask_offsets;   // Microsoft ABI: several bases that all sit at offset zero count as one
    bool member_pointers_fixed_in_class; // of that: a use inside the class decides the form, before a new vtable pointer moves the bases
    // [[msvc::no_unique_address]] as Microsoft's compiler itself does it, which Clang only approximates.
    bool msvc_overlapping_fields;
    bool overlapping_fields_see_inside; // of that: an empty field also avoids its type inside other fields and those of bases
    bool overlapping_fields_take_room;  // of that: an empty field that did not fit at the start pushes the next one

    // Constructors, destructors and arrays
    bool structors_return_this; // Itanium: constructors and destructors do, except for the deleting one
    ArrayCookies array_cookies;
    unsigned max_array_cookie;  // cl before C++17: an array of a class aligned to more is not aligned to more; 0 for no limit
    // GCC: whether an array has a cookie because operator delete[] takes its size is asked of `(void*, size_t)` and `(void*)`
    // alone, although delete[] may choose one that takes the alignment, too.
    bool cookies_ignore_aligned_delete;
    unsigned aligned_new_above; // a type aligned to more uses the operator new that takes the alignment; 0: there is none
    bool has_sized_delete;      // `delete` calls the global operator delete that takes the size

    // Names
    bool underscore_prefix;     // every symbol starts with one more '_'
    bool noexcept_in_names;     // of function types: part of the type since C++17
    bool convs_in_names;        // ms_abi and sysv_abi are written where they are not the default
    bool win64_is_default_conv; // which of ms_abi and sysv_abi is the ordinary convention
    bool restrict_in_function_types; // void (C::*)() __restrict has the word in its name. Others lose it, or not everywhere
    bool windows_entry_points;  // wmain, WinMain, wWinMain and DllMain are C names, as main is everywhere
    bool thread_locals_emulated; // perhaps: then the symbol of one is __emutls_v.NAME, but only the system's version or how
                                 // the compiler was built tells
    // Microsoft names
    bool intel_vectors_in_names;  // __m128 and the like have names of their own
    bool restrict_tells_params;   // void(int* __restrict) and void(int*) are different types to a back-reference
    bool unaligned_follows_spelling; // `__unaligned int*` has an F, but with `typedef __unaligned int U` a `U*` has not: declined. `U` itself never has it
    bool array_quals_in_variables; // `const int (*v)[2]` ends with the const of the elements
    bool c_scopes_are_plain;       // a name in an extern "C" function: Clang writes that function the same way for all
    unsigned longest_name;         // a longer symbol is replaced by its hash
    bool reference_args_differ;    // a variable that a template argument refers to is $E, not $1 as for a pointer to it
    DeducedResults deduced_results;
    AutoArgs auto_args;
    bool null_data_member_by_template; // as an argument of a function template a null pointer to a data member is always 0
    bool operators_name_their_thunks;  // the thunk behind a pointer to a virtual operator starts with its name, not with ??_9
    bool compiler_names_counted;       // $TSS0 and $RT1 are names that later ones refer back to, as they do to any other
    bool guards_follow_linkage; // a thread_local is not shared if the outermost function, or one around a class in the template
                                // arguments, is in one file: cl only looks at the function itself
    bool covariant_thunks_are_public;  // whatever the access of the function
    bool type_info_keeps_array_quals;  // typeid(const int[3]) is not typeid(int[3])
    bool hidden_bases_by_class;        // which bases type info calls not visible: cl asks for the class, by any way to it
    bool type_info_hashes_names;       // cl: a text above longest_name in type info, too, is replaced by the hash of the name
    bool type_info_has_unmoved_bases;  // Microsoft since 19.51: a base that empty_base_stays_inside moves is in type info where
                                       // it was before, and so dynamic_cast finds it one byte behind where it is
    // The rest of type info is about Itanium.
    bool type_info_marks_internal;     // GCC: `*` in front of the name of a type that no other file can have
    bool type_info_marks_shared;       // Apple, 64-bit Arm: the highest bit of the address of the name
    bool type_info_forgets_method_quals; // GCC: of a pointer to member function, const, volatile, & and noexcept
    bool type_info_sees_shared_once;   // GCC: the bases of a virtual base that comes twice do not count as coming twice
    // GCC: a pointer to an array is incomplete if the array is; one to a pointer to member function never is
    bool incomplete_like_the_language;
    bool incomplete_names_are_shared;  // GCC: the name of an incomplete type, unlike its type info
    bool incomplete_specializations_unclear; // GCC: whether the type info of one is shared depends on the version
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
    bool functions_named_early;    // a function can be named before its deduced result is known, and has no tags from it then,
                                   // nor has anything in it or declared with a class of it. Otherwise its own name and those of
                                   // its variables have them, and only names with something else of it in them may not: its
                                   // classes, whatever uses those
    bool tags_by_declaration;      // which ABI tags a name already has: GCC looks at the declarations and their scopes,
                                   // Clang at the text it wrote, where a substitution hides them
    bool member_template_args_new; // a member template as an argument is not the component it is in front of its own
                                   // arguments, so neither replaces the other
    bool tags_on_template_args;    // a template as an argument is written with its ABI tags
    // In front of an argument of a function template: its parameter, if the argument does not show it (TemplateArg::deduced_type
    // and unlike_param).
    bool declares_empty_packs;     // of an empty pack, unless it is one of plain types: TpTni for `int...`
    bool declares_unlike_params;   // of others: TnDa for `auto`
    bool declares_params_in_nested_names; // all this also in names with N...E, of templates in namespaces and classes; GCC: global ones and those directly in std alone
    bool declares_dependent_types; // also of a value whose type depends on another parameter; GCC writes those as ever
    bool tags_on_unscoped_templates; // so is a function template directly in the global namespace or std
    ConstructionBase construction_base;
    bool temporaries_guarded;      // the temporary of a reference has a guard variable of its own
    bool c_variables_keep_scope;   // the guard or thread wrapper of an extern "C" variable has its namespace in the name
    bool anonymous_names_marked;   // a name with L for being internal: also functions, their templates and variables in
                                   // an anonymous namespace, not only constants
};

Result<AbiFacts> facts_for(const Target& target);

} // namespace linkrule
