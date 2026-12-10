#include "youtube/innertube.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace resona {

std::string upscaleThumbnailUrl(const std::string& url) {
    if (url.empty()) return url;
    std::string result = url;
    if (result.find("googleusercontent.com") != std::string::npos) {
        result = std::regex_replace(result, std::regex("=w[0-9]+"), "=w544");
        result = std::regex_replace(result, std::regex("-h[0-9]+"), "-h544");
        if (result.find("=w544") == std::string::npos) {
            result = std::regex_replace(result, std::regex("=s[0-9]+"), "=w544-h544");
        }
    } else if (result.find("i.ytimg.com") != std::string::npos) {
        for (const std::string low : {"/default.jpg", "/mqdefault.jpg", "/hqdefault.jpg"}) {
            const auto pos = result.find(low);
            if (pos == std::string::npos) continue;
            result.replace(pos, low.size(), "/sddefault.jpg");
            break;
        }
    }
    return result;
}

namespace {

constexpr const char* kApiKey = "AIzaSyC9XL3ZjWddXya6X74dJoCTL-WEYFDNX30";
constexpr const char* kClientVersion = "1.20240101.01.00";
constexpr const char* kSongsParams = "EgWKAQIIAWoKEAoQAxAEEAkQBQ%3D%3D";
constexpr const char* kVideosParams = "EgWKAQIQAWoKEAoQAxAEEAkQBQ%3D%3D";
constexpr const char* kUserAgent =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";

std::string stringValue(const nlohmann::json& value, const char* key) {
    if (!value.is_object()) return {};
    const auto it = value.find(key);
    if (it == value.end() || !it->is_string()) return {};
    return it->get<std::string>();
}

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

bool isDuration(const std::string& value) {
    static const std::regex pattern(R"(^\d{1,2}(:\d{2}){1,2}$)");
    return std::regex_match(value, pattern);
}

const nlohmann::json* findKey(const nlohmann::json& value, const char* key) {
    if (!value.is_object()) return nullptr;
    const auto it = value.find(key);
    if (it == value.end()) return nullptr;
    return &*it;
}

std::vector<const nlohmann::json*> findRenderers(const nlohmann::json& root) {
    std::vector<const nlohmann::json*> result;
    if (root.is_object()) {
        if (const auto* renderer = findKey(root, "musicResponsiveListItemRenderer")) result.push_back(renderer);
        for (const auto& item : root) {
            auto nested = findRenderers(item);
            result.insert(result.end(), nested.begin(), nested.end());
        }
    } else if (root.is_array()) {
        for (const auto& item : root) {
            auto nested = findRenderers(item);
            result.insert(result.end(), nested.begin(), nested.end());
        }
    }
    return result;
}

std::optional<std::string> findContinuation(const nlohmann::json& root) {
    if (root.is_object()) {
        if (const auto* continuations = findKey(root, "continuations"); continuations && continuations->is_array()) {
            for (const auto& item : *continuations) {
                const auto token = stringValue(item.value("nextContinuationData", nlohmann::json::object()), "continuation");
                if (!token.empty()) return token;
            }
        }
        for (const auto& item : root) {
            if (auto token = findContinuation(item)) return token;
        }
    } else if (root.is_array()) {
        for (const auto& item : root) {
            if (auto token = findContinuation(item)) return token;
        }
    }
    return std::nullopt;
}

std::optional<std::string> findPlaylistHeaderTitle(const nlohmann::json& root) {
    if (root.is_object()) {
        if (const auto* hdr = findKey(root, "musicResponsiveHeaderRenderer")) {
            const auto* titleObj = findKey(*hdr, "title");
            const auto* runs = titleObj ? findKey(*titleObj, "runs") : nullptr;
            if (runs && runs->is_array() && !runs->empty()) {
                const auto text = stringValue((*runs)[0], "text");
                if (!text.empty()) return text;
            }
        }
        for (const auto& item : root) {
            if (auto found = findPlaylistHeaderTitle(item)) return found;
        }
    } else if (root.is_array()) {
        for (const auto& item : root) {
            if (auto found = findPlaylistHeaderTitle(item)) return found;
        }
    }
    return std::nullopt;
}

Track parseRenderer(const nlohmann::json& renderer) {
    const auto* flexColumns = findKey(renderer, "flexColumns");
    if (flexColumns == nullptr || !flexColumns->is_array() || flexColumns->empty()) return {};

    auto runsOf = [](const nlohmann::json& columns, size_t index) -> std::vector<nlohmann::json> {
        if (!columns.is_array() || columns.size() <= index) return {};
        const auto* flex = findKey(columns[index], "musicResponsiveListItemFlexColumnRenderer");
        if (flex == nullptr) return {};
        const auto* text = findKey(*flex, "text");
        if (text == nullptr) return {};
        const auto* runs = findKey(*text, "runs");
        if (runs == nullptr || !runs->is_array()) return {};
        return std::vector<nlohmann::json>(runs->begin(), runs->end());
    };

    const auto titleRuns = runsOf(*flexColumns, 0);
    if (titleRuns.empty()) return {};
    const auto& titleRun = titleRuns.front();
    const std::string title = stringValue(titleRun, "text");
    const auto* endpoint = findKey(titleRun, "navigationEndpoint");
    const auto* watch = endpoint == nullptr ? nullptr : findKey(*endpoint, "watchEndpoint");
    const std::string videoId = watch == nullptr ? "" : stringValue(*watch, "videoId");
    if (title.empty() || videoId.empty()) return {};

    const auto subtitleRuns = runsOf(*flexColumns, 1);
    std::vector<std::string> subtitles;
    for (const auto& run : subtitleRuns) {
        const std::string text = stringValue(run, "text");
        if (!text.empty() && text != " • ") subtitles.push_back(text);
    }

    std::string durationText;
    std::string artist;
    for (const auto& item : subtitles) {
        if (durationText.empty() && isDuration(item)) durationText = item;
        if (artist.empty() && !isDuration(item)) artist = item;
    }

    std::string thumbnail;
    const auto* thumbnailObj = findKey(renderer, "thumbnail");
    if (thumbnailObj != nullptr) {
        const auto* music = findKey(*thumbnailObj, "musicThumbnailRenderer");
        if (music != nullptr) {
            const auto* thumb = findKey(*music, "thumbnail");
            if (thumb != nullptr) {
                const auto* thumbs = findKey(*thumb, "thumbnails");
                if (thumbs != nullptr && thumbs->is_array() && !thumbs->empty()) {
                    thumbnail = upscaleThumbnailUrl(stringValue(thumbs->back(), "url"));
                }
            }
        }
    }

    Track track;
    track.source = TrackSource::YouTube;
    track.id = trackIdForVideo(videoId);
    track.videoId = videoId;
    track.title = title;
    track.artist = artist.empty() ? "Unknown Artist" : artist;
    track.durationText = durationText;
    track.durationMs = parseDurationMs(durationText);
    track.location = thumbnail;
    track.thumbnailUrl = thumbnail;
    return track;
}

void appendUnique(std::vector<Track>& target, const std::vector<Track>& source) {
    std::set<std::string> seen;
    for (const auto& track : target) seen.insert(track.id);
    for (const auto& sourceTrack : source) {
        if (sourceTrack.id.empty() || seen.count(sourceTrack.id) != 0) continue;
        seen.insert(sourceTrack.id);
        target.push_back(sourceTrack);
    }
}

std::string normalizedForMatching(const std::string& value) {
    std::string result;
    for (unsigned char ch : value) {
        if (std::isalnum(ch)) result.push_back(static_cast<char>(std::tolower(ch)));
    }
    return result;
}

std::string trackKey(const Track& track) {
    return normalizedForMatching(track.title) + "|" + normalizedForMatching(track.artist);
}

std::vector<Track> dedupeByVideoId(const std::vector<Track>& tracks) {
    std::set<std::string> seen;
    std::vector<Track> result;
    for (const auto& track : tracks) {
        if (track.videoId.empty() || seen.count(track.videoId) != 0) continue;
        seen.insert(track.videoId);
        result.push_back(track);
    }
    return result;
}

std::vector<Track> mergeInVideoUploads(const std::vector<Track>& songs, const std::vector<Track>& videos) {
    if (videos.empty()) return songs;

    std::set<std::string> knownArtists;
    std::set<std::string> songIds;
    std::set<std::string> seenTracks;
    for (const auto& song : songs) {
        knownArtists.insert(normalizedForMatching(song.artist));
        songIds.insert(song.videoId);
        seenTracks.insert(trackKey(song));
    }

    std::map<size_t, Track> keptByRank;
    for (size_t rank = 0; rank < videos.size(); ++rank) {
        const auto& video = videos[rank];
        const bool byKnownArtist = songs.empty() ||
                                   knownArtists.count(normalizedForMatching(video.artist)) != 0;
        if (!byKnownArtist || songIds.count(video.videoId) != 0) continue;
        if (!seenTracks.insert(trackKey(video)).second) continue;
        keptByRank[rank] = video;
    }
    if (keptByRank.empty()) return songs;

    std::vector<Track> merged;
    const size_t count = std::max(songs.size(), videos.size());
    for (size_t rank = 0; rank < count; ++rank) {
        if (rank < songs.size()) merged.push_back(songs[rank]);
        if (auto it = keptByRank.find(rank); it != keptByRank.end()) merged.push_back(it->second);
    }
    return merged;
}

std::vector<const nlohmann::json*> findRadioRenderers(const nlohmann::json& root) {
    std::vector<const nlohmann::json*> result;
    if (root.is_object()) {
        if (const auto* renderer = findKey(root, "playlistPanelVideoRenderer")) result.push_back(renderer);
        for (const auto& item : root) {
            auto nested = findRadioRenderers(item);
            result.insert(result.end(), nested.begin(), nested.end());
        }
    } else if (root.is_array()) {
        for (const auto& item : root) {
            auto nested = findRadioRenderers(item);
            result.insert(result.end(), nested.begin(), nested.end());
        }
    }
    return result;
}

std::vector<std::string> runsText(const nlohmann::json& value) {
    std::vector<std::string> result;
    const auto* runs = findKey(value, "runs");
    if (runs == nullptr || !runs->is_array()) return result;
    for (const auto& run : *runs) {
        const auto text = stringValue(run, "text");
        if (!text.empty()) result.push_back(text);
    }
    return result;
}

Track parseRadioRenderer(const nlohmann::json& renderer) {
    const auto titleRuns = runsText(renderer.value("title", nlohmann::json::object()));
    const auto videoId = stringValue(renderer, "videoId");
    if (titleRuns.empty() || videoId.empty()) return {};

    std::string artist;
    for (const auto& text : runsText(renderer.value("longBylineText", nlohmann::json::object()))) {
        if (text == " • " || text == "•") continue;
        artist = text;
        break;
    }

    std::string durationText;
    for (const auto& text : runsText(renderer.value("lengthText", nlohmann::json::object()))) durationText += text;

    std::string thumbnail;
    const auto thumbnailObj = renderer.value("thumbnail", nlohmann::json::object());
    const auto* thumbnails = findKey(thumbnailObj, "thumbnails");
    if (thumbnails != nullptr && thumbnails->is_array() && !thumbnails->empty()) {
        thumbnail = upscaleThumbnailUrl(stringValue(thumbnails->back(), "url"));
    }

    Track track;
    track.source = TrackSource::YouTube;
    track.id = trackIdForVideo(videoId);
    track.videoId = videoId;
    track.title = titleRuns.front();
    track.artist = artist.empty() ? "Unknown Artist" : artist;
    track.durationText = durationText;
    track.durationMs = parseDurationMs(durationText);
    track.location = thumbnail;
    track.thumbnailUrl = thumbnail;
    return track;
}

std::vector<ArtistSummary> parseArtists(const nlohmann::json& body) {
    std::vector<ArtistSummary> result;
    std::set<std::string> seen;
    for (const auto* renderer : findRenderers(body)) {
        const auto* flexColumns = findKey(*renderer, "flexColumns");
        if (flexColumns == nullptr || !flexColumns->is_array() || flexColumns->empty()) continue;
        const auto* flex = findKey((*flexColumns)[0], "musicResponsiveListItemFlexColumnRenderer");
        if (flex == nullptr) continue;
        const auto* text = findKey(*flex, "text");
        if (text == nullptr) continue;
        const auto* runs = findKey(*text, "runs");
        if (runs == nullptr || !runs->is_array() || runs->empty()) continue;

        std::string name;
        std::string browseId;
        for (const auto& run : *runs) {
            if (name.empty()) name = stringValue(run, "text");
            const auto* endpoint = findKey(run, "navigationEndpoint");
            if (endpoint == nullptr) continue;
            const auto* browse = findKey(*endpoint, "browseEndpoint");
            if (browse != nullptr) browseId = stringValue(*browse, "browseId");
        }
        if (name.empty() || browseId.empty() || browseId.rfind("UC", 0) != 0) continue;
        if (!seen.insert(browseId).second) continue;

        ArtistSummary artist;
        artist.id = browseId;
        artist.name = name;
        const auto* thumbnailObj = findKey(*renderer, "thumbnail");
        if (thumbnailObj != nullptr) {
            const auto* music = findKey(*thumbnailObj, "musicThumbnailRenderer");
            if (music != nullptr) {
                const auto* thumb = findKey(*music, "thumbnail");
                if (thumb != nullptr) {
                    const auto* thumbs = findKey(*thumb, "thumbnails");
                    if (thumbs != nullptr && thumbs->is_array() && !thumbs->empty()) {
                        artist.                    thumbnail = upscaleThumbnailUrl(stringValue(thumbs->back(), "url"));
                    }
                }
            }
        }
        result.push_back(std::move(artist));
    }
    return result;
}

std::vector<std::pair<std::string, std::string>> innerTubeHeaders() {
    return {
        {"Content-Type", "application/json"},
        {"Origin", "https://music.youtube.com"},
        {"Referer", "https://music.youtube.com/"},
        {"X-Goog-Api-Format-Version", "1"},
    };
}

}  // namespace

