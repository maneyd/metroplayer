#include "player/player_controller.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <future>
#include <regex>
#include <stdexcept>
#include <thread>
#include <unordered_map>

#include "local/lyrics.hpp"

namespace resona {

namespace {

constexpr int64_t kDownloadChunk = 900000;

void schedule(std::function<void()> task) {
    std::thread([task = std::move(task)] { task(); }).detach();
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

std::string sanitize(const std::string& value) {
    std::string result;
    for (char ch : value) {
        if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '-' || ch == '_') result.push_back(ch);
        else result.push_back('_');
    }
    return result;
}

std::string downloadFileName(const Track& track) {
    std::string base;
    if (!track.artist.empty()) base += track.artist + " - ";
    base += track.title.empty() ? track.id : track.title;
    base = sanitize(base);
    while (!base.empty() && base.front() == '_') base.erase(base.begin());
    if (base.empty()) base = sanitize(track.id);
    if (base.size() > 120) base.resize(120);
    return base + ".m4a";
}

bool contains(const std::string& value, const std::string& needle) {
    return value.find(needle) != std::string::npos;
}

bool looksLikeReference(const std::string& value) {
    if (value.rfind("local:", 0) == 0 || value.rfind("yt:", 0) == 0) return true;
    return extractVideoId(value).has_value();
}

void appendUniqueTracks(std::vector<Track>& target, const std::vector<Track>& source,
                        const Track& exclude, const Track& prior) {
    std::set<std::string> seen;
    for (const auto& track : target) seen.insert(track.id);
    if (!exclude.id.empty()) seen.insert(exclude.id);
    if (!prior.id.empty()) seen.insert(prior.id);
    for (const auto& track : source) {
        if (track.id.empty() || !seen.insert(track.id).second) continue;
        target.push_back(track);
    }
}

const std::vector<std::string> kTrendingQueries = {
    "trending music",
    "trending songs right now",
    "viral hits",
    "chart toppers",
    "trending pop",
    "trending hip hop",
    "trending r&b",
    "trending electronic dance music",
    "trending rock",
    "trending indie",
    "trending k-pop",
    "trending afrobeats",
    "trending latin music",
    "trending country",
};

const std::vector<std::string> kNewQueries = {
    "new music releases",
    "new songs this week",
    "latest releases",
    "fresh new tracks",
    "new pop releases",
    "new hip hop releases",
    "new rock releases",
    "new indie releases",
    "new electronic music",
    "new r&b releases",
    "new k-pop releases",
    "new singles this week",
};

const std::vector<std::string> kRecommendedFallbackQueries = {
    "today's top hits",
    "popular hits right now",
    "feel good hits",
    "chart hits",
    "pop hits",
    "hip hop hits",
    "rock classics",
    "chill indie hits",
    "r&b hits",
    "dance hits",
    "throwback hits",
};

std::string pickQuery(const std::vector<std::string>& pool, const std::string& last, std::mt19937& rng) {
    if (pool.empty()) return {};
    if (pool.size() == 1) return pool.front();
    std::vector<std::string> candidates;
    for (const auto& q : pool) {
        if (q != last) candidates.push_back(q);
    }
    if (candidates.empty()) return pool.front();
    std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
    return candidates[dist(rng)];
}

}  // namespace

PlayerController::PlayerController(Paths paths)
    : paths_(std::move(paths)),
      store_(paths_),
      visitor_(paths_, http_),
      innerTube_(http_, visitor_),
      extractor_(http_, visitor_),
      scanner_(store_, paths_),
      rng_(static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count())) {
    engine_.setEndCallback([this] { handleEnd(); });
    engine_.setErrorCallback([this](const std::string& message) { handleError(message); });
}

std::vector<Track> PlayerController::scan(const std::vector<std::filesystem::path>& roots) {
    return scanner_.scan(roots);
}

std::vector<Track> PlayerController::localTracks() const {
    return scanner_.cached();
}

std::vector<Track> PlayerController::searchLocal(const std::string& query) const {
    const std::string needle = lower(query);
    std::vector<Track> result;
    for (const auto& track : localTracks()) {
        if (needle.empty() || contains(lower(track.title), needle) || contains(lower(track.artist), needle) ||
            contains(lower(track.album), needle)) {
            result.push_back(track);
        }
    }
    return result;
}

std::vector<Track> PlayerController::search(const std::string& query) {
    store_.recordSearch(query);
    std::vector<Track> result = searchLocal(query);
    try {
        std::vector<Track> found;
        for (const auto& track : innerTube_.searchAll(query)) {
            if (std::none_of(result.begin(), result.end(), [&](const Track& item) { return item.id == track.id; })) {
                result.push_back(track);
            }
            found.push_back(track);
        }
        store_.remember(found);
    } catch (const std::exception& error) {
        if (result.empty()) throw error;
        lastError_ = error.what();
    }
    return result;
}

