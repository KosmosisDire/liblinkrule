#include "linkrule/target.hpp"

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
    if (t.cxx_std < 11) return unsupported("C++ before C++11");

    // Microsoft's version as one number: 19.29 is 1929. Zero for the others.
    const unsigned msvc = t.compiler == Compiler::Msvc ? t.compiler_major * 100 + t.compiler_minor : 0;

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
    f.has_complex = t.compiler != Compiler::Msvc;
    f.gnu_vectors = t.compiler != Compiler::Msvc;
    // On Intel macOS Clang raises this with -mavx and -mavx512f; without such a flag it is 16.
    f.max_vector_align = arm || apple ? 16 : 0;
    f.max_alignas = t.compiler == Compiler::Gcc && t.compiler_major < 7 ? 128 : 0;
    f.bitfields = !windows                    ? BitFields::SystemV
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
    f.max_register_class = t.arch == Arch::AArch64 ? 16 : 8;

    const bool gcc = t.compiler == Compiler::Gcc;
    // Clang follows GCC here since 16, but Apple's targets kept the older rule.
    const bool clang_like_gcc = t.compiler == Compiler::Clang && t.compiler_major >= 16 && !apple;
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
    // Clang up to 4 did this everywhere (-fclang-abi-compat=4.0). Seen in Apple Clang 17 on Intel and 21 on arm64; upstream
    // Clang does not do it for Apple's targets.
    f.calls_ignore_moves = t.compiler == Compiler::AppleClang;
    f.virtual_bases_of_abstract = t.compiler == Compiler::Msvc ? AbstractRule::Microsoft
                                  : gcc && (t.cxx_std < 14 || t.compiler_major < 7) ? AbstractRule::Count
                                  : gcc && t.compiler_major < 9                     ? AbstractRule::CountDestructor
                                                                                    : AbstractRule::Ignore;
    f.inherited_pure = gcc ? InheritedPure::UnknownToDefaulted : InheritedPure::UnknownToCopies; // GCC 7 to 16, Clang 7 to 22
    // GCC 12 stopped dropping them early.
    f.zero_bitfields_are_fields = t.compiler != Compiler::Msvc && (!gcc || t.compiler_major >= 12);
    f.unnamed_bitfields_are_nothing = msvc > 1929 && t.cxx_std < 20;
    f.own_unnamed_bitfields_are_fields = t.compiler != Compiler::Msvc || t.cxx_std >= 20;
    f.alignas_ends_empty = msvc && msvc <= 1929; // not observed from 19.30 to 19.42
    f.unnamed_bitfields_leave_empty = apple_clang || f.unnamed_bitfields_are_nothing;
    f.empty_bases_with_fields = gcc                              ? EmptyBases::CountDirectly
                                : t.compiler == Compiler::Msvc ? EmptyBases::OnlyEmptinessCounts
                                                               : EmptyBases::Count;
    f.base_in_field = gcc                              ? BaseInField::First
                      : t.compiler == Compiler::Msvc ? BaseInField::Anywhere
                                                     : BaseInField::AtStart;
    f.overriders_compare_classes = t.compiler == Compiler::Msvc;
    f.vtordisp_ignores_defaulted = t.compiler == Compiler::Msvc;
    f.unnamed_bitfields_have_access = gcc || (t.compiler == Compiler::Msvc && t.cxx_std >= 20);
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
    f.overlapping_arrays_are_nothing = gcc && t.compiler_major < 10;
    f.empty_fields_stand_aside = gcc;
    f.overlapping_fields_span_virtual_bases = !gcc                    ? SpannedBases::NotEmpty
                                              : t.compiler_major < 12 ? SpannedBases::All
                                                                      : SpannedBases::OfTheirSize;
    f.overlapping_fields_keep_padding = !gcc;
    f.unpackable_field_ends_packed = gcc;
    f.declared_empty_bases_move_vbptr = msvc > 1950;
    f.declared_empty_bases_hide_edges = t.compiler == Compiler::Msvc;
    f.member_pointers_ask_offsets = t.compiler == Compiler::Msvc;
    f.msvc_overlapping_fields = t.compiler == Compiler::Msvc;
    f.overlapping_fields_see_inside = t.compiler == Compiler::Msvc && t.cxx_std >= 20;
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

    f.underscore_prefix = apple || (windows && t.arch == Arch::X86);
    const auto clang_before = [&](int major) { return t.compiler == Compiler::Clang && t.compiler_major < major; };
    const bool microsoft_names = f.cxx_abi == CxxAbi::Microsoft;
    f.noexcept_in_names = t.cxx_std >= 17 && !(microsoft_names && clang_before(13));
    f.reference_args_differ = clang_before(17);
    f.longest_name = clang_before(12) ? 4096 : 4095;
    f.convs_in_names = !clang_before(8) && !(t.compiler == Compiler::Gcc && t.compiler_major < 6);
    f.win64_is_default_conv = windows && t.arch == Arch::X86_64;
    f.windows_entry_points = windows;
    f.thread_locals_emulated = t.os == OS::Android || (windows && gcc); // Android before API 29, GCC as it is often built
    f.has_vectorcall = x86;
    f.intel_vectors_in_names = x86;
    f.restrict_tells_params = t.compiler == Compiler::Msvc;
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
    // cl 19.42 is the last that goes by the class as well.
    f.null_data_member_by_class = msvc < 1943;
    f.null_data_member_by_template = t.compiler == Compiler::Msvc;
    f.static_members_start_over = t.compiler == Compiler::Msvc;
    // Symbols that a compiler makes by itself: seen with cl from 19.20 to 19.50, GCC 5 to 16, Clang 7 to 22.
    f.compiler_names_counted = !clang_before(19);
    f.guards_follow_linkage = t.compiler != Compiler::Msvc;
    f.covariant_thunks_are_public = !clang_before(8);
    f.type_info_keeps_array_quals = t.compiler == Compiler::Msvc;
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
    f.tags_by_declaration = gcc;
    f.member_template_args_new = gcc;
    f.tags_on_template_args = gcc;
    f.tags_on_unscoped_templates = !gcc || t.compiler_major < 7 || t.compiler_major >= 14;
    f.anonymous_names_marked = gcc && t.compiler_major >= 15;
    f.long_double_is_float128 = t.os == OS::Android && t.arch == Arch::X86_64;
    return f;
}

} // namespace linkrule