std::vector<Track> extractFilteredSongs(const nlohmann::json& body) {
    const auto* root = findKey(body, "continuationContents");
    if (root == nullptr) root = findKey(body, "contents");
    if (root == nullptr) return {};
    std::vector<Track> result;
    for (const auto* renderer : findRenderers(*root)) {
        Track track = parseRenderer(*renderer);
        if (!track.videoId.empty()) result.push_back(track);
    }
    return result;
}

std::vector<Track> extractRadioTracks(const nlohmann::json& body) {
    const auto* root = findKey(body, "continuationContents");
    if (root == nullptr) root = findKey(body, "contents");
    if (root == nullptr) return {};
    std::vector<Track> result;
    for (const auto* renderer : findRadioRenderers(*root)) {
        Track track = parseRadioRenderer(*renderer);
        if (!track.videoId.empty()) result.push_back(std::move(track));
    }
    return result;
}

std::optional<std::string> extractSearchContinuation(const nlohmann::json& body) {
    const auto* root = findKey(body, "continuationContents");
    if (root == nullptr) root = findKey(body, "contents");
    if (root == nullptr) return std::nullopt;
    return findContinuation(*root);
}

std::vector<Track> extractPlaylistSongs(const nlohmann::json& body) {
    const auto* root = findKey(body, "continuationContents");
    if (root == nullptr) root = findKey(body, "contents");
    if (root == nullptr) return {};
    std::vector<Track> result;
    for (const auto* renderer : findRenderers(*root)) {
        Track track = parseRenderer(*renderer);
        if (!track.videoId.empty()) result.push_back(std::move(track));
    }
    return dedupeByVideoId(result);
}