void PlayerController::startQueue(const Track& track, const std::vector<Track>& tracks) {
    Track selected = track;
    std::vector<Track> resolved = tracks;
    if (resolved.empty()) resolved = {selected};
    const auto it = std::find_if(resolved.begin(), resolved.end(), [&](const Track& item) {
        return item.id == selected.id || (!selected.videoId.empty() && item.videoId == selected.videoId);
    });
    if (it != resolved.end()) selected = *it;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        queue_ = resolved;
        index_ = static_cast<size_t>(it == resolved.end() ? 0 : std::distance(resolved.begin(), it));
        loopStart_ = 0;
        preShuffleQueue_.clear();
        preShuffleLoopStart_ = 0;
        radioGeneration_.fetch_add(1);
        retries_ = 0;
        excludedClients_.clear();
        lastError_.clear();
    }
    startCurrent();
}

void PlayerController::play(const Track& track) {
    startQueue(track, {});
}

void PlayerController::playInContext(const Track& track, const std::vector<Track>& context) {
    startQueue(track, context);
}

void PlayerController::playFromSearch(const Track& track, const std::vector<Track>& results) {
    (void)results;
    Track prior;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (!current_.id.empty() && current_.id != track.id) prior = current_;
    }
    startQueue(track, {});
    attachRadio(track, prior, radioGeneration_.load());
}

void PlayerController::playList(const std::vector<Track>& tracks, bool shuffleMode) {
    if (tracks.empty()) return;
    std::vector<Track> list = tracks;
    if (shuffleMode) {
        std::shuffle(list.begin(), list.end(), rng_);
    }
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        shuffle_ = shuffleMode;
    }
    startQueue(list.front(), list);
    if (shuffleMode) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        preShuffleQueue_ = tracks;
        preShuffleLoopStart_ = 0;
    }
}

void PlayerController::shuffleTailLocked() {
    if (!shuffle_ || queue_.size() <= index_ + 1) return;
    preShuffleQueue_ = queue_;
    preShuffleLoopStart_ = loopStart_;
    std::shuffle(queue_.begin() + static_cast<std::ptrdiff_t>(index_ + 1), queue_.end(), rng_);
}

void PlayerController::attachRadio(const Track& track, const Track& prior, size_t generation) {
    schedule([this, track, prior, generation] {
        std::vector<Track> radio;
        try {
            radio = innerTube_.songRadio(track.videoId);
        } catch (...) {
        }
        if (radio.empty()) radio = radioFallback(track, prior);

        std::lock_guard<std::mutex> lock(stateMutex_);
        if (generation != radioGeneration_.load() || index_ >= queue_.size() ||
            queue_[index_].id != track.id) return;
        std::vector<Track> queue;
        if (!prior.id.empty()) queue.push_back(prior);
        queue.push_back(track);
        appendUniqueTracks(queue, radio, track, prior);
        if (queue.size() <= 1) return;
        store_.remember(queue);
        queue_ = queue;
        index_ = prior.id.empty() ? 0 : 1;
        loopStart_ = index_;
        if (shuffle_) shuffleTailLocked();
    });
}

std::vector<Track> PlayerController::radioFallback(const Track& track, const Track& prior) const {
    std::vector<Track> fallback;
    for (const auto& download : store_.downloads()) {
        if (auto item = store_.track(download.id)) fallback.push_back(*item);
    }
    appendUniqueTracks(fallback, store_.liked(), track, prior);
    appendUniqueTracks(fallback, scanner_.cached(), track, prior);
    std::mt19937 local(static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::shuffle(fallback.begin(), fallback.end(), local);
    return fallback;
}

std::vector<Track> PlayerController::playQuery(const std::string& query) {
    std::error_code ec;
    if (std::filesystem::exists(query, ec)) {
        const auto tracks = scan({std::filesystem::path(query)});
        if (!tracks.empty()) {
            play(tracks.front());
            return tracks;
        }
    }
    if (looksLikeReference(query)) {
        if (const auto resolved = resolveTrack(query)) {
            play(*resolved);
            return {*resolved};
        }
    }
    const auto results = search(query);
    if (results.empty()) return results;
    playFromSearch(results.front(), results);
    return results;
}

void PlayerController::playById(const std::string& id) {
    const auto resolved = resolveTrack(id);
    if (!resolved) throw std::runtime_error("No track found for: " + id);
    play(*resolved);
}

void PlayerController::playPlaylist(const std::string& playlistId) {
    std::vector<Playlist> lists = playlists();
    const auto it = std::find_if(lists.begin(), lists.end(), [&](const Playlist& item) { return item.id == playlistId; });
    if (it == lists.end()) throw std::runtime_error("Playlist not found");
    std::vector<Track> tracks;
    for (const auto& id : it->trackIds) {
        if (auto item = track(id)) tracks.push_back(*item);
    }
    if (tracks.empty()) throw std::runtime_error("Playlist is empty");
    startQueue(tracks.front(), tracks);
}

void PlayerController::enqueue(const Track& track) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    store_.remember(track);
    if (std::none_of(queue_.begin(), queue_.end(), [&](const Track& t) { return t.id == track.id; })) {
        queue_.push_back(track);
    }
}

