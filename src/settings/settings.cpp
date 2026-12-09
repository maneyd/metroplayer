#include "settings/settings.hpp"

#include <nlohmann/json.hpp>

#include "i18n/i18n.hpp"
#include "storage/json_store.hpp"
#include "storage/paths.hpp"

namespace resona {

namespace {

JsonFile& settingsFile() {
    static Paths paths;
    static JsonFile file(paths.configDir() / "settings.json");
    return file;
}

}  // namespace

void Settings::load() {
    const nlohmann::json json = settingsFile().load(nlohmann::json::object());
    if (!json.is_object()) return;
    if (json.contains("language") && json["language"].is_string()) {
        language = json["language"].get<std::string>();
    }
    if (json.contains("translateLyrics") && json["translateLyrics"].is_boolean()) {
        translateLyrics = json["translateLyrics"].get<bool>();
    }
    if (json.contains("translationProvider") && json["translationProvider"].is_string()) {
        translationProvider = json["translationProvider"].get<std::string>();
    }
    if (json.contains("translationEndpoint") && json["translationEndpoint"].is_string()) {
        translationEndpoint = json["translationEndpoint"].get<std::string>();
    }
}

void Settings::save() const {
    settingsFile().save(nlohmann::json{
        {"language", language},
        {"translateLyrics", translateLyrics},
        {"translationProvider", translationProvider},
        {"translationEndpoint", translationEndpoint},
    });
}

std::string Settings::effectiveLanguage() const {
    return language.empty() ? i18n::detectLanguage() : language;
}

std::string Settings::translationTarget() const {
    const std::string code = effectiveLanguage();
    const size_t dash = code.find('-');
    return dash == std::string::npos ? code : code.substr(0, dash);
}

Settings& appSettings() {
    static Settings settings = [] {
        Settings loaded;
        loaded.load();
        return loaded;
    }();
    return settings;
}

}  // namespace resona
