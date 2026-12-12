#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "domain/models.hpp"
#include "storage/json_store.hpp"
#include "storage/paths.hpp"

namespace resona {

nlohmann::json trackToJson(const Track& track);
Track trackFromJson(const nlohmann::json& value);

class LibraryStore {
public:
    explicit LibraryStore(const Paths& paths);
    ~LibraryStore();

    uint64_t revision() const { return revision_.load(std::memory_order_acquire); }
    void flushCatalog();

    void remember(const Track& track);
    void remember(const std::vector<Track>& tracks);
    std::optional<Track> track(const std::string& id) const;
    std::vector<Track> catalog() const;

    bool isLiked(const std::string& id) const;
    void setLiked(const std::string& id, bool liked);
    std::vector<Track> liked() const;

    void recordPlay(const Track& track);
    std::vector<PlayHistoryEntry> history() const;
    std::unordered_map<std::string, int> playCounts() const;
    void removePlayHistory(const std::string& trackId);
    void clearPlayHistory();

    void recordSearch(const std::string& query);
    std::vector<std::string> searchHistory() const;
    void removeSearchHistory(const std::string& query);
    void clearSearchHistory();

    std::vector<Playlist> playlists() const;
    Playlist createPlaylist(const std::string& name, const std::vector<std::string>& trackIds = {});
    void addToPlaylist(const std::string& playlistId, const std::string& trackId);
    void removeFromPlaylist(const std::string& playlistId, const std::string& trackId);
    void deletePlaylist(const std::string& playlistId);

    std::vector<DownloadedSong> downloads() const;
    void addDownload(const DownloadedSong& song);
    void removeDownload(const std::string& id);
    std::optional<DownloadedSong> download(const std::string& id) const;

    std::optional<CachedLyrics> cachedLyrics(const std::string& id) const;
    void cacheLyrics(const std::string& id, const std::string& plain, const std::vector<LyricsLine>& synced);

    std::vector<Track> localTracks() const;
    void saveLocalTracks(const std::vector<Track>& tracks);

private:
    JsonFile catalog_;
    JsonFile likes_;
    JsonFile history_;
    JsonFile playCounts_;
    JsonFile searchHistory_;
    JsonFile playlists_;
    JsonFile downloads_;
    JsonFile lyricsCache_;
    JsonFile localIndex_;

    mutable std::mutex catalogMutex_;
    mutable nlohmann::json catalogCache_ = nlohmann::json::object();
    mutable bool catalogLoaded_ = false;
    mutable std::vector<Track> catalogTracksCache_;
    mutable bool catalogTracksLoaded_ = false;
    mutable bool catalogDirty_ = false;
    mutable std::atomic<uint64_t> revision_{0};

    mutable std::mutex lyricsMutex_;
    mutable nlohmann::json lyricsData_ = nlohmann::json::object();
    mutable bool lyricsLoaded_ = false;

    void ensureCatalogLocked() const;
    void ensureLyricsLocked() const;
};

}  // namespace resona