void PlayerController::playNext(const Track& track) {
    bool shouldStart = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        store_.remember(track);
        if (queue_.empty()) {
            queue_.push_back(track);
            index_ = 0;
            loopStart_ = 0;
            shouldStart = true;
        } else {
            const std::string currentId = index_ < queue_.size() ? queue_[index_].id : std::string{};
            if (!currentId.empty() && currentId == track.id) return;
            queue_.erase(std::remove_if(queue_.begin(), queue_.end(), [&](const Track& t) {
                return t.id == track.id;
            }), queue_.end());
            // Re-anchor index_ on the current track after the erase shrank the
            // queue; guard against a stale/out-of-range index when the current
            // track is gone (e.g. an empty queue position at the tail).
            bool anchored = false;
            if (!currentId.empty()) {
                for (size_t i = 0; i < queue_.size(); ++i) {
                    if (queue_[i].id == currentId) {
                        index_ = i;
                        anchored = true;
                        break;
                    }
                }
            }
            if (!anchored) index_ = 0;
            if (index_ >= queue_.size()) index_ = 0;
            const size_t insertAt = std::min(index_ + 1, queue_.size());
            queue_.insert(queue_.begin() + static_cast<std::ptrdiff_t>(insertAt), track);
        }
    }
    if (shouldStart) startCurrent();
}

void PlayerController::enqueueById(const std::string& id) {
    const auto resolved = resolveTrack(id);
    if (!resolved) throw std::runtime_error("No track found for: " + id);
    enqueue(*resolved);
}

void PlayerController::moveQueueItem(size_t fromIndex, size_t toIndex) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (fromIndex >= queue_.size() || toIndex >= queue_.size() || fromIndex == toIndex) return;
    const std::string currentId = index_ < queue_.size() ? queue_[index_].id : std::string{};
    std::swap(queue_[fromIndex], queue_[toIndex]);
    for (size_t i = 0; i < queue_.size(); ++i) {
        if (queue_[i].id == currentId) {
            index_ = i;
            break;
        }
    }
}

void PlayerController::jumpToQueueIndex(size_t index) {
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (index >= queue_.size()) return;
        index_ = index;
        retries_ = 0;
        excludedClients_.clear();
    }
    startCurrent();
}

void PlayerController::next() {
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (queue_.empty()) return;
        if (index_ >= queue_.size()) index_ = 0;
        if (index_ + 1 < queue_.size()) {
            ++index_;
        } else if (repeat_ == "all") {
            index_ = loopStart_ < queue_.size() ? loopStart_ : 0;
        } else {
            schedule([this] { engine_.stop(); });
            return;
        }
        retries_ = 0;
        excludedClients_.clear();
    }
    startCurrent();
}

void PlayerController::previous() {
    const PlayerSnapshot snap = engine_.snapshot();
    if (snap.hasCurrent && snap.positionMs > 4000) {
        engine_.seekMs(0);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (queue_.empty()) return;
        if (index_ > loopStart_) {
            --index_;
        } else if (loopStart_ > 0 && index_ == loopStart_) {
            --index_;
        } else if (repeat_ == "all" && queue_.size() > 1) {
            index_ = queue_.size() - 1;
        } else {
            engine_.seekMs(0);
            return;
        }
        retries_ = 0;
        excludedClients_.clear();
    }
    startCurrent();
}

void PlayerController::pause() {
    engine_.setPaused(true);
}

void PlayerController::resume() {
    engine_.setPaused(false);
}

