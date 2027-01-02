// Everything that the library says about what headers declare, as text. Two models that are one have the same text, wherever each came from.
#pragma once
#include <string>
#include <vector>

#include "linkrule/abi.hpp"
#include "linkrule/declarations.hpp"

namespace verify {

// For each declaration its name and then layout, traits, tables, type info, deriving, symbols, calls and how LLVM writes them; at the end the
// text of the wrappers for all that code outside can name, with their symbols and calls. A reason is an answer, too.
std::vector<std::string> answers_about(const linkrule::Session& session, linkrule::Context& context, const linkrule::Headers& headers);
// For verify/open_model.cpp: the model in this file, and the answers in one beside it with .txt behind its name.
void write_with_answers(const std::string& file, const linkrule::Session& session, linkrule::Context& context, const linkrule::Headers& headers);

} // namespace verify
