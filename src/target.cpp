#include "evidence.hpp"

#include <vector>

namespace linkrule {

namespace {
template <class E> struct Name {
    E value;
    const char* text;
};

const Name<Arch> kArchs[] = {{Arch::X86_64, "x86_64"}, {Arch::AArch64, "aarch64"}, {Arch::Wasm32, "wasm32"},
                             {Arch::X86, "i686"},      {Arch::Arm, "arm"},         {Arch::RiscV64, "riscv64"}};
const Name<OS> kSystems[] = {{OS::Windows, "windows"}, {OS::Linux, "linux"}, {OS::MacOS, "macos"},
                             {OS::Android, "android"}, {OS::IOS, "ios"},     {OS::Wasi, "wasi"}};
const Name<Env> kEnvs[] = {{Env::Msvc, "msvc"}, {Env::Gnu, "gnu"}, {Env::Musl, "musl"}};

template <class E, size_t N> bool find(const Name<E> (&names)[N], const std::string& text, E& out) {
    for (const Name<E>& n : names)
        if (text == n.text) {
            out = n.value;
            return true;
        }
    return false;
}

template <class E, size_t N> const char* text_of(const Name<E> (&names)[N], E value) {
    for (const Name<E>& n : names)
        if (n.value == value) return n.text;
    return "";
}

std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> parts(1);
    for (char c : s) {
        if (c == '-') parts.push_back(std::string());
        else parts.back() += c;
    }
    return parts;
}

bool env_fits(OS os, Env env) {
    if (os == OS::Windows) return env == Env::Msvc || env == Env::Gnu;
    if (os == OS::Linux) return env == Env::Gnu || env == Env::Musl;
    return env == Env::None;
}
} // namespace

Result<Target> parse_target(const std::string& name) {
    const std::vector<std::string> parts = split(name);
    Target t;
    t.env = Env::None;
    const bool ok = (parts.size() == 2 || parts.size() == 3) && find(kArchs, parts[0], t.arch) &&
                    find(kSystems, parts[1], t.os) && (parts.size() == 2 || find(kEnvs, parts[2], t.env)) &&
                    env_fits(t.os, t.env);
    if (!ok) return invalid("unknown target '" + name + "'; expected a name such as x86_64-windows-msvc");
    return t;
}

std::string target_name(const Target& t) {
    std::string s = std::string(text_of(kArchs, t.arch)) + "-" + text_of(kSystems, t.os);
    if (t.env != Env::None) s += std::string("-") + text_of(kEnvs, t.env);
    return s;
}