void PlayerController::togglePause() {
    const auto snap = engine_.snapshot();
    bool hasQueue = false;
    bool pending = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        hasQueue = !queue_.empty();
        pending = !pending_.id.empty();
    }
    if (pending) return;

    if (snap.hasCurrent) {
        if (snap.playing) {
            engine_.setPaused(true);
        } else if (snap.paused) {
            engine_.setPaused(false);
        } else if (hasQueue) {
            startCurrent();
        } else {
            startQueue(snap.current, {snap.current});
        }
        return;
    }
    if (hasQueue) {
        startCurrent();
        return;
    }

    for (const auto& track : playHistory()) {
        if (!track.id.empty()) {
            play(track);
            return;
        }
    }
    for (const auto& track : liked()) {
        if (!track.id.empty()) {
            play(track);
            return;
        }
    }
    for (const auto& track : localTracks()) {
        if (!track.id.empty()) {
            play(track);
            return;
        }
    }
}

void PlayerController::stop() {
    engine_.stop();
}

void PlayerController::seek(int64_t ms) {
    engine_.seekMs(ms);
}

void PlayerController::setVolume(float volume) {
    engine_.setVolume(volume);
}

void PlayerController::setScheduledStartEpochMs(int64_t epochMs) {
    engine_.setScheduledStartEpochMs(epochMs);
}

void PlayerController::setShuffle(bool enabled) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (shuffle_ == enabled) return;
    shuffle_ = enabled;
    if (enabled) {
        shuffleTailLocked();
        return;
    }
    if (preShuffleQueue_.empty()) return;
    std::string currentId = index_ < queue_.size() ? queue_[index_].id : std::string{};
    const size_t previousIndex = index_;
    queue_ = preShuffleQueue_;
    loopStart_ = preShuffleLoopStart_;
    preShuffleQueue_.clear();
    preShuffleLoopStart_ = 0;
    index_ = previousIndex < queue_.size() ? previousIndex : 0;
    for (size_t i = 0; i < queue_.size(); ++i) {
        if (queue_[i].id != currentId) continue;
        index_ = i;
        break;
    }
}

void PlayerController::setRepeat(const std::string& mode) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (mode == "off" || mode == "all" || mode == "one") repeat_ = mode;
}

void PlayerController::wait() {
    engine_.wait();
}

void PlayerController::setLiked(const std::string& id, bool liked) {
    store_.setLiked(id, liked);
}

bool PlayerController::isLiked(const std::string& id) const {
    return store_.isLiked(id);
}

std::vector<Track> PlayerController::liked() const {
    return store_.liked();
}

std::vector<Track> PlayerController::playHistory() const {
    std::vector<Track> result;
    for (const auto& entry : store_.history()) {
        if (auto track = store_.track(entry.trackId)) result.push_back(*track);
    }
    return result;
}

std::unordered_map<std::string, int> PlayerController::playCounts() const {
    return store_.playCounts();
}

std::vector<std::string> PlayerController::searchHistory() const {
    return store_.searchHistory();
}

void PlayerController::recordSearch(const std::string& query) {
    store_.recordSearch(query);
}

void PlayerController::rememberTrack(const Track& track) {
    store_.remember(track);
}

void PlayerController::rememberTracks(const std::vector<Track>& tracks) {
    store_.remember(tracks);
}

void PlayerController::removeSearchHistory(const std::string& query) {
    store_.removeSearchHistory(query);
}

void PlayerController::clearSearchHistory() {
    store_.clearSearchHistory();
}

void PlayerController::removePlayHistory(const std::string& trackId) {
    store_.removePlayHistory(trackId);
}

void PlayerController::clearPlayHistory() {
    store_.clearPlayHistory();
}

std::vector<Playlist> PlayerController::playlists() const {
    return store_.playlists();
}

Playlist PlayerController::createPlaylist(const std::string& name) {
    return store_.createPlaylist(name);
}

Playlist PlayerController::importPlaylistFromUrl(const std::string& url) {
    Http http;
    Visitor visitor(paths_, http);
    InnerTube tube(http, visitor);
    const ImportedPlaylist imported = tube.importPlaylist(url);
    store_.remember(imported.tracks);
    std::vector<std::string> ids;
    ids.reserve(imported.tracks.size());
    for (const auto& t : imported.tracks) {
        ids.push_back(t.id);
    }
    return store_.createPlaylist(imported.title, ids);
}

Track PlayerController::resolveSongFromUrl(const std::string& url) {
    const auto videoId = extractVideoId(url);
    if (!videoId) throw std::runtime_error("That doesn't look like a YouTube song link.");

    if (auto known = store_.track(trackIdForVideo(*videoId))) return *known;

    Track track;
    try {
        Http http;
        Visitor visitor(paths_, http);
        InnerTube tube(http, visitor);
        track = tube.resolveVideo(*videoId);
    } catch (const std::exception&) {
        // Metadata lookup failed; fall back to a minimal track so the song can
        // still be displayed and played (stream resolution happens at play time).
        track.source = TrackSource::YouTube;
        track.id = trackIdForVideo(*videoId);
        track.videoId = *videoId;
        track.title = *videoId;
        track.artist = "YouTube";
        track.durationText = prettyDuration(0);
    }
    store_.remember(track);
    return track;
}

