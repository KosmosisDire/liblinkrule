// The command line of the programs that read headers: what a HeaderRequest has, and more words of each program's own.
#pragma once
#include <cstdlib>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include <clang/Basic/Version.h>

#include "linkrule/headers.hpp"

namespace linkrule {

struct Arguments {
    HeaderRequest request;
    std::map<std::string, std::string> texts;              // the program's own words with one value
    std::map<std::string, std::vector<std::string>> lists; // and with several

    // 0, or the exit code; -1 if it is done and nothing is wrong.
    int take(int argc, char** argv, const std::vector<std::string>& own_texts, const std::vector<std::string>& own_lists = {}) {
        std::string compiler = "clang", version, target = "x86_64-linux-gnu";
        int std_version = 17;
        std::map<std::string, std::vector<std::string>*> many = {{"--header", &request.headers}, {"--include", &request.include_paths},
                                                                 {"--cxx-library", &request.cxx_library_paths}, {"--system", &request.system_include_paths},
                                                                 {"--define", &request.defines}, {"--flag", &request.flags}};
        std::map<std::string, std::string*> one = {{"--code", &request.code}, {"--target", &target}, {"--compiler", &compiler}, {"--version", &version}};
        for (const std::string& name : own_texts) one[name] = &texts[name];
        for (const std::string& name : own_lists) many[name] = &lists[name];
        for (int i = 1; i < argc; ++i) {
            const std::string name = argv[i];
            if (name == "--clang-version") return std::cout << CLANG_VERSION_MAJOR << "." << CLANG_VERSION_MINOR << "\n", -1;
            if (name == "--macros") {
                request.macros = true;
                continue;
            }
            if (name == "--c") {
                request.c = true;
                continue;
            }
            if (++i == argc) return std::cerr << name << " needs a value\n", 2;
            if (many.count(name)) many.at(name)->push_back(argv[i]);
            else if (one.count(name)) *one.at(name) = argv[i];
            else if (name == "--std") std_version = std::atoi(argv[i]);
            else if (name == "--c-std") request.c_std = std::atoi(argv[i]);
            else return std::cerr << "unknown argument " << name << "\n", 2;
        }
        const Result<Target> named = parse_target(target);
        if (!named) return std::cerr << named.error().message << "\n", 2;
        request.target = *named;
        request.target.cxx_std = std_version;
        request.target.compiler = compiler == "msvc" ? Compiler::Msvc : compiler == "gcc" ? Compiler::Gcc : compiler == "appleclang" ? Compiler::AppleClang : Compiler::Clang;
        const size_t dot = version.find('.');
        request.target.compiler_major = std::atoi(version.c_str());
        request.target.compiler_minor = dot == std::string::npos ? 0 : std::atoi(version.c_str() + dot + 1);
        return 0;
    }
};

} // namespace linkrule
