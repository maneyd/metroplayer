#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "audio/audio_engine.hpp"
#include "domain/models.hpp"
#include "local/scanner.hpp"
#include "network/http.hpp"
#include "storage/library_store.hpp"
#include "storage/paths.hpp"
#include "youtube/extractor.hpp"
#include "youtube/innertube.hpp"
#include "youtube/visitor.hpp"

namespace resona {

class PlayerController {
public:
    explicit PlayerController(Paths paths);

    std::vector<Track> scan(const std::vector<std::filesystem::path>& roots);
    std::vector<Track> localTracks() const;
    std::vector<Track> searchLocal(const std::string& query) const;
    std::vector<Track> search(const std::string& query);

    void play(const Track& track);
    void playInContext(const Track& track, const std::vector<Track>& context);
    void playFromSearch(const Track& track, const std::vector<Track>& results);
    void playList(const std::vector<Track>& tracks, bool shuffleMode);
    std::vector<Track> playQuery(const std::string& query);
    void playById(const std::string& id);
    void playPlaylist(const std::string& playlistId);

    void enqueue(const Track& track);
    void playNext(const Track& track);
    void enqueueById(const std::string& id);
    void moveQueueItem(size_t fromIndex, size_t toIndex);
    void jumpToQueueIndex(size_t index);

    void next();
    void previous();
    void pause();
    void resume();
    void togglePause();
    void stop();
    void seek(int64_t ms);
    void setVolume(float volume);
    void setScheduledStartEpochMs(int64_t epochMs);
    void setShuffle(bool enabled);
    void setRepeat(const std::string& mode);
    void wait();

    void setLiked(const std::string& id, bool liked);
    bool isLiked(const std::string& id) const;
    std::vector<Track> liked() const;
    std::vector<Track> playHistory() const;
    std::unordered_map<std::string, int> playCounts() const;
    std::vector<std::string> searchHistory() const;
    void recordSearch(const std::string& query);
    void rememberTrack(const Track& track);
    void rememberTracks(const std::vector<Track>& tracks);
    void removeSearchHistory(const std::string& query);
    void clearSearchHistory();
    void removePlayHistory(const std::string& trackId);
    void clearPlayHistory();

    std::vector<Playlist> playlists() const;
    Playlist createPlaylist(const std::string& name);
    Playlist importPlaylistFromUrl(const std::string& url);
    Track resolveSongFromUrl(const std::string& url);
    void addToPlaylist(const std::string& playlistId, const std::string& trackId);
    void removeFromPlaylist(const std::string& playlistId, const std::string& trackId);
    void deletePlaylist(const std::string& playlistId);

    std::vector<DownloadedSong> downloads() const;
    bool isDownloaded(const std::string& id) const;
    std::string download(const std::string& id, std::function<void(float)> onProgress = {});
    void removeDownload(const std::string& id);

    CachedLyrics getLyrics(const Track& track);
    HomeFeed getHomeFeed();

    std::optional<Track> track(const std::string& id) const;
    std::vector<Track> catalog() const;
    uint64_t libraryRevision() const { return store_.revision(); }
    void flushCatalog() { store_.flushCatalog(); }
    PlayerSnapshot status() const;

private:
    Paths paths_;
    Http http_;
    LibraryStore store_;
    Visitor visitor_;
    InnerTube innerTube_;
    StreamExtractor extractor_;
    LocalScanner scanner_;
    AudioEngine engine_;

    mutable std::mutex stateMutex_;
    std::vector<Track> queue_;
    std::vector<Track> preShuffleQueue_;
    size_t index_ = 0;
    size_t loopStart_ = 0;
    size_t preShuffleLoopStart_ = 0;
    bool shuffle_ = false;
    std::string repeat_ = "off";
    std::string lastError_;
    Track current_;
    Track pending_;
    StreamSource currentStream_;
    std::set<std::string> excludedClients_;
    int retries_ = 0;
    std::atomic<bool> retryScheduled_{false};
    std::atomic<size_t> radioGeneration_{0};
    std::atomic<size_t> playGeneration_{0};
    std::mt19937 rng_;

    mutable std::mutex feedMutex_;
    std::string lastRecommendedQuery_;
    std::string lastTrendingQuery_;
    std::string lastNewQuery_;

    void startQueue(const Track& track, const std::vector<Track>& tracks);
    void shuffleTailLocked();
    void attachRadio(const Track& track, const Track& prior, size_t generation);
    std::vector<Track> radioFallback(const Track& track, const Track& prior) const;
    void startCurrent();
    void handleEnd();
    void handleError(const std::string& message);
    std::optional<Track> resolveTrack(const std::string& reference);
    StreamSource resolveStream(const Track& track, const std::set<std::string>& excluded);
    void prefetchNextStream();

    struct StreamCacheEntry {
        StreamSource stream;
        std::chrono::steady_clock::time_point fetched;
    };
    std::mutex streamCacheMutex_;
    std::unordered_map<std::string, StreamCacheEntry> streamCache_;
};

}  // namespace resona
