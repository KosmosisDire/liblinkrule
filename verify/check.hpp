// A check turns the library's own answers into a C++ program for one target. The real compiler for that target then
// compiles it: facts known at compile time are static_asserts, the rest is checked when the program runs. The program
// is self-contained, so it also runs under an emulator or on another machine.
#pragma once
#include <cstdint>
#include <string>

#include "linkrule/abi.hpp"

namespace verify {

struct Request {
    linkrule::Abi abi;
    uint64_t seed;
    unsigned count; // how many random cases to add to the exhaustive ones
};

struct Program {
    std::string source;
    unsigned cases = 0;       // things compared with the real compiler
    unsigned unsupported = 0; // things the library declined to answer: reported, never hidden
};

// How C++ spells a type. Every use can put a name straight after it, because wrapped types go through the alias
<<<<<<< HEAD
// template Id: Id<int(char)>* is a pointer to function. The alias is transparent, so it changes no symbol.
std::string spell(linkrule::QualType type);
=======
// template Id: Id<int(char)>* is a pointer to function. Aliases are transparent, so they change no symbol.
std::string spell(linkrule::QualType type);
// The definition of a class or enum, as C++ text. Everything it uses must be defined before it. Constructors and
// destructors written by the user get an empty body, copies and moves are only declared, and an inline function gets a body
// that never returns. Any class lets LrProbe<N> look at its private members.
std::string define(const linkrule::Record& record);
std::string define(const linkrule::Enum& enumeration);
>>>>>>> origin/main
// What every generated program starts with (Id and the reporting helpers).
std::string prelude();

Program check_scalars(const Request& request);
<<<<<<< HEAD
=======
Program check_records(const Request& request);
>>>>>>> origin/main

} // namespace verify
