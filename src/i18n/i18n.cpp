#include "i18n/i18n.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <unordered_map>

namespace resona::i18n {

namespace {

namespace fs = std::filesystem;

std::unordered_map<std::string, std::string> g_catalog;
std::vector<Language> g_languages;
std::string g_current = "en";
std::atomic<uint64_t> g_epoch{1};
bool g_scanned = false;

fs::path executableDir() {
    std::error_code ec;
    const auto exe = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) return exe.parent_path();
    return {};
}

std::vector<fs::path> i18nDirs() {
    std::vector<fs::path> dirs;
    if (const char* dir = std::getenv("METRO_I18N_DIR"); dir != nullptr && *dir != '\0') {
        dirs.emplace_back(dir);
    }
    const fs::path exe = executableDir();
    if (!exe.empty()) {
        dirs.push_back(exe / "assets" / "i18n");
        dirs.push_back(exe / ".." / "share" / "metroplayer" / "i18n");
        dirs.push_back(exe / ".." / "assets" / "i18n");
    }
    std::error_code ec;
    const fs::path cwd = fs::current_path(ec);
    if (!ec) dirs.push_back(cwd / "assets" / "i18n");
    return dirs;
}

fs::path findCatalogDir() {
    std::error_code ec;
    for (const auto& dir : i18nDirs()) {
        if (fs::is_directory(dir, ec)) return dir;
    }
    return {};
}

std::string normalize(const std::string& raw) {
    std::string code;
    for (char ch : raw) {
        if (ch == ':' || ch == ';' || ch == '.') break;
        if (ch == '_') code.push_back('-');
        else code.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return code;
}

std::string languageName(const fs::path& file, const std::string& fallback) {
    std::ifstream in(file, std::ios::binary);
    if (!in.good()) return fallback;
    try {
        const auto json = nlohmann::json::parse(in);
        if (json.is_object() && json.contains("_name") && json["_name"].is_string()) {
            return json["_name"].get<std::string>();
        }
    } catch (...) {
    }
    return fallback;
}

void scanLanguages() {
    if (g_scanned) return;
    g_scanned = true;
    g_languages.clear();
    g_languages.push_back({"en", "English"});

    const fs::path dir = findCatalogDir();
    if (!dir.empty()) {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            if (entry.path().extension() != ".json") continue;
            const std::string code = entry.path().stem().string();
            if (code.empty() || code == "en" || code[0] == '_') continue;
            g_languages.push_back({code, languageName(entry.path(), code)});
        }
    }
    std::sort(g_languages.begin() + 1, g_languages.end(),
              [](const Language& a, const Language& b) { return a.code < b.code; });
}

bool catalogExists(const std::string& code) {
    if (code == "en") return true;
    const fs::path dir = findCatalogDir();
    if (dir.empty()) return false;
    std::error_code ec;
    return fs::is_regular_file(dir / (code + ".json"), ec);
}

}  // namespace

const std::vector<Language>& languages() {
    scanLanguages();
    return g_languages;
}

std::string detectLanguage() {
    scanLanguages();
    for (const char* var : {"LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"}) {
        const char* value = std::getenv(var);
        if (value == nullptr || *value == '\0') continue;
        const std::string raw(value);
        // LANGUAGE may be a colon-separated priority list.
        size_t start = 0;
        while (start <= raw.size()) {
            const size_t end = raw.find(':', start);
            const std::string token = raw.substr(start, end == std::string::npos ? std::string::npos : end - start);
            const std::string code = normalize(token);
            if (!code.empty() && code != "c" && code != "posix") {
                if (catalogExists(code)) return code;
                const size_t dash = code.find('-');
                if (dash != std::string::npos && catalogExists(code.substr(0, dash))) {
                    return code.substr(0, dash);
                }
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
    }
    return "en";
}

void setLanguage(const std::string& code) {
    scanLanguages();
    std::string target = code.empty() ? "en" : code;
    if (!catalogExists(target)) {
        const size_t dash = target.find('-');
        target = (dash != std::string::npos && catalogExists(target.substr(0, dash)))
                     ? target.substr(0, dash)
                     : "en";
    }

    g_catalog.clear();
    if (target != "en") {
        const fs::path file = findCatalogDir() / (target + ".json");
        std::ifstream in(file, std::ios::binary);
        if (in.good()) {
            try {
                const auto json = nlohmann::json::parse(in);
                if (json.is_object()) {
                    for (auto it = json.begin(); it != json.end(); ++it) {
                        if (it.key().empty() || it.key()[0] == '_') continue;
                        if (it.value().is_string()) g_catalog[it.key()] = it.value().get<std::string>();
                    }
                }
            } catch (...) {
                g_catalog.clear();
            }
        }
    }
    g_current = target;
    g_epoch.fetch_add(1, std::memory_order_relaxed);
}

const std::string& currentLanguage() { return g_current; }

const std::string& translate(const std::string& text) {
    if (g_catalog.empty()) return text;
    const auto it = g_catalog.find(text);
    return it == g_catalog.end() ? text : it->second;
}

std::string tr(const std::string& text) { return translate(text); }

std::string trn(const std::string& text, long long n) {
    std::string out = translate(text);
    const std::string token = "{n}";
    const size_t pos = out.find(token);
    if (pos != std::string::npos) out.replace(pos, token.size(), std::to_string(n));
    return out;
}

uint64_t epoch() { return g_epoch.load(std::memory_order_relaxed); }

}  // namespace resona::i18n