Result<AbiFacts> facts_for(const Target& t) {
    const bool windows = t.os == OS::Windows;
    const bool apple = t.os == OS::MacOS || t.os == OS::IOS;
    const bool arm = t.arch == Arch::Arm || t.arch == Arch::AArch64;
    const bool x86 = t.arch == Arch::X86 || t.arch == Arch::X86_64;
    const bool bits64 = t.arch == Arch::X86_64 || t.arch == Arch::AArch64 || t.arch == Arch::RiscV64;

    if (!env_fits(t.os, t.env)) return invalid("the environment does not belong to this operating system");
    if (t.compiler == Compiler::Msvc && t.env != Env::Msvc) return invalid("MSVC only targets the msvc environment");
    if (t.compiler == Compiler::Gcc && t.env == Env::Msvc) return unsupported("GCC has no msvc environment");
    if (t.compiler == Compiler::AppleClang && !apple) return unsupported("Apple's Clang for a system that is not Apple's");
    if (t.compiler != Compiler::Msvc && t.flags.permissive != Flag::Default) return invalid("/permissive is a flag of MSVC");
    if (t.cxx_std < 11) return unsupported("C++ before C++11");

    // Microsoft's version as one number: 19.29 is 1929. Zero for the others.
    const unsigned msvc = t.compiler == Compiler::Msvc ? t.compiler_major * 100 + t.compiler_minor : 0;

    // What follows it, and not the standard. That was asked of 19.43 and 19.50 for each fact of cl's that differs between standards.
    const bool strict_msvc = msvc && !is_permissive(t.flags, t.cxx_std);

    AbiFacts f;
    f.cxx_abi = t.env == Env::Msvc ? CxxAbi::Microsoft : CxxAbi::Itanium;
    f.pointer_size = bits64 ? 8 : 4;
    f.long_size = windows ? 4 : f.pointer_size;

    f.wchar_size = windows ? 2 : 4;
    f.wchar_signed = !windows && (apple || !arm);
    // Arm and RISC-V chose unsigned char; Windows and Apple kept it signed everywhere.
    f.char_signed = windows || apple || x86 || t.arch == Arch::Wasm32;
    f.align_8byte_scalar = t.arch == Arch::X86 && !windows ? 4 : 8;

    // The format follows the psABI of the processor, except where the OS made long double equal to double.
    if (t.env == Env::Msvc || (apple && arm) || t.arch == Arch::Arm || (windows && arm) ||
        (t.os == OS::Android && t.arch == Arch::X86)) {
        f.long_double_format = FloatFormat::Binary64;
        f.long_double = SizeAlign{8, f.align_8byte_scalar};
    } else if (x86 && t.os != OS::Android) {
        f.long_double_format = FloatFormat::X87;
        f.long_double = t.arch == Arch::X86 ? SizeAlign{12, 4} : SizeAlign{16, 16};
    } else {
        f.long_double_format = FloatFormat::Binary128;
        f.long_double = SizeAlign{16, 16};
    }
    f.has_int128 = (bits64 || t.arch == Arch::Wasm32) && t.compiler != Compiler::Msvc;
    f.has_float128 = x86 && !apple && t.env != Env::Msvc;
    // Seen in GCC 12 on x86-64 and not in 11, in 13 on arm64; on x86-64 in Clang 15 and not in 14, and in Apple's 17.
    f.has_float16 = t.compiler == Compiler::Gcc          ? t.compiler_major >= (x86 ? 12 : 13)
                    : t.compiler == Compiler::AppleClang ? !x86 || t.compiler_major >= 17
                                                         : t.compiler == Compiler::Clang && (!x86 || t.compiler_major >= 15);

    f.call_rules = CallRules::Unknown;
    if (t.arch == Arch::X86_64) f.call_rules = windows ? CallRules::Win64 : CallRules::SysV64;
    if (t.arch == Arch::AArch64 && !windows) f.call_rules = CallRules::Aapcs64;
    f.has_ms_abi = t.arch == Arch::X86_64 && t.compiler != Compiler::Msvc;
    // GCC 13 for Windows stops with an internal error in many functions that are or call sysv_abi, so nothing could
    // confirm an answer. Before this is ever true for it, llvm_call has to decline its x87 results: see sysv_x87_results_moved,
    // which is LLVM's habit and not GCC's.
    f.has_sysv_abi = f.has_ms_abi && !(windows && t.compiler == Compiler::Gcc);
    f.has_vectorcall = x86 && t.env == Env::Msvc;
    // Seen in MSVC 19.43 and 19.50, and not in Clang 20.
    f.vectorcall_returns_any_class = f.vectorcall_heeds_copies =
        f.vectorcall_keeps_late_slots = f.vectorcall_loses_sixth_vector = t.compiler == Compiler::Msvc;
    f.vectorcall_counts_written = !f.vectorcall_keeps_late_slots; // Clang 20
    const bool any_clang = t.compiler == Compiler::Clang || t.compiler == Compiler::AppleClang;
    const bool apple_arm64 = apple && t.arch == Arch::AArch64;
    // System V does not ask for it in writing, but Clang relies on it in the callee and every compiler does it.
    f.args_extended_to_int = t.arch == Arch::X86_64 || apple_arm64;
    f.scoped_enums_extended = t.compiler != Compiler::Gcc; // GCC promotes the value, and these do not promote
    f.win64_float128_in_memory = t.compiler == Compiler::Gcc; // Clang 20: xmm0
    f.win64_long_double_in_memory = windows || t.compiler == Compiler::Gcc;
    f.sysv_x87_results_moved = windows && any_clang;
    f.win64_named_floats_twice = t.compiler != Compiler::Gcc;
    f.win64_unnamed_floats_once = t.compiler == Compiler::Gcc;
    // GCC 8: -fabi-version=12, "corrects the calling convention for classes with only empty members". Seen in GCC 5, 7, 8, 16.
    const bool old_empty = t.compiler == Compiler::Gcc && t.compiler_major < 8;
    f.win64_empty_args_skip_stack = t.compiler == Compiler::Gcc && !old_empty;
    f.empty_args_on_stack_above = old_empty ? 0 : t.compiler == Compiler::Gcc ? ~0u : 16;
    f.unnamed_bitfields_are_integers = t.compiler == Compiler::Gcc;       // seen in GCC 5 to 16
    f.zero_bitfields_fill_unions = t.compiler == Compiler::Gcc && t.compiler_major >= 12; // and not in 11
    f.homogeneous_counts_unnamed = t.compiler != Compiler::Msvc;          // GCC 7 to 16, Clang 21, MSVC 19.43 and 19.50
    f.empty_args_are_a_byte = t.compiler == Compiler::Clang && t.compiler_major < 22; // seen in Clang 11 to 21, not in 22
    f.empty_results_ignored = any_clang;                                              // seen in Clang 11 to 22, not in GCC
    f.homogeneous_counts_empty = t.compiler == Compiler::Msvc || t.compiler == Compiler::Gcc; // arm64: GCC 7, 11 and 13
    // cl 19.43 and 19.50. GCC gives an empty base a field of its own since C++17; since GCC 10 this no longer counts here.
    f.homogeneous_counts_empty_bases =
        t.compiler == Compiler::Msvc || (t.compiler == Compiler::Gcc && t.compiler_major < 10 && t.cxx_std >= 17);
    f.homogeneous_counts_empty_fields =
        t.compiler == Compiler::Msvc || (t.compiler == Compiler::Gcc && t.compiler_major < 10);
    f.homogeneous_lone_vectors = t.compiler == Compiler::Gcc; // arm64: GCC 7 and 9; not MSVC
    f.win64_small_vectors_by_address = any_clang;
    f.win64_float_pairs_by_address = t.compiler == Compiler::Gcc && t.compiler_major < 11; // seen in GCC 5 to 16
    f.win64_lone_floats_in_xmm = t.compiler == Compiler::Gcc && t.compiler_major < 9;
    f.float_pairs_in_classes_are_memory = t.compiler == Compiler::Gcc && t.compiler_major < 11;
    f.win64_int_vectors_widened = any_clang && t.compiler_major < (t.compiler == Compiler::AppleClang ? 12 : 10);
    f.float128_is_memory = t.compiler == Compiler::Clang && t.compiler_major < 18; // seen in Clang 7 to 21
    // Seen in Clang 7 to 18, and not in 19 to 22. Apple Clang 17 is the first that is made from 19.
    f.va_arg_skips_empty = any_clang && t.compiler_major < (t.compiler == Compiler::AppleClang ? 17 : 19);
    f.half_empty_floats_uncounted = f.va_arg_skips_empty; // seen in the same versions
    // Seen in Clang 7 to 19, and not in 20 to 22. Apple Clang 21 is the first that is surely made from a later one.
    f.va_arg_misreads_half_empty = any_clang && t.compiler_major < (t.compiler == Compiler::AppleClang ? 21 : 20);
    // Seen in Clang 7 to 22: only 7 does it. Apple Clang 11 is the first that is made from Clang 8.
    f.win64_int128_by_address = !any_clang || t.compiler_major >= (t.compiler == Compiler::AppleClang ? 11 : 8);
    f.vectors_are_classes = t.compiler == Compiler::Msvc;
    // MSVC 19.43 and 19.50 return struct { A a; } in rax when A only has a hand-written copy; Clang 20 does not.
    f.results_need_trivial_copy = t.compiler == Compiler::Clang;
    f.lone_x87up_is_sse = apple;
    f.nullptr_is_memory = any_clang; // seen in Clang 20
    f.atomics_are_memory = any_clang; // the same
    // Seen in Clang 7 to 19, and not in 20 to 22. Of Apple Clang 21 is the first that is surely made from a later one.
    f.nullptr_stays_unnamed = any_clang && t.compiler_major < (t.compiler == Compiler::AppleClang ? 21 : 20);
    // Seen in Clang 7 to 20, and not in 21 and 22. From which version on Apple's follows is not known.
    f.vector_bases_in_registers = any_clang && (t.compiler == Compiler::AppleClang || t.compiler_major < 21);
    // Clang 7 to 17 split it and align it to 8 bytes, 18 and 19 keep it whole but leave the register unused. Which of them
    // Apple Clang follows is not known.
    f.sysv_int128_stays_whole = t.compiler == Compiler::Gcc || (t.compiler == Compiler::Clang && t.compiler_major >= 20);
    // "Writing ARM64 code for Apple platforms" lists the four ways it departs from AAPCS64.
    f.results_extended_to_int = apple_arm64;
    f.wide_args_start_even = !apple_arm64;
    f.bases_align_args = !any_clang || (t.compiler == Compiler::Clang && t.compiler_major >= 21); // GCC 7 to 15, Clang 13 to 21
    f.empty_bases_align_args = t.compiler == Compiler::Gcc && t.cxx_std >= 17; // GCC 7 to 16; not Clang 18 to 22
    f.empty_fields_align_args = t.compiler != Compiler::Gcc;                   // GCC 9 to 16, Clang 18 to 22
    // Seen in every Clang from 11 to 22. From 13 on it asks for more than the elements do, from 18 on also for less.
    const bool clang = t.compiler == Compiler::Clang;
    f.homogeneous_align = apple_arm64 || (clang && t.compiler_major < 13) ? HomogeneousAlign::Elements
                          : clang && t.compiler_major < 18                ? HomogeneousAlign::Larger
                                                                          : HomogeneousAlign::Natural;
    f.lone_element_aligns_twice = clang && t.compiler_major >= 18 && t.compiler_major < 21;
    f.va_arg_aligns_above_16 = any_clang;                                      // seen in Clang 12, 17, 20 and 22, not in GCC
    f.va_start_misses_padding = t.compiler == Compiler::Gcc && t.arch != Arch::X86_64; // GCC 7 to 16 on arm64; right on x64 in 5 to 16
    f.stack_args_packed = apple_arm64;
    f.empty_args_ignored = apple_arm64;
    f.variadic_args_on_stack = apple_arm64;
    f.has_complex = t.compiler != Compiler::Msvc;
    f.max_padded_atomic = any_clang ? 16 : 0; // seen in Clang 20 for x64 and arm64. GCC and cl only have it in C
    f.gnu_vectors = t.compiler != Compiler::Msvc;
    // On Intel macOS Clang raises this with -mavx and -mavx512f; without such a flag it is 16.
    f.max_vector_align = arm || apple ? 16 : 0;
    f.max_alignas = t.compiler == Compiler::Gcc && t.compiler_major < 7 ? 128 : 0;
    // Clang only follows Microsoft for MinGW from version 11 on. Seen in 7 to 22.
    const bool old_mingw_clang = t.compiler == Compiler::Clang && t.compiler_major < 11;
    f.bitfields = !windows || old_mingw_clang ? BitFields::SystemV
                  : t.compiler == Compiler::Gcc ? BitFields::MicrosoftByGcc
                                                : BitFields::MicrosoftByClang;
    // AAPCS64 8.1.8: without exception for unnamed bit-fields. Apple's variant makes that exception.
    f.anonymous_bitfields_align = arm && !apple;
    f.wide_bitfields_use_int128 =
        f.has_int128 && (t.compiler == Compiler::Gcc || (t.compiler_major >= 21 && t.arch == Arch::AArch64));
    f.packs_every_array = t.compiler != Compiler::Gcc;
    // Apple's Clang behaves like its original with -fclang-abi-compat=4.
    const bool apple_clang = t.compiler == Compiler::AppleClang;
    f.packs_every_field = t.compiler != Compiler::Gcc && (apple || t.compiler_major < 16);
    f.packs_bases = apple_clang; // as Clang did up to version 6
    f.empty_arrays_fill_unions = t.compiler == Compiler::Msvc; // seen in 19.43 and 19.50, and not in Clang 20 for Windows
    f.max_register_class = t.arch == Arch::AArch64 ? 16 : 8;

    const bool gcc = t.compiler == Compiler::Gcc;
    // Clang follows GCC here since 16, but Apple's targets kept the older rule.
    const bool clang_like_gcc = t.compiler == Compiler::Clang && t.compiler_major >= 16 && !apple;
    f.pod_allows_atomics = !any_clang; // seen in Clang 20
    f.pod_is_cxx11 = (apple && t.arch == Arch::AArch64) || t.arch == Arch::Wasm32;
    // Clang works out the layout of a class with alignas before it knows that its defaulted members are trivial.
    f.pod_forbids_alignas_with_members = f.pod_is_cxx11 && !gcc;
    // GCC 16: -fabi-version=21
    f.pod_allows_defaulted_ctors = (gcc && (t.cxx_std < 20 || t.compiler_major >= 16)) || clang_like_gcc;
    f.pod_allows_defaulted_members = gcc || clang_like_gcc;
    f.pod_allows_user_move_assign = gcc || clang_like_gcc;
    f.pod_allows_field_initializers = gcc && t.compiler_major < 12 && t.cxx_std >= 14; // GCC 12: -fabi-version=17
    f.pod_allows_overlapping_fields = !gcc;
    f.copyable_ignores_deleted = t.compiler == Compiler::Msvc;
    f.unusable_copies_count = gcc;
    f.template_copies_seen_late = gcc; // seen in GCC 11
    f.last_copy_decides_calls = t.compiler == Compiler::Msvc; // seen in 19.43 and 19.50
    f.assigned_values_ask_ctors = t.compiler == Compiler::Msvc; // the same
    f.assigned_values_are_destroyed = t.compiler != Compiler::Msvc; // seen in Clang 20 and GCC 11
    f.unusual_copies_need_code = f.nested_anonymous_unknown = any_clang; // seen in Clang 20
    // Clang 7: wrong for some classes, right for others like them. Apple's 11 is the first from LLVM 8.
    f.anonymous_assigns_unknown = any_clang && t.compiler_major < (t.compiler == Compiler::AppleClang ? 11 : 8);
    f.other_copies_need_code = apple_clang || (t.compiler == Compiler::Clang && t.compiler_major < 15); // seen in Apple's 21, Clang 11 and 20
    f.anonymous_members_are_own = any_clang || gcc;                      // GCC 11, at every depth
    f.explicit_ctors_end_pod = (gcc && t.compiler_major >= 6) || msvc; // seen in GCC 6.3, 11 and 13, cl 19.43 and 19.50, not in GCC 5.4 and 5.5, Clang 20
    // Seen in Clang 20 for Windows and GCC 7 to 9, and not in Clang 20 for Linux, GCC 10 to 16, cl 19.43 and 19.50.
    f.deleted_templates_are_ctors = (f.cxx_abi == CxxAbi::Microsoft && any_clang) || (gcc && t.compiler_major < 10);
    // Clang up to 4 did this everywhere (-fclang-abi-compat=4.0). Seen in Apple Clang 17 on Intel and 21 on arm64; upstream
    // Clang does not do it for Apple's targets.
    f.calls_ignore_moves = t.compiler == Compiler::AppleClang;
    f.has_trivial_abi = any_clang; // the others ignore the attribute
    f.virtual_bases_of_abstract = t.compiler == Compiler::Msvc ? AbstractRule::Microsoft
                                  : gcc && (t.cxx_std < 14 || t.compiler_major < 7) ? AbstractRule::Count
                                  : gcc && t.compiler_major < 9                     ? AbstractRule::CountDestructor
                                                                                    : AbstractRule::Ignore;
    f.inherited_pure = gcc ? InheritedPure::UnknownToDefaulted : InheritedPure::UnknownToCopies; // GCC 7 to 16, Clang 7 to 22
    // GCC 12 stopped dropping them early.
    f.zero_bitfields_are_fields = t.compiler != Compiler::Msvc && (!gcc || t.compiler_major >= 12);
    f.unnamed_bitfields_are_nothing = msvc > 1930 && !strict_msvc;
    f.own_unnamed_bitfields_are_fields = !msvc || strict_msvc;
    f.alignas_ends_empty = msvc && msvc <= 1930; // like the bit-fields: seen in 19.29 and 30, not in 31 to 34, 36, 38, 40 or from 42 on
    f.unnamed_bitfields_leave_empty = apple_clang || f.unnamed_bitfields_are_nothing;
    f.empty_bases_with_fields = gcc                              ? EmptyBases::CountDirectly
                                : t.compiler == Compiler::Msvc ? EmptyBases::OnlyEmptinessCounts
                                                               : EmptyBases::Count;
    f.base_in_field = gcc                              ? BaseInField::First
                      : t.compiler == Compiler::Msvc ? BaseInField::Anywhere
                                                     : BaseInField::AtStart;
    f.overriders_compare_classes = t.compiler == Compiler::Msvc;
    f.constructions_keep_own_slots = f.converting_slots_follow_their_class = f.unusable_destructors_are_zero = gcc;
    f.constructions_have_vcall_offsets = !gcc;
    f.restrict_splits_vcall_offsets = any_clang; // Itanium only. Seen in Clang 18 and 20 and Apple's 17, not in GCC 6.3 and 13.1. Others were not asked by hand
    f.vtordisp_thunks_are_partial = f.covariant_ways_are_mixed_up = msvc != 0;
    f.covariant_slots_repeat = f.cxx_abi == CxxAbi::Microsoft && !msvc;
    f.mentioned_classes_move_slots = f.cxx_abi == CxxAbi::Microsoft && !msvc; // seen in Clang 20
    f.used_names_hide_functions = t.compiler == Compiler::Msvc; // seen in 19.43 and 19.50
    f.implicit_equality_is_first = gcc; // seen in 11
    f.tables_have_scalar_destructors = f.covariant_slots_repeat && t.compiler_major < 22; // seen in 20, 21 and 22
    const bool clang_for_microsoft = t.compiler == Compiler::Clang && f.cxx_abi == CxxAbi::Microsoft;
    f.vector_arrays_lose_alignment = clang_for_microsoft && t.compiler_major < 11; // seen in 7 to 12 and 16
    f.vector_alignment_is_unknown = clang_for_microsoft && t.compiler_major < 8;
    f.vtordisp_ignores_defaulted = t.compiler == Compiler::Msvc;
    f.unnamed_bitfields_have_access = gcc || strict_msvc;
    f.pod_asks_access_of_unnamed_bitfields = gcc || t.compiler == Compiler::Msvc;
    f.packs_wide_bitfields = gcc;
    f.nearly_empty_by_parts = gcc;
    f.bitfield_padding_aligns = gcc && f.anonymous_bitfields_align;
    f.repeated_bases_are_standard = gcc && t.compiler_major < 10;
    f.bitfields_align_empty_bases = !gcc;
    f.overlapping_fields_end_at_bits = gcc && t.compiler_major >= 12;
    f.has_overlapping_fields = gcc                                    ? t.compiler_major >= 9
                               : t.compiler == Compiler::AppleClang ? t.compiler_major >= 12 // has LLVM 10
                               : t.compiler == Compiler::Clang
                                   ? t.compiler_major >= (f.cxx_abi == CxxAbi::Microsoft ? 18 : 9)
                                   : msvc >= 1929;
    // Not observed in between: 19.29 differs from 19.43.
    f.overlapping_fields_are_unknown = t.compiler == Compiler::Msvc && f.has_overlapping_fields && msvc < 1943;
    f.empty_base_stays_inside = msvc > 1950;
    f.overlapping_class_fields_have_size = f.cxx_abi == CxxAbi::Microsoft && t.compiler != Compiler::Msvc;
    f.aligned_empty_fields_unknown = gcc && t.compiler_major == 9; // seen in 9.5, not in 10
    f.overlapping_arrays_are_nothing = gcc && t.compiler_major < 10;
    f.empty_fields_stand_aside = f.moved_parts_ignore_packing = gcc;
    f.overlapping_fields_span_virtual_bases = !gcc                    ? SpannedBases::NotEmpty
                                              : t.compiler_major < 12 ? SpannedBases::All
                                                                      : SpannedBases::OfTheirSize;
    f.overlapping_fields_keep_padding = !gcc;
    f.unpackable_field_ends_packed = gcc;
    f.declared_empty_bases_move_vbptr = msvc > 1950;
    f.declared_empty_bases_start_at_zero = clang_for_microsoft && t.compiler_major < 18; // seen in 7, 17, 18 and 22
    f.declared_empty_bases_hide_edges = t.compiler == Compiler::Msvc;
    f.virtual_bit_in_offset = f.cxx_abi == CxxAbi::Itanium && (arm || t.arch == Arch::Wasm32);
    f.null_data_member_by_class = f.cxx_abi == CxxAbi::Microsoft && msvc < 1943; // seen: 0 in 19.29, 30, 34, 36, 38, 40 and 42, -1 in 43, 44, 50 and 52; Clang has 0
    f.constant_conversions_lose_levels = clang_for_microsoft && t.compiler_major < 17; // seen in 7 to 16, right in 17 to 20
    f.constant_conversions_lose_fields = clang_for_microsoft && t.compiler_major < 9;  // seen in 7 and 8, right in 9 to 20
    f.member_pointers_ask_offsets = f.member_pointers_fixed_in_class = t.compiler == Compiler::Msvc;
    f.msvc_overlapping_fields = t.compiler == Compiler::Msvc;
    f.overlapping_fields_see_inside = strict_msvc;
    f.overlapping_fields_take_room = msvc && msvc < 1950;
    f.deleted_copies_by_address = !gcc || t.compiler_major >= 8; // GCC 8: -fabi-version=12. Apple: calls_ignore_moves
    f.const_members_move_by_code = t.compiler != Compiler::Msvc && !gcc;
    f.unwritten_copies_count_as_usable = gcc;
    f.const_class = t.compiler == Compiler::Msvc                             ? ConstClass::Always
                    : t.compiler == Compiler::Clang && t.compiler_major < 15 ? ConstClass::WrittenConstructor
                                                                             : ConstClass::Initialized;
    f.one_initializer_fills_union = (apple_clang && t.compiler_major >= 21) ||
                                    (t.compiler == Compiler::Clang && t.compiler_major >= 20);
    f.unnamed_bitfields_need_initializer = gcc && t.compiler_major < 12;
    f.const_union = t.compiler == Compiler::Msvc ? ConstUnion::Ignored
                    : !gcc                       ? ConstUnion::NotAll
                    : t.compiler_major >= 13     ? ConstUnion::NotAny
                                                 : ConstUnion::NotAnyUninitialized;

    // Seen with cl 19.43 and 19.50, Clang 20 for Windows, Linux and macOS, GCC 11.
    f.structors_return_this = apple_arm64;
    f.array_cookies = f.cxx_abi == CxxAbi::Microsoft ? ArrayCookies::Microsoft
                      : apple_arm64                  ? ArrayCookies::ItaniumWithSize
                                                     : ArrayCookies::Itanium;
    f.max_array_cookie = msvc && t.cxx_std < 17 ? 16 : 0;
    f.cookies_ignore_aligned_delete = gcc;
    f.aligned_new_above = t.cxx_std >= 17 && !(gcc && t.compiler_major < 7) && !(msvc && msvc < 1912) ? 16 : 0; // GCC 5 and 6: seen with -std=c++1z
    // Not for MinGW in any Clang from 7 to 22, nor in Apple's Clang 17 and 21.
    const bool sized_clang = t.compiler == Compiler::Clang && t.compiler_major >= 19 && (!windows || t.env == Env::Msvc);
    f.has_sized_delete = msvc || (t.cxx_std >= 14 && (!any_clang || sized_clang));

    f.underscore_prefix = apple || (windows && t.arch == Arch::X86);
    const auto clang_before = [&](int major) { return t.compiler == Compiler::Clang && t.compiler_major < major; };
    const bool microsoft_names = f.cxx_abi == CxxAbi::Microsoft;
    f.noexcept_in_names = t.cxx_std >= 17 && !(microsoft_names && clang_before(13));
    f.reference_args_differ = clang_before(17);
    f.longest_name = clang_before(12) ? 4096 : 4095;
    f.convs_in_names = !clang_before(8) && !(t.compiler == Compiler::Gcc && t.compiler_major < 6);
    f.win64_is_default_conv = windows && t.arch == Arch::X86_64;
    f.restrict_in_function_types = t.compiler == Compiler::Clang || t.compiler == Compiler::AppleClang;
    f.windows_entry_points = windows;
    f.thread_locals_emulated = t.os == OS::Android || (windows && gcc); // Android before API 29, GCC as it is often built
    f.intel_vectors_in_names = x86;
    f.restrict_tells_params = t.compiler == Compiler::Msvc;
    f.unaligned_follows_spelling = t.compiler != Compiler::Msvc;
    // Clang differs from the compiler it imitates in these.
    f.array_quals_in_variables = t.compiler != Compiler::Msvc;
    f.c_scopes_are_plain = t.compiler != Compiler::Msvc;
    // What follows about cl was seen with 19.43 and 19.50 here, 19.29, 19.44 and 19.52 on GitHub, and small examples on
    // versions from 19.20 to 19.51. Up to 19.28 it wrote a deduced result as the type it turned out to be.
    // Clang from 20 on writes the word as well when it imitates cl before 19.20 (-fms-compatibility-version): cl itself
    // was not seen doing that.
    const bool old_cl = msvc && msvc < 1929;
    f.deduced_results = clang_before(20) ? DeducedResults::Word
                        : old_cl         ? DeducedResults::Unknown
                                         : DeducedResults::AsWritten;
    // Seen with cl 19.30, 19.34, 19.36, 19.38, 19.40, 19.42, 19.43 and 19.50 and with Clang 20 to 22. Clang 18 says the type of numbers and not of addresses.
    f.auto_args = msvc ? (!old_cl ? AutoArgs::All : AutoArgs::Unknown) : clang_before(20) ? AutoArgs::Unknown : AutoArgs::Plain;
    f.operators_name_their_thunks = t.compiler == Compiler::Msvc;
    f.converted_pointers_have_vbptr = t.compiler == Compiler::Msvc;
    f.null_data_member_by_template = t.compiler == Compiler::Msvc;
    f.static_members_start_over = t.compiler == Compiler::Msvc;
    // Symbols that a compiler makes by itself: seen with cl from 19.20 to 19.50, GCC 5 to 16, Clang 7 to 22.
    f.compiler_names_counted = !clang_before(19);
    f.guards_follow_linkage = t.compiler != Compiler::Msvc;
    f.covariant_thunks_are_public = !clang_before(8);
    f.type_info_keeps_array_quals = t.compiler == Compiler::Msvc;
    // Type info: seen with cl 19.43 and 19.50, GCC 5, 11 and 16, Clang 7, 20 and 22.
    f.hidden_bases_by_class = f.type_info_hashes_names = t.compiler == Compiler::Msvc;
    f.type_info_has_unmoved_bases = f.empty_base_stays_inside; // seen with 19.52
    f.type_info_marks_internal = f.type_info_forgets_method_quals = f.type_info_sees_shared_once = gcc;
    f.incomplete_like_the_language = f.incomplete_names_are_shared = f.incomplete_specializations_unclear = gcc;
    f.type_info_marks_shared = apple && t.arch == Arch::AArch64;
    f.temporaries_counted_by_file = t.compiler == Compiler::Msvc || (gcc && t.compiler_major < 9);
    f.temporaries_guarded = gcc && t.compiler_major >= 9;
    f.c_variables_keep_scope = gcc;
    // Apple Clang 17 is Clang 19 here; no flag for older names changes it, and which of Apple's versions does was not seen.
    f.construction_base = clang_before(20) || (apple_clang && t.compiler_major == 17) ? ConstructionBase::InFull
                          : apple_clang                                             ? ConstructionBase::Unknown
                                                                                    : ConstructionBase::Substituted;
    // Seen with GCC 5 to 16 and Clang 7 to 22. Apple's compiler writes names as Clang does with
    // -fclang-abi-compat=6: seen with Apple Clang 17, all of whose names that Clang 20 gives with that flag. Clang's
    // source has the versions: after 11 it writes conversions, after 6 it no longer numbers auto.
    f.converted_args_written = t.compiler == Compiler::Clang && t.compiler_major >= 12;
    f.auto_is_component = apple_clang || clang_before(7);
    f.default_conv_unclear = gcc && f.convs_in_names;
    f.nullptr_arg_has_zero = !gcc || t.compiler_major < 10;
    f.unified_structor_locals = gcc;
    f.linkage_in_names = gcc;
    f.volatile_constants_marked = f.implied_tags_unclear = gcc && t.compiler_major < 7;
    f.functions_named_early = gcc; // seen with GCC 5, 11 and 16, and not with Clang 7, 20 and 22
    f.tags_by_declaration = gcc;
    f.member_template_args_new = gcc;
    f.tags_on_template_args = gcc;
    // From the source of both; GCC keeps the old names of empty packs on purpose. Seen with Clang 20.
    f.declares_empty_packs = t.compiler == Compiler::Clang && t.compiler_major >= 18;
    f.declares_unlike_params = f.declares_empty_packs || (gcc && t.compiler_major >= 14);
    f.declares_params_in_nested_names = f.declares_empty_packs; // seen with GCC 14, 15 and 16
    f.declares_dependent_types = f.declares_empty_packs; // this and `auto`: seen with GCC 14, 15 and 16, Clang 18 and 20
    f.tags_on_unscoped_templates = !gcc || t.compiler_major < 7 || t.compiler_major >= 14;
    f.anonymous_names_marked = gcc && t.compiler_major >= 15;
    f.long_double_is_float128 = t.os == OS::Android && t.arch == Arch::X86_64;
    return f;
}

} // namespace linkrule