void PlayerController::addToPlaylist(const std::string& playlistId, const std::string& trackId) {
    store_.addToPlaylist(playlistId, trackId);
}

void PlayerController::removeFromPlaylist(const std::string& playlistId, const std::string& trackId) {
    store_.removeFromPlaylist(playlistId, trackId);
}

void PlayerController::deletePlaylist(const std::string& playlistId) {
    store_.deletePlaylist(playlistId);
}

std::vector<DownloadedSong> PlayerController::downloads() const {
    return store_.downloads();
}

bool PlayerController::isDownloaded(const std::string& id) const {
    return store_.download(id).has_value();
}

std::string PlayerController::download(const std::string& id, std::function<void(float)> onProgress) {
    const auto resolved = resolveTrack(id);
    if (!resolved) throw std::runtime_error("No track found for: " + id);
    if (resolved->source == TrackSource::Local) {
        if (onProgress) onProgress(1.0f);
        return resolved->location;
    }

    const auto existing = store_.download(resolved->id);
    if (existing) {
        if (onProgress) onProgress(1.0f);
        return existing->path;
    }

    Http http;
    Visitor visitor(paths_, http);
    StreamExtractor extractor(http, visitor);
    const auto stream = extractor.resolve(resolved->videoId, {});
    const auto directory = paths_.musicDir();
    std::filesystem::create_directories(directory);
    const auto destination = directory / downloadFileName(*resolved);
    const auto temporary = destination.string() + ".part";
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output.good()) throw std::runtime_error("Could not create download file");

    const std::vector<std::pair<std::string, std::string>> headers = {
        {"Origin", "https://www.youtube.com"},
        {"Referer", "https://www.youtube.com/"},
        {"Accept", "*/*"},
    };
    int64_t offset = 0;
    int64_t totalBytes = -1;
    int lastPercent = -1;
    while (true) {
        const auto result = http.range(stream.url, offset, kDownloadChunk, headers, stream.userAgent);
        if (result.status < 200 || result.status >= 300 || result.body.empty()) {
            output.close();
            std::filesystem::remove(temporary);
            throw std::runtime_error("Download failed with HTTP " + std::to_string(result.status));
        }
        output.write(result.body.data(), static_cast<std::streamsize>(result.body.size()));
        if (result.total > 0) totalBytes = result.total;
        offset += static_cast<int64_t>(result.body.size());
        if (onProgress) {
            float frac = 0.0f;
            if (totalBytes > 0) {
                frac = std::clamp(static_cast<float>(offset) / static_cast<float>(totalBytes), 0.0f, 1.0f);
            } else {
                frac = std::min(0.95f, static_cast<float>(offset) / static_cast<float>(kDownloadChunk * 6));
            }
            const int pct = static_cast<int>(frac * 100.0f);
            if (pct != lastPercent) {
                lastPercent = pct;
                onProgress(frac);
            }
        }
        if (totalBytes > 0 && offset >= totalBytes) break;
        if (result.body.size() < kDownloadChunk) break;
    }
    output.close();
    std::filesystem::rename(temporary, destination);

    DownloadedSong song{resolved->id, destination.string(), resolved->title, resolved->artist, resolved->durationMs};
    store_.addDownload(song);
    store_.remember(*resolved);

    // Best-effort offline lyrics caching (ported from Resona MusicRepositoryImpl.downloadSong)
    try {
        InnerTube tube(http, visitor);
        const auto lyrics = tube.fetchLyrics(resolved->videoId, resolved->title, resolved->artist);
        if (!lyrics.plain.empty() || !lyrics.synced.empty()) {
            store_.cacheLyrics(resolved->id, lyrics.plain, lyrics.synced);
        }
    } catch (...) {
    }

    // Re-index just the downloaded file so the /MUSIC list stays up to date
    // without rescanning the whole music directory on every download.
    // LocalScanner::scan() merges the new file into the existing index and
    // keeps every other still-existing track.
    try {
        scanner_.scan({destination});
    } catch (...) {
    }

    if (onProgress) onProgress(1.0f);
    return song.path;
}

void PlayerController::removeDownload(const std::string& id) {
    const auto song = store_.download(id);
    if (song) {
        std::error_code ec;
        std::filesystem::remove(song->path, ec);
    }
    store_.removeDownload(id);
}

