// Internal: the one place that decides whether a question may be answered. Every public question asks it first, under its own
// name; the rules use each other below that, so nothing is refused twice.
#pragma once
#include "linkrule/abi.hpp"

namespace linkrule {

Seen how_seen(const std::vector<Confirmed>& table, const Target& target, Question question);

inline bool may_answer(const Abi& abi, Question question) {
    return abi.target.accept_unverified || abi.seen[static_cast<int>(question)] != Seen::Never;
}
// Whether cl takes code that is not C++, as with /permissive: by the flag, or by itself up to C++17.
bool is_permissive(const Flags& flags, int cxx_std);

// "GCC 13.2 on x86_64-linux-gnu in C++17", for people.
std::string who_built(const Target& target);
// Why not, with the nearest that was seen.
Error unverified(const Target& target, Question question);

} // namespace linkrule
