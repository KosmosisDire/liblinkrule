// Internal: what read_headers() keeps in a file, and what tells whether it still holds.
#pragma once
#include <map>
#include <optional>
#include <string>

#include "linkrule/headers.hpp"

namespace linkrule {

// What Clang found when it looked for files, by their absolute paths.
struct Inputs {
    // The hash of what was in the file, or one of these two.
    static constexpr const char* kMissing = "";     // an #include looked here in vain: a file that is here now would be taken
    static constexpr const char* kUnread = "there"; // only asked whether it is there, as __has_include does
    std::map<std::string, std::string> found;
    bool changed = false; // a file was another one when it was read again
};
std::string hash_of(const char* data, size_t size);
extern const char* const kReader; // stands for the sources of this reader: reader_hash.cmake

// `parts` gets how many bytes each table takes.
std::string bytes_of(const Headers& headers, std::map<std::string, size_t>* parts = nullptr);
// Nothing if the bytes are not whole.
std::optional<Headers> headers_from(Context& context, const std::string& bytes);

std::optional<Headers> load(Context& context, const HeaderRequest& request, const std::string& file);
// Whether it is in the file now.
bool save(const Headers& headers, const HeaderRequest& request, const Inputs& inputs, const std::string& file);

} // namespace linkrule
