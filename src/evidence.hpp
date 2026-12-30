// Internal: the one place that decides whether a question may be answered. Every public question asks it first, under its own
// name; the rules use each other below that, so nothing is refused twice.
#pragma once
#include "linkrule/abi.hpp"

namespace linkrule {

Seen how_seen(const std::vector<Confirmed>& table, const Target& target, Question question);

inline bool may_answer(const Abi& abi, Question question) {
    return abi.target.accept_unverified || abi.seen[static_cast<int>(question)] != Seen::Never;
}
// Why not, with the nearest that was seen.
Error unverified(const Target& target, Question question);

} // namespace linkrule
