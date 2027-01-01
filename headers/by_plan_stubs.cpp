// Writes the assembly of the checks for the processor and compiler this is built for, for by_plan.hpp: the text in C++, and for cl, which has
// no inline assembly, a second file for its assembler.
#include <fstream>

#include "verify/check.hpp"

using namespace linkrule;

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    Target target;
#if defined(__aarch64__)
    target.arch = Arch::AArch64;
#else
    target.arch = Arch::X86_64;
#endif
#if defined(_WIN32)
    target.os = OS::Windows;
#elif defined(__APPLE__)
    target.os = OS::MacOS;
#else
    target.os = OS::Linux;
#endif
#if defined(_MSC_VER) && !defined(__clang__)
    target.compiler = Compiler::Msvc;
#else
    target.compiler = Compiler::Clang;
#endif
    Abi abi;
    abi.target = target;
    std::vector<std::string> entries; // enough for a class of a client with every method of its own
    for (int i = 0; i < 64; ++i) entries.push_back((target.os == OS::MacOS ? "_lr_entry" : "lr_entry") + std::to_string(i));
    verify::Program program;
    verify::add_stubs(abi, program, entries, entries);
    std::ofstream(argv[1], std::ios::binary) << "#include <cstddef>\nenum { kEntries = " << entries.size() << " };\n" << program.source;
    std::ofstream(argv[2], std::ios::binary) << program.assembly;
    return 0;
}
