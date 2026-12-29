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
<<<<<<< HEAD
=======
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
>>>>>>> origin/main
    return f;
}

} // namespace linkrule
