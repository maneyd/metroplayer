#include "translate/translator.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "network/http.hpp"
#include "settings/settings.hpp"

namespace resona::translator {

namespace {

constexpr const char* kDelimiter = " || ";

std::string urlEncode(const std::string& value) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 3);
    for (unsigned char c : value) {
        if (std::isalnum(static_cast<int>(c)) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

std::string trim(std::string value) {
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
    value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
    return value;
}

std::vector<std::string> splitDelimiter(const std::string& text) {
    std::vector<std::string> parts;
    size_t start = 0;
    for (;;) {
        const size_t pos = text.find("||", start);
        if (pos == std::string::npos) {
            parts.push_back(trim(text.substr(start)));
            break;
        }
        parts.push_back(trim(text.substr(start, pos - start)));
        start = pos + 2;
    }
    return parts;
}

std::vector<std::vector<std::string>> chunkLines(const std::vector<std::string>& lines,
                                                 size_t maxBytes) {
    std::vector<std::vector<std::string>> chunks;
    std::vector<std::string> current;
    size_t size = 0;
    for (const auto& line : lines) {
        const size_t cost = line.size() * 3 + 8;
        if (!current.empty() && size + cost > maxBytes) {
            chunks.push_back(std::move(current));
            current.clear();
            size = 0;
        }
        current.push_back(line);
        size += cost;
    }
    if (!current.empty()) chunks.push_back(std::move(current));
    return chunks;
}

std::string sanitizeForDelimiter(std::string line) {
    std::string out;
    out.reserve(line.size());
    for (char c : line) {
        if (c == '|') {
            out += "\xC2\xA6";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::string restoreDelimiter(const std::string& line) {
    std::string out;
    out.reserve(line.size());
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '\xC2' && i + 1 < line.size() && line[i + 1] == '\xA6') {
            out.push_back('|');
            ++i;
        } else {
            out.push_back(line[i]);
        }
    }
    return out;
}

bool anyNonEmpty(const std::vector<std::string>& lines) {
    return std::any_of(lines.begin(), lines.end(),
                       [](const std::string& line) { return !line.empty(); });
}

std::string googleTranslate(const std::string& text, const std::string& target, Http& http) {
    const std::string url =
        "https://clients5.google.com/translate_a/t?client=dict-chrome-ex&sl=auto&tl=" + target +
        "&q=" + urlEncode(text);
    const HttpResponse res = http.get(url);
    if (res.status != 200) return {};
    try {
        const auto json = nlohmann::json::parse(res.body);
        if (!json.is_array() || json.empty()) return {};
        if (json[0].is_array() && !json[0].empty() && json[0][0].is_string()) {
            return json[0][0].get<std::string>();
        }
        if (json[0].is_string()) return json[0].get<std::string>();
    } catch (const std::exception&) {
    }
    return {};
}

std::vector<std::string> translateGoogle(const std::vector<std::string>& lines,
                                         const std::string& target) {
    Http http;
    std::vector<std::string> out;
    out.reserve(lines.size());
    for (const auto& chunk : chunkLines(lines, 1200)) {
        std::string joined;
        for (size_t i = 0; i < chunk.size(); ++i) {
            if (i) joined += kDelimiter;
            joined += chunk[i].empty() ? " " : sanitizeForDelimiter(chunk[i]);
        }
        const std::string translated = googleTranslate(joined, target, http);
        auto parts = splitDelimiter(translated);
        if (translated.empty() || parts.size() != chunk.size()) {
            parts.clear();
            for (const auto& line : chunk) {
                if (line.empty()) {
                    parts.push_back({});
                    continue;
                }
                parts.push_back(googleTranslate(sanitizeForDelimiter(line), target, http));
            }
        }
        for (auto& part : parts) out.push_back(restoreDelimiter(part));
    }
    if (!anyNonEmpty(out)) return {};
    return out;
}

std::vector<std::string> translateMyMemory(const std::vector<std::string>& lines,
                                           const std::string& target) {
    Http http;
    std::vector<std::string> out;
    out.reserve(lines.size());
    for (const auto& line : lines) {
        if (line.empty()) {
            out.push_back({});
            continue;
        }
        const std::string url = "https://api.mymemory.translated.net/get?q=" + urlEncode(line) +
                                "&langpair=en%7C" + target;
        const HttpResponse res = http.get(url);
        if (res.status != 200) return {};
        try {
            const auto json = nlohmann::json::parse(res.body);
            if (!json.contains("responseData") ||
                !json["responseData"].contains("translatedText")) {
                return {};
            }
            out.push_back(json["responseData"]["translatedText"].get<std::string>());
        } catch (const std::exception&) {
            return {};
        }
    }
    if (!anyNonEmpty(out)) return {};
    return out;
}

std::vector<std::string> translateLibre(const std::vector<std::string>& lines,
                                        const std::string& target,
                                        const std::string& endpoint) {
    Http http;
    std::string base = endpoint.empty() ? "https://libretranslate.com" : endpoint;
    while (!base.empty() && base.back() == '/') base.pop_back();
    std::vector<std::string> out;
    out.reserve(lines.size());
    for (const auto& chunk : chunkLines(lines, 1200)) {
        std::string joined;
        for (size_t i = 0; i < chunk.size(); ++i) {
            if (i) joined += kDelimiter;
            joined += chunk[i].empty() ? " " : sanitizeForDelimiter(chunk[i]);
        }
        const nlohmann::json body{{"q", joined}, {"source", "auto"},
                                  {"target", target}, {"format", "text"}};
        const HttpResponse res = http.post(base + "/translate", body.dump(),
                                           {{"Content-Type", "application/json"}});
        if (res.status != 200) return {};
        try {
            const auto json = nlohmann::json::parse(res.body);
            if (!json.contains("translatedText")) return {};
            auto parts = splitDelimiter(json["translatedText"].get<std::string>());
            if (parts.size() != chunk.size()) return {};
            for (auto& part : parts) out.push_back(restoreDelimiter(part));
        } catch (const std::exception&) {
            return {};
        }
    }
    if (!anyNonEmpty(out)) return {};
    return out;
}

}  // namespace

std::vector<std::string> translateLines(const std::vector<std::string>& lines,
                                        const std::string& target) {
    if (lines.empty() || target.empty()) return {};
    const Settings& settings = appSettings();

    std::vector<std::string> result;
    if (settings.translationProvider == "mymemory") {
        result = translateMyMemory(lines, target);
    } else if (settings.translationProvider == "libre") {
        result = translateLibre(lines, target, settings.translationEndpoint);
        if (result.size() != lines.size()) result = translateMyMemory(lines, target);
    } else {
        result = translateGoogle(lines, target);
        if (result.size() != lines.size()) result = translateMyMemory(lines, target);
    }
    if (result.size() != lines.size()) return {};
    return result;
}

}  // namespace resona::translator