std::optional<std::string> extractPlaylistTitle(const nlohmann::json& body) {
    const auto* root = findKey(body, "contents");
    if (root == nullptr) return std::nullopt;
    return findPlaylistHeaderTitle(*root);
}

std::optional<std::string> extractPlaylistId(const std::string& input) {
    const std::string trimmed = trim(input);
    if (trimmed.empty()) return std::nullopt;
    static const std::regex urlParamPattern(R"([?&]list=([\w-]+))");
    std::smatch match;
    if (std::regex_search(trimmed, match, urlParamPattern) && match.size() > 1) {
        return match[1].str();
    }
    static const std::regex barePattern(R"(^[\w-]{10,}$)");
    if (std::regex_match(trimmed, barePattern)) {
        return trimmed;
    }
    return std::nullopt;
}

bool isRadioPlaylistId(const std::string& playlistId) {
    return playlistId.rfind("RD", 0) == 0;
}

std::optional<std::string> extractVideoId(const std::string& input) {
    const std::string trimmed = trim(input);
    if (trimmed.empty()) return std::nullopt;

    auto isIdChar = [](char c) {
        const unsigned char u = static_cast<unsigned char>(c);
        return std::isalnum(u) || c == '-' || c == '_';
    };
    auto validEmbedded = [&](const std::string& id) {
        if (id.size() < 6 || id.size() > 20) return false;
        return std::all_of(id.begin(), id.end(), isIdChar);
    };
    auto takeId = [&](size_t begin) -> std::optional<std::string> {
        size_t end = begin;
        while (end < trimmed.size() && isIdChar(trimmed[end])) ++end;
        std::string id = trimmed.substr(begin, end - begin);
        if (!validEmbedded(id)) return std::nullopt;
        return id;
    };

    if (trimmed.rfind("yt:", 0) == 0) return takeId(3);

    for (const char* marker : {"youtu.be/", "/shorts/", "/live/", "/embed/"}) {
        if (const size_t pos = trimmed.find(marker); pos != std::string::npos) {
            return takeId(pos + std::string(marker).size());
        }
    }
    for (const char* marker : {"?v=", "&v="}) {
        if (const size_t pos = trimmed.find(marker); pos != std::string::npos) {
            return takeId(pos + std::string(marker).size());
        }
    }
    // Bare 11-char video ID (bare playlist IDs are longer/prefixed)
    if (trimmed.size() == 11 && std::all_of(trimmed.begin(), trimmed.end(), isIdChar)) {
        return trimmed;
    }
    return std::nullopt;
}