CachedLyrics PlayerController::getLyrics(const Track& track) {
    if (track.id.empty()) return {};
    if (track.source == TrackSource::Local && !track.location.empty()) {
        if (auto local = loadLocalLyrics(track.location)) {
            if (!local->synced.empty() || !local->plain.empty()) {
                store_.cacheLyrics(track.id, local->plain, local->synced);
                return *local;
            }
        }
    }
    if (auto cached = store_.cachedLyrics(track.id)) {
        if (!cached->synced.empty() || !cached->plain.empty()) {
            return *cached;
        }
    }
    Http http;
    Visitor visitor(paths_, http);
    InnerTube tube(http, visitor);
    CachedLyrics fetched = tube.fetchLyrics(track.videoId, track.title, track.artist);
    if (!fetched.plain.empty() || !fetched.synced.empty()) {
        store_.cacheLyrics(track.id, fetched.plain, fetched.synced);
    }
    return fetched;
}

HomeFeed PlayerController::getHomeFeed() {
    std::string recommendedQuery;
    std::string fallbackArtist;
    std::string trendingQuery;
    std::string newQuery;

    {
        std::lock_guard<std::mutex> lock(feedMutex_);
        // Mirror Resona MusicRepositoryImpl.recommendedQueryFor(playHistory)
        std::unordered_map<std::string, int> artistCounts;
        for (const auto& entry : store_.history()) {
            auto t = store_.track(entry.trackId);
            if (!t || t->artist.empty() || t->artist == "Unknown Artist") continue;
            artistCounts[t->artist] += std::max(1, entry.count);
        }
        std::vector<std::pair<std::string, int>> ranked(artistCounts.begin(), artistCounts.end());
        std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        std::vector<std::string> recPool;
        for (size_t i = 0; i < std::min<size_t>(3, ranked.size()); ++i) {
            recPool.push_back(ranked[i].first + " radio");
        }
        if (recPool.empty()) {
            recPool = kRecommendedFallbackQueries;
        }
        recommendedQuery = pickQuery(recPool, lastRecommendedQuery_, rng_);
        lastRecommendedQuery_ = recommendedQuery;
        const std::string suffix = " radio";
        if (recommendedQuery.size() > suffix.size() &&
            recommendedQuery.compare(recommendedQuery.size() - suffix.size(), suffix.size(), suffix) == 0) {
            fallbackArtist = recommendedQuery.substr(0, recommendedQuery.size() - suffix.size());
        }

        trendingQuery = pickQuery(kTrendingQueries, lastTrendingQuery_, rng_);
        lastTrendingQuery_ = trendingQuery;

        newQuery = pickQuery(kNewQueries, lastNewQuery_, rng_);
        lastNewQuery_ = newQuery;
    }

    auto fetchSection = [this](const std::string& title, const std::string& query, const std::string& artistHint) {
        return std::async(std::launch::async, [this, title, query, artistHint]() {
            BrowseSection section;
            section.title = title;
            try {
                Http http;
                Visitor visitor(paths_, http);
                InnerTube tube(http, visitor);
                auto page = tube.searchSongsPage(query);
                for (auto& song : page.songs) {
                    if (!artistHint.empty() && (song.artist.empty() || song.artist == "Unknown Artist")) {
                        song.artist = artistHint;
                    }
                }
                if (!page.songs.empty()) {
                    store_.remember(page.songs);
                }
                section.songs = std::move(page.songs);
            } catch (...) {
            }
            return section;
        });
    };

    auto fRec = fetchSection("Recommended For You", recommendedQuery, fallbackArtist);
    auto fTrend = fetchSection("Trending Now", trendingQuery, "");
    auto fNew = fetchSection("New For You", newQuery, "");

    HomeFeed feed;
    BrowseSection rec = fRec.get();
    BrowseSection trend = fTrend.get();
    BrowseSection news = fNew.get();

    if (!rec.songs.empty()) feed.sections.push_back(rec);
    if (!trend.songs.empty()) feed.sections.push_back(trend);
    if (!news.songs.empty()) feed.sections.push_back(news);

    // Build 6 curated cards for the 4x6 Metro Feed Mosaic with varied tags:
    // Slot 0 (4x2 hero): QUICK PICK
    // Slot 1 (2x2): TRENDING
    // Slot 2 (2x2): NEW RELEASE
    // Slot 3 (1x1): QUICK PICK
    // Slot 4 (1x1): TRENDING
    // Slot 5 (2x1): NEW RELEASE
    std::set<std::string> seenIds;
    auto pushFrom = [&](const std::vector<Track>& src, const std::string& tag, size_t maxCount) {
        size_t added = 0;
        for (const auto& t : src) {
            if (added >= maxCount || feed.curated.size() >= 6) break;
            if (t.id.empty() || !seenIds.insert(t.id).second) continue;
            feed.curated.push_back({t, tag});
            ++added;
        }
    };

    pushFrom(rec.songs, "QUICK PICK", 1);
    pushFrom(trend.songs, "TRENDING", 1);
    pushFrom(news.songs, "NEW RELEASE", 1);
    pushFrom(rec.songs, "QUICK PICK", 1);
    pushFrom(trend.songs, "TRENDING", 1);
    pushFrom(news.songs, "NEW RELEASE", 1);

    // Fill any remaining slots if a section returned fewer tracks or offline
    if (feed.curated.size() < 6) pushFrom(rec.songs, "QUICK PICK", 6);
    if (feed.curated.size() < 6) pushFrom(trend.songs, "TRENDING", 6);
    if (feed.curated.size() < 6) pushFrom(news.songs, "NEW RELEASE", 6);
    if (feed.curated.size() < 6) {
        auto offline = localTracks();
        auto cat = catalog();
        offline.insert(offline.end(), cat.begin(), cat.end());
        std::shuffle(offline.begin(), offline.end(), rng_);
        const char* tags[] = {"QUICK PICK", "TRENDING", "NEW RELEASE"};
        for (const auto& t : offline) {
            if (feed.curated.size() >= 6) break;
            if (t.id.empty() || !seenIds.insert(t.id).second) continue;
            feed.curated.push_back({t, tags[feed.curated.size() % 3]});
        }
    }

    return feed;
}

