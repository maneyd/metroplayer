#pragma once

#include <string>
#include <vector>

namespace resona::translator {

// Translate each line, preserving one-to-one line alignment. Returns an empty
// vector if translation fails. Uses the provider configured in appSettings().
std::vector<std::string> translateLines(const std::vector<std::string>& lines,
                                        const std::string& target);

}  // namespace resona::translator