std::optional<std::string> extractLyricsBrowseId(const nlohmann::json& nextBody) {
    const auto* contents = findKey(nextBody, "contents");
    if (!contents) return std::nullopt;
    const auto* single = findKey(*contents, "singleColumnMusicWatchNextResultsRenderer");
    const auto* tabbed = single ? findKey(*single, "tabbedRenderer") : nullptr;
    const auto* watchTabs = tabbed ? findKey(*tabbed, "watchNextTabbedResultsRenderer") : nullptr;
    const auto* tabs = watchTabs ? findKey(*watchTabs, "tabs") : nullptr;
    if (!tabs || !tabs->is_array()) return std::nullopt;

    for (const auto& tab : *tabs) {
        const auto* tabRenderer = findKey(tab, "tabRenderer");
        if (!tabRenderer) continue;
        if (stringValue(*tabRenderer, "title") != "Lyrics") continue;
        const auto* endpoint = findKey(*tabRenderer, "endpoint");
        const auto* browse = endpoint ? findKey(*endpoint, "browseEndpoint") : nullptr;
        const std::string browseId = browse ? stringValue(*browse, "browseId") : "";
        if (!browseId.empty()) return browseId;
    }
    return std::nullopt;
}

std::optional<std::string> extractLyricsText(const nlohmann::json& browseBody) {
    const auto* contents = findKey(browseBody, "contents");
    const auto* sectionList = contents ? findKey(*contents, "sectionListRenderer") : nullptr;
    const auto* items = sectionList ? findKey(*sectionList, "contents") : nullptr;
    if (!items || !items->is_array() || items->empty()) return std::nullopt;
    const auto* shelf = findKey((*items)[0], "musicDescriptionShelfRenderer");
    const auto* desc = shelf ? findKey(*shelf, "description") : nullptr;
    const auto* runs = desc ? findKey(*desc, "runs") : nullptr;
    if (!runs || !runs->is_array()) return std::nullopt;

    std::string combined;
    for (const auto& run : *runs) {
        combined += stringValue(run, "text");
    }
    if (trim(combined).empty()) return std::nullopt;
    return combined;
}

