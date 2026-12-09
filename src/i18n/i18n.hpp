#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace resona::i18n {

struct Language {
    std::string code;  // "en", "hi", "es"
    std::string name;  // native display name
};

// Available catalogs, English first.
const std::vector<Language>& languages();

// Best match from LANGUAGE / LC_ALL / LC_MESSAGES / LANG, else "en".
std::string detectLanguage();

// Load the catalog for `code`. Missing keys fall back to the English source.
void setLanguage(const std::string& code);
const std::string& currentLanguage();

// Display-time lookup. Returns `text` unchanged when no translation exists.
const std::string& translate(const std::string& text);
std::string tr(const std::string& text);

// Replaces "{n}" in a translated string with `n`.
std::string trn(const std::string& text, long long n);

// Increments whenever the active catalog changes, so render caches can drop.
uint64_t epoch();

}  // namespace resona::i18n
