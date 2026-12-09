#pragma once

#include <optional>
#include <string>

#include "domain/models.hpp"

namespace resona {

// Load lyrics for a local file from a sidecar .lrc/.txt or embedded tags.
std::optional<CachedLyrics> loadLocalLyrics(const std::string& location);

// Latin transliteration (romanization) of a UTF-8 lyric line.
// Converts Devanagari (Hindi/Hinglish), Cyrillic (Russian) and Arabic to
// Latin script. Text already in Latin script (or other scripts) is returned
// unchanged.
std::string transliterateToLatin(const std::string& utf8);

}  // namespace resona