std::vector<LyricsLine> parseLrc(const std::string& lrcText) {
    static const std::regex pattern(R"(^\[(\d+):(\d+(?:\.\d+)?)\](.*)$)");
    std::vector<LyricsLine> lines;
    std::istringstream stream(lrcText);
    std::string rawLine;
    while (std::getline(stream, rawLine)) {
        if (!rawLine.empty() && rawLine.back() == '\r') rawLine.pop_back();
        std::smatch match;
        if (!std::regex_match(rawLine, match, pattern) || match.size() < 4) continue;
        try {
            const int64_t minutes = std::stoll(match[1].str());
            const std::string secPart = match[2].str();
            int64_t millis = 0;
            const auto dot = secPart.find('.');
            if (dot != std::string::npos) {
                const int64_t secs = std::stoll(secPart.substr(0, dot));
                std::string fracStr = secPart.substr(dot + 1);
                if (fracStr.size() > 3) fracStr.resize(3);
                while (fracStr.size() < 3) fracStr.push_back('0');
                const int64_t frac = fracStr.empty() ? 0 : std::stoll(fracStr);
                millis = secs * 1000 + frac;
            } else {
                millis = std::stoll(secPart) * 1000;
            }
            const std::string text = trim(match[3].str());
            if (text.empty()) continue;
            lines.push_back({minutes * 60000 + millis, text});
        } catch (...) {
        }
    }
    return lines;
}