std::optional<Track> PlayerController::track(const std::string& id) const {
    return store_.track(id);
}

std::vector<Track> PlayerController::catalog() const {
    return store_.catalog();
}

PlayerSnapshot PlayerController::status() const {
    PlayerSnapshot snapshot = engine_.snapshot();
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        snapshot.queue = queue_;
        snapshot.queueIndex = index_;
        snapshot.shuffle = shuffle_;
        snapshot.repeat = repeat_;
        if (snapshot.error.empty()) snapshot.error = lastError_;
        if (!pending_.id.empty()) {
            snapshot.current = pending_;
            snapshot.hasCurrent = true;
            snapshot.playing = false;
            snapshot.paused = false;
            snapshot.buffering = true;
            snapshot.positionMs = 0;
            snapshot.durationMs = pending_.durationMs;
        }
    }
    return snapshot;
}

StreamSource PlayerController::resolveStream(const Track& track, const std::set<std::string>& excluded) {
    const auto now = std::chrono::steady_clock::now();
    constexpr auto kCacheTtl = std::chrono::minutes(10);
    if (excluded.empty() && !track.videoId.empty()) {
        std::lock_guard<std::mutex> lock(streamCacheMutex_);
        const auto it = streamCache_.find(track.videoId);
        if (it != streamCache_.end() && now - it->second.fetched < kCacheTtl) return it->second.stream;
    }
    auto stream = extractor_.resolve(track.videoId, excluded);
    if (!track.videoId.empty()) {
        std::lock_guard<std::mutex> lock(streamCacheMutex_);
        streamCache_[track.videoId] = {stream, now};
        if (streamCache_.size() > 48) {
            auto oldest = streamCache_.begin();
            for (auto it = streamCache_.begin(); it != streamCache_.end(); ++it) {
                if (it->second.fetched < oldest->second.fetched) oldest = it;
            }
            streamCache_.erase(oldest);
        }
    }
    return stream;
}

void PlayerController::prefetchNextStream() {
    Track next;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (queue_.empty()) return;
        size_t nextIndex = index_ + 1;
        if (nextIndex >= queue_.size()) {
            if (repeat_ != "all") return;
            nextIndex = loopStart_ < queue_.size() ? loopStart_ : 0;
        }
        if (nextIndex == index_) return;
        next = queue_[nextIndex];
    }
    if (next.source != TrackSource::YouTube || next.videoId.empty() || store_.download(next.id)) return;
    {
        std::lock_guard<std::mutex> lock(streamCacheMutex_);
        const auto it = streamCache_.find(next.videoId);
        if (it != streamCache_.end() &&
            std::chrono::steady_clock::now() - it->second.fetched < std::chrono::minutes(10)) {
            return;
        }
    }
    std::thread([this, next] {
        try {
            resolveStream(next, {});
        } catch (...) {
        }
    }).detach();
}

