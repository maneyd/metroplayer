#include "storage/library_store.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>

namespace resona {

namespace {

std::string getString(const nlohmann::json& value, const char* key, const std::string& fallback = "") {
    if (!value.is_object()) return fallback;
    const auto it = value.find(key);
    if (it == value.end() || !it->is_string()) return fallback;
    return it->get<std::string>();
}

int64_t getInt(const nlohmann::json& value, const char* key, int64_t fallback = 0) {
    if (!value.is_object()) return fallback;
    const auto it = value.find(key);
    if (it == value.end()) return fallback;
    if (it->is_number_integer()) return it->get<int64_t>();
    if (it->is_number_unsigned()) return static_cast<int64_t>(it->get<uint64_t>());
    if (it->is_string()) {
        try {
            return std::stoll(it->get<std::string>());
        } catch (...) {
        }
    }
    return fallback;
}

std::string nowIso() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    gmtime_r(&time, &tm);
    std::ostringstream out;
    out << std::put_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
    return out.str();
}

std::vector<std::string> stringArray(const nlohmann::json& value) {
    std::vector<std::string> result;
    if (!value.is_array()) return result;
    for (const auto& item : value) {
        if (item.is_string()) result.push_back(item.get<std::string>());
    }
    return result;
}

}  // namespace

nlohmann::json trackToJson(const Track& track) {
    return {
        {"source", track.source == TrackSource::YouTube ? "youtube" : "local"},
        {"id", track.id},
        {"title", track.title},
        {"artist", track.artist},
        {"album", track.album},
        {"durationText", track.durationText},
        {"durationMs", track.durationMs},
        {"location", track.location},
        {"thumbnailUrl", track.thumbnailUrl},
        {"videoId", track.videoId},
        {"fileSize", track.fileSize},
        {"modifiedAt", track.modifiedAt},
    };
}

Track trackFromJson(const nlohmann::json& value) {
    Track track;
    track.source = getString(value, "source") == "youtube" ? TrackSource::YouTube : TrackSource::Local;
    track.id = getString(value, "id");
    track.title = getString(value, "title");
    track.artist = getString(value, "artist");
    track.album = getString(value, "album");
    track.durationText = getString(value, "durationText");
    track.durationMs = getInt(value, "durationMs");
    track.location = getString(value, "location");
    track.thumbnailUrl = getString(value, "thumbnailUrl");
    if (track.thumbnailUrl.empty() && track.source == TrackSource::YouTube &&
        (track.location.rfind("http://", 0) == 0 || track.location.rfind("https://", 0) == 0)) {
        track.thumbnailUrl = track.location;
    }
    track.videoId = getString(value, "videoId");
    track.fileSize = getInt(value, "fileSize");
    track.modifiedAt = getInt(value, "modifiedAt");
    return track;
}

LibraryStore::LibraryStore(const Paths& paths)
    : catalog_(paths.dataDir() / "catalog.json"),
      likes_(paths.dataDir() / "liked_songs.json"),
      history_(paths.dataDir() / "play_history.json"),
      playCounts_(paths.dataDir() / "play_counts.json"),
      searchHistory_(paths.dataDir() / "search_history.json"),
      playlists_(paths.dataDir() / "user_playlists.json"),
      downloads_(paths.dataDir() / "downloaded_songs.json"),
      lyricsCache_(paths.dataDir() / "lyrics_cache.json"),
      localIndex_(paths.dataDir() / "local_index.json") {}

LibraryStore::~LibraryStore() {
    flushCatalog();
}

void LibraryStore::flushCatalog() {
    std::lock_guard<std::mutex> lock(catalogMutex_);
    if (!catalogDirty_) return;
    catalog_.save(catalogCache_);
    catalogDirty_ = false;
}

void LibraryStore::ensureCatalogLocked() const {
    if (catalogLoaded_) return;
    catalogCache_ = catalog_.load(nlohmann::json::object());
    if (!catalogCache_.is_object()) catalogCache_ = nlohmann::json::object();
    catalogLoaded_ = true;
}

void LibraryStore::ensureLyricsLocked() const {
    if (lyricsLoaded_) return;
    lyricsData_ = lyricsCache_.load(nlohmann::json::object());
    if (!lyricsData_.is_object()) lyricsData_ = nlohmann::json::object();
    lyricsLoaded_ = true;
}

void LibraryStore::remember(const Track& track) {
    remember(std::vector<Track>{track});
}