InnerTube::InnerTube(Http& http, Visitor& visitor) : http_(http), visitor_(visitor) {}

nlohmann::json InnerTube::searchRequest(const std::string& query, const std::string& params) {
    const std::string url = std::string("https://music.youtube.com/youtubei/v1/search?key=") + kApiKey + "&prettyPrint=false";
    nlohmann::json body;
    body["context"]["client"]["clientName"] = "WEB_REMIX";
    body["context"]["client"]["clientVersion"] = kClientVersion;
    body["query"] = query;
    if (!params.empty()) body["params"] = params;

    const auto response = http_.post(url, body.dump(), innerTubeHeaders(), kUserAgent);
    if (response.status < 200 || response.status >= 300) {
        throw std::runtime_error("InnerTube search failed with HTTP " + std::to_string(response.status));
    }
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(response.body);
    } catch (const nlohmann::json::exception&) {
        throw std::runtime_error("InnerTube search returned invalid JSON");
    }
    const auto visitor = stringValue(parsed.value("responseContext", nlohmann::json::object()), "visitorData");
    if (!visitor.empty()) visitor_.seed(visitor);
    return parsed;
}

nlohmann::json InnerTube::continuationRequest(const std::string& continuation) {
    const std::string encoded = urlEncode(continuation);
    const std::string url = std::string("https://music.youtube.com/youtubei/v1/search?key=") + kApiKey +
                            "&prettyPrint=false&ctoken=" + encoded + "&continuation=" + encoded + "&type=next";
    nlohmann::json body;
    body["context"]["client"]["clientName"] = "WEB_REMIX";
    body["context"]["client"]["clientVersion"] = kClientVersion;

    const auto response = http_.post(url, body.dump(), innerTubeHeaders(), kUserAgent);
    if (response.status < 200 || response.status >= 300) {
        throw std::runtime_error("InnerTube continuation failed with HTTP " + std::to_string(response.status));
    }
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(response.body);
    } catch (const nlohmann::json::exception&) {
        throw std::runtime_error("InnerTube continuation returned invalid JSON");
    }
    const auto visitor = stringValue(parsed.value("responseContext", nlohmann::json::object()), "visitorData");
    if (!visitor.empty()) visitor_.seed(visitor);
    return parsed;
}

nlohmann::json InnerTube::nextRequest(const std::string& videoId, const std::string& playlistId) {
    const std::string url = std::string("https://music.youtube.com/youtubei/v1/next?key=") + kApiKey + "&prettyPrint=false";
    nlohmann::json body;
    body["context"]["client"]["clientName"] = "WEB_REMIX";
    body["context"]["client"]["clientVersion"] = kClientVersion;
    body["videoId"] = videoId;
    if (!playlistId.empty()) body["playlistId"] = playlistId;

    const auto response = http_.post(url, body.dump(), innerTubeHeaders(), kUserAgent);
    if (response.status < 200 || response.status >= 300) {
        throw std::runtime_error("InnerTube next failed with HTTP " + std::to_string(response.status));
    }
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(response.body);
    } catch (const nlohmann::json::exception&) {
        throw std::runtime_error("InnerTube next returned invalid JSON");
    }
    const auto visitor = stringValue(parsed.value("responseContext", nlohmann::json::object()), "visitorData");
    if (!visitor.empty()) visitor_.seed(visitor);
    return parsed;
}

