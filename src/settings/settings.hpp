#pragma once

#include <string>

namespace resona {

struct Settings {
    std::string language;                      // empty = auto-detect
    bool translateLyrics = false;
    std::string translationProvider = "google";  // google | libre | mymemory
    std::string translationEndpoint;           // LibreTranslate base URL (optional)

    void load();
    void save() const;

    // Stored preference, otherwise the system locale.
    std::string effectiveLanguage() const;
    // Translation destination: the effective language without region suffix.
    std::string translationTarget() const;
};

Settings& appSettings();

}  // namespace resona
