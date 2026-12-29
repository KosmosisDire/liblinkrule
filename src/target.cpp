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
    f.max_register_class = t.arch == Arch::AArch64 ? 16 : 8;

    const bool gcc = t.compiler == Compiler::Gcc;
    // Clang follows GCC here since 16, but Apple's targets kept the older rule.
    const bool clang_like_gcc = t.compiler == Compiler::Clang && t.compiler_major >= 16 && !apple;
    f.pod_is_cxx11 = (apple && t.arch == Arch::AArch64) || t.arch == Arch::Wasm32;
    f.pod_allows_defaulted_ctors = (gcc && t.cxx_std < 20) || clang_like_gcc;
    f.pod_allows_defaulted_members = gcc || clang_like_gcc;
    f.pod_allows_user_move_assign = gcc || clang_like_gcc;
    f.pod_allows_field_initializers = gcc && t.compiler_major < 12 && t.cxx_std >= 14; // GCC 12: -fabi-version=17
    f.copyable_ignores_deleted = t.compiler == Compiler::Msvc;
    f.unusable_copies_count = gcc;
    f.const_union = gcc ? ConstUnion::WithInitializer
                        : t.compiler == Compiler::Msvc ? ConstUnion::Always : ConstUnion::Never;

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
    const bool old_cl = t.compiler == Compiler::Msvc && t.compiler_major == 19 && t.compiler_minor < 29;
    f.deduced_results = clang_before(20) ? DeducedResults::Word
                        : old_cl         ? DeducedResults::Unknown
                                         : DeducedResults::AsWritten;
    f.member_pointers_ask_offsets = t.compiler == Compiler::Msvc;
    // cl 19.42 is the last that goes by the class as well.
    f.null_data_member_by_class = t.compiler != Compiler::Msvc || t.compiler_major < 19 ||
                                  (t.compiler_major == 19 && t.compiler_minor < 43);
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
    const bool apple_clang = t.compiler == Compiler::AppleClang;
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