void LibraryStore::remember(const std::vector<Track>& tracks) {
    std::lock_guard<std::mutex> lock(catalogMutex_);
    ensureCatalogLocked();
    bool changed = false;
    for (const auto& track : tracks) {
        if (track.id.empty()) continue;
        const auto value = trackToJson(track);
        const auto it = catalogCache_.find(track.id);
        if (it != catalogCache_.end() && *it == value) continue;
        catalogCache_[track.id] = value;
        changed = true;
    }
    if (changed) {
        catalogDirty_ = true;
        catalogTracksLoaded_ = false;
        revision_.fetch_add(1, std::memory_order_release);
    }
}

std::optional<Track> LibraryStore::track(const std::string& id) const {
    std::lock_guard<std::mutex> lock(catalogMutex_);
    ensureCatalogLocked();
    const auto it = catalogCache_.find(id);
    if (it == catalogCache_.end()) return std::nullopt;
    return trackFromJson(*it);
}

std::vector<Track> LibraryStore::catalog() const {
    std::lock_guard<std::mutex> lock(catalogMutex_);
    ensureCatalogLocked();
    if (!catalogTracksLoaded_) {
        catalogTracksCache_.clear();
        for (const auto& [id, value] : catalogCache_.items()) {
            (void)id;
            catalogTracksCache_.push_back(trackFromJson(value));
        }
        catalogTracksLoaded_ = true;
    }
    return catalogTracksCache_;
}

bool LibraryStore::isLiked(const std::string& id) const {
    const auto values = stringArray(likes_.load());
    return std::find(values.begin(), values.end(), id) != values.end();
}

void LibraryStore::setLiked(const std::string& id, bool liked) {
    auto values = stringArray(likes_.load());
    values.erase(std::remove(values.begin(), values.end(), id), values.end());
    if (liked) values.insert(values.begin(), id);
    likes_.save(values);
    revision_.fetch_add(1, std::memory_order_release);
}

std::vector<Track> LibraryStore::liked() const {
    std::vector<Track> result;
    for (const auto& id : stringArray(likes_.load())) {
        if (auto item = track(id)) result.push_back(*item);
    }
    return result;
}

void LibraryStore::recordPlay(const Track& track) {
    // Lifetime play totals live in play_counts.json so that evicting a track
    // from the 100-entry recency history no longer resets its count to 1 the
    // next time it is played. The history entry still carries the running
    // total for display, and legacy installs (no counts file yet) seed their
    // totals from the existing history entry counts.
    auto counts = playCounts_.load(nlohmann::json::object());
    if (!counts.is_object()) counts = nlohmann::json::object();
    auto entries = history_.load();
    if (!entries.is_array()) entries = nlohmann::json::array();
    int64_t prior = 0;
    if (counts.contains(track.id) && counts[track.id].is_number()) {
        prior = counts[track.id].get<int64_t>();
    }
    for (const auto& entry : entries) {
        if (getString(entry, "trackId") != track.id) continue;
        prior = std::max(prior, getInt(entry, "count"));
        break;
    }
    const int64_t total = prior + 1;
    counts[track.id] = total;
    playCounts_.save(counts);
    nlohmann::json updated = {{"trackId", track.id}, {"playedAt", nowIso()}, {"count", total}};
    entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const nlohmann::json& entry) {
        return getString(entry, "trackId") == track.id;
    }), entries.end());
    entries.insert(entries.begin(), updated);
    while (entries.size() > 100) entries.erase(entries.end() - 1);
    history_.save(entries);
    revision_.fetch_add(1, std::memory_order_release);
}

std::vector<PlayHistoryEntry> LibraryStore::history() const {
    std::vector<PlayHistoryEntry> result;
    const auto entries = history_.load();
    if (!entries.is_array()) return result;
    for (const auto& entry : entries) {
        result.push_back({getString(entry, "trackId"), getString(entry, "playedAt"), static_cast<int>(getInt(entry, "count"))});
    }
    return result;
}

std::unordered_map<std::string, int> LibraryStore::playCounts() const {
    std::unordered_map<std::string, int> counts;
    const auto archived = playCounts_.load(nlohmann::json::object());
    if (archived.is_object()) {
        for (const auto& [id, value] : archived.items()) {
            if (value.is_number()) counts[id] = static_cast<int>(value.get<int64_t>());
        }
    }
    // Overlay the live recency history (covers legacy installs that predate
    // play_counts.json, and keeps totals correct if either file drifts),
    // keeping the larger total per track.
    for (const auto& entry : history()) {
        counts[entry.trackId] = std::max(counts[entry.trackId], entry.count);
    }
    return counts;
}