nlohmann::json InnerTube::playerRequest(const std::string& videoId) {
    const std::string url = std::string("https://music.youtube.com/youtubei/v1/player?key=") + kApiKey + "&prettyPrint=false";
    nlohmann::json body;
    body["context"]["client"]["clientName"] = "WEB_REMIX";
    body["context"]["client"]["clientVersion"] = kClientVersion;
    body["videoId"] = videoId;

    const auto response = http_.post(url, body.dump(), innerTubeHeaders(), kUserAgent);
    if (response.status < 200 || response.status >= 300) {
        throw std::runtime_error("InnerTube player failed with HTTP " + std::to_string(response.status));
    }
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(response.body);
    } catch (const nlohmann::json::exception&) {
        throw std::runtime_error("InnerTube player returned invalid JSON");
    }
    const auto visitor = stringValue(parsed.value("responseContext", nlohmann::json::object()), "visitorData");
    if (!visitor.empty()) visitor_.seed(visitor);
    return parsed;
}

nlohmann::json InnerTube::browse(const std::string& browseId) {
    const std::string url = std::string("https://music.youtube.com/youtubei/v1/browse?key=") + kApiKey + "&prettyPrint=false";
    nlohmann::json body;
    body["context"]["client"]["clientName"] = "WEB_REMIX";
    body["context"]["client"]["clientVersion"] = kClientVersion;
    body["browseId"] = browseId;

    const auto response = http_.post(url, body.dump(), innerTubeHeaders(), kUserAgent);
    if (response.status < 200 || response.status >= 300) {
        throw std::runtime_error("InnerTube browse failed with HTTP " + std::to_string(response.status));
    }
    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(response.body);
    } catch (const nlohmann::json::exception&) {
        throw std::runtime_error("InnerTube browse returned invalid JSON");
    }
    const auto visitor = stringValue(parsed.value("responseContext", nlohmann::json::object()), "visitorData");
    if (!visitor.empty()) visitor_.seed(visitor);
    return parsed;
}

ImportedPlaylist InnerTube::importPlaylist(const std::string& url) {
    const auto playlistId = extractPlaylistId(url);
    if (!playlistId) {
        throw std::runtime_error("That doesn't look like a YouTube playlist link.");
    }
    if (isRadioPlaylistId(*playlistId)) {
        auto tracks = extractRadioTracks(nextRequest("", *playlistId));
        if (tracks.empty()) {
            throw std::runtime_error("This YouTube Mix is empty or unavailable.");
        }
        return {"YouTube Mix", std::move(tracks)};
    }
    const std::string browseId = playlistId->rfind("VL", 0) == 0 ? *playlistId : "VL" + *playlistId;
    const auto response = browse(browseId);
    auto tracks = extractPlaylistSongs(response);
    if (tracks.empty()) {
        throw std::runtime_error("This playlist is empty, private, or requires signing in to view.");
    }
    const std::string title = extractPlaylistTitle(response).value_or("Imported Playlist");
    return {title.empty() ? "Imported Playlist" : title, std::move(tracks)};
}

Track InnerTube::resolveVideo(const std::string& videoId) {
    if (videoId.empty()) throw std::runtime_error("No video ID to resolve.");
    const nlohmann::json response = playerRequest(videoId);
    const nlohmann::json details = response.value("videoDetails", nlohmann::json::object());
    const std::string title = stringValue(details, "title");
    if (title.empty()) {
        const std::string reason =
            stringValue(response.value("playabilityStatus", nlohmann::json::object()), "reason");
        throw std::runtime_error(reason.empty() ? "That YouTube video is unavailable."
                                                : "That YouTube video is unavailable: " + reason);
    }

    std::string thumbnail;
    if (const auto* thumbs = findKey(details, "thumbnail")) {
        if (const auto* list = findKey(*thumbs, "thumbnails")) {
            if (list->is_array() && !list->empty()) {
                thumbnail = upscaleThumbnailUrl(stringValue(list->back(), "url"));
            }
        }
    }

    int64_t durationMs = 0;
    const auto lenIt = details.find("lengthSeconds");
    if (lenIt != details.end()) {
        try {
            durationMs = static_cast<int64_t>(std::stoll(lenIt->is_string() ? lenIt->get<std::string>()
                                                                             : std::to_string(lenIt->get<int64_t>()))) *
                         1000;
        } catch (...) {
            durationMs = 0;
        }
    }

    Track track;
    track.source = TrackSource::YouTube;
    track.id = trackIdForVideo(videoId);
    track.videoId = videoId;
    track.title = title;
    track.artist = stringValue(details, "author");
    if (track.artist.empty()) track.artist = "Unknown Artist";
    track.durationMs = durationMs;
    track.durationText = prettyDuration(durationMs);
    track.location = thumbnail;
    track.thumbnailUrl = thumbnail;
    return track;
}

