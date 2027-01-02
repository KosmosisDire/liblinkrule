// Internal: what stands in front of a saved model, for the checks that damage one on purpose.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace linkrule {

// "linkrule model\n", then kHead - 15 bytes: the format in 4, how many bytes follow in 8, and their checksum in 8, each with the lowest first.
const size_t kHead = 15 + 4 + 8 + 8;
std::string head_of(const std::string& body, unsigned format);
extern const unsigned kFormat;

} // namespace linkrule