void PlayerController::startCurrent() {
    Track track;
    std::set<std::string> excluded;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (queue_.empty()) return;
        if (index_ >= queue_.size()) index_ = 0;
        track = queue_[index_];
        current_ = track;
        pending_ = track;
        excluded = excludedClients_;
        currentStream_ = {};
    }
    const size_t generation = ++playGeneration_;

    schedule([this, track, excluded, generation] {
        // Always clear this track's pending marker (id-matched) so a superseded
        // or failed play attempt can never strand the UI in the buffering state
        // (which would make togglePause() a permanent no-op). A newer
        // startCurrent() overwrites pending_ with its own track first, so the
        // id match protects against clearing the wrong track's marker.
        auto clearPending = [this, &track] {
            std::lock_guard<std::mutex> lock(stateMutex_);
            if (pending_.id == track.id) pending_ = {};
        };
        auto stale = [this, generation] {
            return generation != playGeneration_.load(std::memory_order_relaxed);
        };
        auto finish = [this, &clearPending, &stale] {
            clearPending();
            if (stale()) return;
            prefetchNextStream();
        };

        if (track.source != TrackSource::YouTube) {
            try {
                engine_.play(track);
            } catch (const std::exception& error) {
                clearPending();
                if (!stale()) {
                    {
                        std::lock_guard<std::mutex> lock(stateMutex_);
                        lastError_ = error.what();
                    }
                    engine_.reportError(error.what());
                }
                return;
            }
            finish();
            store_.remember(track);
            store_.recordPlay(track);
            return;
        }

        if (const auto downloaded = store_.download(track.id)) {
            Track local = track;
            local.source = TrackSource::Local;
            local.location = downloaded->path;
            try {
                engine_.play(local);
            } catch (const std::exception& error) {
                clearPending();
                if (!stale()) {
                    {
                        std::lock_guard<std::mutex> lock(stateMutex_);
                        lastError_ = error.what();
                    }
                    engine_.reportError(error.what());
                }
                return;
            }
            finish();
            store_.remember(track);
            store_.recordPlay(track);
            return;
        }

        if (stale()) {
            clearPending();
            return;
        }
        store_.remember(track);
        try {
            const auto stream = resolveStream(track, excluded);
            if (stale()) {
                clearPending();
                return;
            }
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                currentStream_ = stream;
            }
            engine_.play(track, stream);
            finish();
            store_.recordPlay(track);
        } catch (const std::exception& error) {
            clearPending();
            if (stale()) return;
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                lastError_ = error.what();
            }
            engine_.reportError(error.what());
        }
    });
}

void PlayerController::handleEnd() {
    schedule([this] {
        PlayerSnapshot snapshot = status();
        if (snapshot.repeat == "one") {
            startCurrent();
            return;
        }
        next();
    });
}

void PlayerController::handleError(const std::string& message) {
    Track current;
    StreamSource stream;
    int attempts = 0;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        current = current_;
        stream = currentStream_;
        attempts = retries_;
        lastError_ = message;
    }
    if (current.source != TrackSource::YouTube || stream.clientName.empty() || attempts >= 4) return;
    if (retryScheduled_.exchange(true)) return;
    schedule([this, stream] {
        // The retry flag must be released on every path out of this task. A
        // refreshVisitor() exception previously stranded it set, permanently
        // disabling the YouTube error-retry mechanism for the session.
        try {
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                excludedClients_.insert(stream.clientName);
                ++retries_;
            }
            extractor_.refreshVisitor();
        } catch (...) {
            // The retry still proceeds below; only the visitor refresh failed.
        }
        retryScheduled_.store(false, std::memory_order_release);
        try {
            startCurrent();
        } catch (...) {
            // Swallowed: the engine error callback drives any further retries.
        }
    });
}

std::optional<Track> PlayerController::resolveTrack(const std::string& reference) {
    if (auto known = store_.track(reference)) return known;
    for (const auto& local : scanner_.cached()) {
        if (local.id == reference) return local;
    }
    if (auto saved = store_.download(reference)) {
        Track track;
        track.source = TrackSource::Local;
        track.id = saved->id;
        track.title = saved->title;
        track.artist = saved->artist;
        track.durationMs = saved->durationMs;
        track.durationText = prettyDuration(saved->durationMs);
        track.location = saved->path;
        return track;
    }

    std::error_code ec;
    if (std::filesystem::exists(reference, ec)) {
        const auto tracks = scanner_.scan({std::filesystem::path(reference)});
        if (!tracks.empty()) return tracks.front();
    }

    if (const auto videoId = extractVideoId(reference)) {
        Track track;
        track.source = TrackSource::YouTube;
        track.id = trackIdForVideo(*videoId);
        track.videoId = *videoId;
        track.title = *videoId;
        track.artist = "YouTube";
        return track;
    }

    const auto results = search(reference);
    if (!results.empty()) return results.front();
    return std::nullopt;
}

}  // namespace resona