std::optional<std::string> InnerTube::fetchPlainLyrics(const std::string& videoId) {
    if (videoId.empty()) return std::nullopt;
    try {
        const auto nextBody = nextRequest(videoId, "");
        const auto browseId = extractLyricsBrowseId(nextBody);
        if (!browseId) return std::nullopt;
        const auto browseBody = browse(*browseId);
        return extractLyricsText(browseBody);
    } catch (...) {
        return std::nullopt;
    }
}

CachedLyrics InnerTube::fetchLyrics(const std::string& videoId, const std::string& title, const std::string& artist) {
    CachedLyrics result;
    result.cached = true;

    // 1. Synced lyrics via LRCLIB (ported from Resona MusicRepositoryImpl.fetchSyncedLyrics)
    if (!title.empty()) {
        try {
            const std::string trimmedArtist = artist.size() > 100 ? artist.substr(0, 100) : artist;
            const std::string trimmedTitle = title.size() > 100 ? title.substr(0, 100) : title;
            const std::string url = "https://lrclib.net/api/get?artist_name=" + urlEncode(trimmedArtist) +
                                    "&track_name=" + urlEncode(trimmedTitle);
            const auto response = http_.get(url, {{"Accept", "application/json"}}, "ResonaMetroPlayer/1.0");
            if (response.status >= 200 && response.status < 300 && !response.body.empty()) {
                const auto json = nlohmann::json::parse(response.body);
                const std::string syncedRaw = stringValue(json, "syncedLyrics");
                if (!syncedRaw.empty()) {
                    result.synced = parseLrc(syncedRaw);
                }
                const std::string plainRaw = stringValue(json, "plainLyrics");
                if (!plainRaw.empty()) {
                    result.plain = plainRaw;
                }
            }
        } catch (...) {
        }
    }

    // 2. Fallback to InnerTube Lyrics tab if no plain lyrics yet
    if (result.plain.empty() && !videoId.empty()) {
        if (auto ytPlain = fetchPlainLyrics(videoId)) {
            result.plain = *ytPlain;
        }
    }

    return result;
}

std::vector<Track> InnerTube::songRadio(const std::string& videoId) {
    if (videoId.empty()) return {};
    return dedupeByVideoId(extractRadioTracks(nextRequest(videoId, "RDAMVM" + videoId)));
}

std::vector<Track> InnerTube::searchSongs(const std::string& query) {
    return extractFilteredSongs(searchRequest(query, kSongsParams));
}

std::vector<Track> InnerTube::searchVideos(const std::string& query) {
    return extractFilteredSongs(searchRequest(query, kVideosParams));
}

std::vector<Track> InnerTube::searchAll(const std::string& query) {
    std::vector<Track> result;
    try {
        result = searchSongs(query);
    } catch (const std::exception& error) {
        try {
            result = searchVideos(query);
        } catch (...) {
            throw error;
        }
    }
    try {
        appendUnique(result, searchVideos(query));
    } catch (...) {
    }
    return result;
}

SongSearchPage InnerTube::searchSongsPage(const std::string& query) {
    const auto songsBody = searchRequest(query, kSongsParams);
    std::vector<Track> videos;
    try {
        videos = extractFilteredSongs(searchRequest(query, kVideosParams));
    } catch (...) {
    }

    SongSearchPage page;
    page.songs = mergeInVideoUploads(dedupeByVideoId(extractFilteredSongs(songsBody)), videos);
    page.continuationToken = extractSearchContinuation(songsBody).value_or("");
    try {
        page.artists = parseArtists(searchRequest(query, ""));
    } catch (...) {
    }
    return page;
}

SongSearchPage InnerTube::loadMoreSongResults(const std::string& continuation) {
    if (continuation.empty()) return {};
    const auto body = continuationRequest(continuation);
    SongSearchPage page;
    page.songs = dedupeByVideoId(extractFilteredSongs(body));
    page.continuationToken = extractSearchContinuation(body).value_or("");
    return page;
}

std::vector<ArtistSummary> InnerTube::searchArtists(const std::string& query) {
    try {
        return parseArtists(searchRequest(query, ""));
    } catch (...) {
        return {};
    }
}

}  // namespace resona