void LibraryStore::removePlayHistory(const std::string& trackId) {
    auto entries = history_.load();
    if (entries.is_array()) {
        entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const nlohmann::json& entry) {
            return getString(entry, "trackId") == trackId;
        }), entries.end());
        history_.save(entries);
    }
    auto counts = playCounts_.load(nlohmann::json::object());
    if (counts.is_object() && counts.erase(trackId) > 0) playCounts_.save(counts);
    revision_.fetch_add(1, std::memory_order_release);
}

void LibraryStore::clearPlayHistory() {
    history_.save(nlohmann::json::array());
    playCounts_.save(nlohmann::json::object());
    revision_.fetch_add(1, std::memory_order_release);
}

void LibraryStore::recordSearch(const std::string& query) {
    if (query.empty()) return;
    auto values = stringArray(searchHistory_.load());
    std::string lowered = query;
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    values.erase(std::remove_if(values.begin(), values.end(), [&](const std::string& item) {
        std::string itemLower = item;
        std::transform(itemLower.begin(), itemLower.end(), itemLower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return itemLower == lowered;
    }), values.end());
    values.insert(values.begin(), query);
    while (values.size() > 20) values.pop_back();
    searchHistory_.save(values);
    revision_.fetch_add(1, std::memory_order_release);
}

std::vector<std::string> LibraryStore::searchHistory() const {
    return stringArray(searchHistory_.load());
}

void LibraryStore::removeSearchHistory(const std::string& query) {
    auto values = stringArray(searchHistory_.load());
    values.erase(std::remove(values.begin(), values.end(), query), values.end());
    searchHistory_.save(values);
    revision_.fetch_add(1, std::memory_order_release);
}

void LibraryStore::clearSearchHistory() {
    searchHistory_.save(nlohmann::json::array());
    revision_.fetch_add(1, std::memory_order_release);
}

std::vector<Playlist> LibraryStore::playlists() const {
    std::vector<Playlist> result;
    const auto values = playlists_.load();
    if (!values.is_array()) return result;
    for (const auto& value : values) {
        if (!value.is_object()) continue;
        const auto it = value.find("trackIds");
        const auto tracks = (it != value.end()) ? stringArray(*it) : std::vector<std::string>{};
        result.push_back({getString(value, "id"), getString(value, "name"), tracks});
    }
    return result;
}

Playlist LibraryStore::createPlaylist(const std::string& name, const std::vector<std::string>& trackIds) {
    auto values = playlists_.load();
    if (!values.is_array()) values = nlohmann::json::array();
    Playlist playlist;
    playlist.id = "pl:" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    playlist.name = name;
    playlist.trackIds = trackIds;
    nlohmann::json entry = nlohmann::json::object();
    entry["id"] = playlist.id;
    entry["name"] = playlist.name;
    entry["trackIds"] = playlist.trackIds;
    values.insert(values.begin(), std::move(entry));
    playlists_.save(values);
    revision_.fetch_add(1, std::memory_order_release);
    return playlist;
}

void LibraryStore::addToPlaylist(const std::string& playlistId, const std::string& trackId) {
    auto values = playlists_.load();
    if (!values.is_array()) return;
    for (auto& value : values) {
        if (!value.is_object() || getString(value, "id") != playlistId) continue;
        const auto it = value.find("trackIds");
        auto tracks = (it != value.end()) ? stringArray(*it) : std::vector<std::string>{};
        if (std::find(tracks.begin(), tracks.end(), trackId) == tracks.end()) tracks.push_back(trackId);
        value["trackIds"] = tracks;
        break;
    }
    playlists_.save(values);
    revision_.fetch_add(1, std::memory_order_release);
}

void LibraryStore::removeFromPlaylist(const std::string& playlistId, const std::string& trackId) {
    auto values = playlists_.load();
    if (!values.is_array()) return;
    for (auto& value : values) {
        if (!value.is_object() || getString(value, "id") != playlistId) continue;
        const auto it = value.find("trackIds");
        auto tracks = (it != value.end()) ? stringArray(*it) : std::vector<std::string>{};
        tracks.erase(std::remove(tracks.begin(), tracks.end(), trackId), tracks.end());
        value["trackIds"] = tracks;
        break;
    }
    playlists_.save(values);
    revision_.fetch_add(1, std::memory_order_release);
}

void LibraryStore::deletePlaylist(const std::string& playlistId) {
    auto values = playlists_.load();
    if (!values.is_array()) return;
    values.erase(std::remove_if(values.begin(), values.end(), [&](const nlohmann::json& value) {
        return getString(value, "id") == playlistId;
    }), values.end());
    playlists_.save(values);
    revision_.fetch_add(1, std::memory_order_release);
}

std::vector<DownloadedSong> LibraryStore::downloads() const {
    std::vector<DownloadedSong> result;
    auto values = downloads_.load();
    if (!values.is_array()) return result;
    nlohmann::json kept = nlohmann::json::array();
    bool pruned = false;
    for (const auto& value : values) {
        const std::string path = getString(value, "path");
        std::error_code ec;
        if (!path.empty() && !std::filesystem::exists(path, ec)) {
            // The file vanished (deleted/moved externally). Drop the stale
            // record from storage as well as from the result so the JSON does
            // not accumulate dead download entries forever.
            pruned = true;
            continue;
        }
        kept.push_back(value);
        result.push_back({getString(value, "id"), path, getString(value, "title"),
                          getString(value, "artist"), getInt(value, "durationMs")});
    }
    if (pruned) {
        downloads_.save(kept);
        revision_.fetch_add(1, std::memory_order_release);
    }
    return result;
}

void LibraryStore::addDownload(const DownloadedSong& song) {
    auto values = downloads_.load();
    if (!values.is_array()) values = nlohmann::json::array();
    values.erase(std::remove_if(values.begin(), values.end(), [&](const nlohmann::json& value) {
        return getString(value, "id") == song.id;
    }), values.end());
    values.push_back({{"id", song.id}, {"path", song.path}, {"title", song.title},
                      {"artist", song.artist}, {"durationMs", song.durationMs}});
    downloads_.save(values);
    revision_.fetch_add(1, std::memory_order_release);
}

void LibraryStore::removeDownload(const std::string& id) {
    auto values = downloads_.load();
    if (!values.is_array()) return;
    values.erase(std::remove_if(values.begin(), values.end(), [&](const nlohmann::json& value) {
        return getString(value, "id") == id;
    }), values.end());
    downloads_.save(values);
    revision_.fetch_add(1, std::memory_order_release);
}

std::optional<DownloadedSong> LibraryStore::download(const std::string& id) const {
    for (const auto& song : downloads()) {
        if (song.id == id) return song;
    }
    return std::nullopt;
}

std::optional<CachedLyrics> LibraryStore::cachedLyrics(const std::string& id) const {
    std::lock_guard<std::mutex> lock(lyricsMutex_);
    ensureLyricsLocked();
    const auto it = lyricsData_.find(id);
    if (it == lyricsData_.end() || !it->is_object()) return std::nullopt;
    CachedLyrics result;
    result.cached = true;
    result.plain = getString(*it, "plain");
    const auto syncedIt = it->find("synced");
    if (syncedIt != it->end() && syncedIt->is_array()) {
        for (const auto& item : *syncedIt) {
            if (!item.is_object()) continue;
            LyricsLine line;
            line.timestampMs = getInt(item, "t");
            line.text = getString(item, "line");
            if (!line.text.empty()) result.synced.push_back(std::move(line));
        }
    }
    return result;
}

void LibraryStore::cacheLyrics(const std::string& id, const std::string& plain, const std::vector<LyricsLine>& synced) {
    if (id.empty()) return;
    std::lock_guard<std::mutex> lock(lyricsMutex_);
    ensureLyricsLocked();
    auto syncedArr = nlohmann::json::array();
    for (const auto& line : synced) {
        syncedArr.push_back({{"t", line.timestampMs}, {"line", line.text}});
    }
    lyricsData_[id] = {{"plain", plain}, {"synced", syncedArr}};
    lyricsCache_.save(lyricsData_);
    revision_.fetch_add(1, std::memory_order_release);
}

std::vector<Track> LibraryStore::localTracks() const {
    std::vector<Track> result;
    const auto values = localIndex_.load();
    if (!values.is_array()) return result;
    for (const auto& value : values) result.push_back(trackFromJson(value));
    return result;
}

void LibraryStore::saveLocalTracks(const std::vector<Track>& tracks) {
    auto values = nlohmann::json::array();
    for (const auto& track : tracks) values.push_back(trackToJson(track));
    localIndex_.save(values);
    revision_.fetch_add(1, std::memory_order_release);
}

}  // namespace resona
