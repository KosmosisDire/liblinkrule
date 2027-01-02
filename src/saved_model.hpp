// Internal: what stands in front of a saved model, for the checks that damage one on purpose.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

#include "linkrule/declarations.hpp"

namespace linkrule {

// "linkrule model\n", then kHead - 15 bytes: the format in 4, how many bytes follow in 8, and their checksum in 8, each with the lowest first.
const size_t kHead = 15 + 4 + 8 + 8;
std::string head_of(const std::string& body, unsigned format);
extern const unsigned kFormat;

// How deep a model may nest: whoever asks about it goes down by recursion, and the deepest one has to hold on a stack of 512 KB in a build without
// optimization. Real headers (Qt, JUCE, LLVM, Skia, SFML...) have 33 for names, and 55 for classes: cl's std::variant takes two for each alternative.
const unsigned kDeepestNames = 100, kDeepestClasses = 200;
std::string unchecked_model(const Headers& headers, const Target& target); // as save_model(), also if it is too deep

} // namespace linkrule
