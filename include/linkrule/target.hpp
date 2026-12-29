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
};

Result<AbiFacts> facts_for(const Target& target);

} // namespace linkrule
