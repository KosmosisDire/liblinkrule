// linkrule-gen <check> --target T --compiler C --version MAJOR.MINOR --std N [--seed S] [--count N] --out FILE
//     [--sabotage FACT]   answers from one wrong fact: the check must then fail, which shows it can
// Prints one JSON line: how many cases the program holds and how many the library declined.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>

#include "verify/check.hpp"

using namespace linkrule;

namespace {
int fail(const std::string& why) {
    std::cerr << "linkrule-gen: " << why << "\n";
    return 2;
}

bool compiler_named(const std::string& name, Compiler& out) {
    if (name == "msvc") out = Compiler::Msvc;
    else if (name == "clang") out = Compiler::Clang;
    else if (name == "gcc") out = Compiler::Gcc;
    else if (name == "appleclang") out = Compiler::AppleClang;
    else return false;
    return true;
}

bool sabotage(AbiFacts& f, const std::string& fact) {
    if (fact == "char_signed") f.char_signed = !f.char_signed;
    else if (fact == "wchar_signed") f.wchar_signed = !f.wchar_signed;
    else if (fact == "wchar_size") f.wchar_size = 6 - f.wchar_size;
    else if (fact == "long_size") f.long_size = 12 - f.long_size;
    else if (fact == "long_double") f.long_double.size += 4;
    else if (fact == "align_8byte_scalar") f.align_8byte_scalar = 12 - f.align_8byte_scalar;
    else if (fact == "pointer_size") f.pointer_size = 12 - f.pointer_size;
    else return false;
    return true;
}
} // namespace

int main(int argc, char** argv) {
    typedef verify::Program (*Check)(const verify::Request&);
    const std::map<std::string, Check> checks = {
        {"scalars", verify::check_scalars},
<<<<<<< HEAD
=======
        {"records", verify::check_records},
>>>>>>> origin/main
    };
    if (argc < 2 || !checks.count(argv[1])) return fail("the first argument must name a check");

    std::map<std::string, std::string> options = {{"--seed", "1"}, {"--count", "0"}, {"--std", "17"}};
    for (int i = 2; i < argc; i += 2) {
        if (i + 1 >= argc) return fail(std::string("no value for ") + argv[i]);
        options[argv[i]] = argv[i + 1];
    }

    Result<Target> target = parse_target(options["--target"]);
    if (!target) return fail(target.error().message);
    if (!compiler_named(options["--compiler"], target->compiler)) return fail("unknown --compiler");
    const std::string version = options["--version"];
    target->compiler_major = std::atoi(version.c_str());
    const size_t dot = version.find('.');
    if (dot != std::string::npos) target->compiler_minor = std::atoi(version.c_str() + dot + 1);
    target->cxx_std = std::atoi(options["--std"].c_str());

    Result<Abi> abi = make_abi(*target);
    if (!abi) return fail(abi.error().message);
    if (options.count("--sabotage") && !sabotage(abi->facts, options["--sabotage"])) return fail("no such fact");
    verify::Request request = {*abi, std::strtoull(options["--seed"].c_str(), nullptr, 10),
                               static_cast<unsigned>(std::atoi(options["--count"].c_str()))};
    const verify::Program program = checks.at(argv[1])(request);

    std::ofstream out(options["--out"].c_str(), std::ios::binary);
    out << program.source;
    out.close();
    if (!out) return fail("cannot write --out");
    std::printf("{\"cases\":%u,\"unsupported\":%u}\n", program.cases, program.unsupported);
    return 0;
}
