#include "ui/album_art.hpp"

#include <SDL.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

#include "network/http.hpp"
#include "ui/art_decode.hpp"
#include "youtube/innertube.hpp"

namespace resona::ui {

namespace {

bool readFile(const std::filesystem::path& path, std::vector<unsigned char>& bytes) {
    std::ifstream input(path, std::ios::binary);
    if (!input.good()) return false;
    bytes.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    return !bytes.empty();
}

void writeFile(const std::filesystem::path& path, const std::vector<unsigned char>& bytes) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const auto temp = path.string() + ".tmp";
    std::ofstream output(temp, std::ios::binary | std::ios::trunc);
    if (!output.good()) return;
    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    output.close();
    std::filesystem::rename(temp, path, ec);
}

bool isHttpUrl(const std::string& url) {
    return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
}

AlbumArtResult loadArt(const Paths& paths, const Track& track) {
    AlbumArtResult result;
    result.id = track.id;

    std::vector<unsigned char> bytes;
    const auto destination = paths.artPath(track.id);
    bool fromCache = readFile(destination, bytes);
    if (!fromCache && !track.videoId.empty()) {
        fromCache = readFile(paths.artPath(trackIdForVideo(track.videoId)), bytes);
    }

    const std::string originalUrl = isHttpUrl(track.thumbnailUrl) ? track.thumbnailUrl
                                    : (isHttpUrl(track.location) ? track.location : std::string{});
    const std::string url = upscaleThumbnailUrl(originalUrl);
    const auto hiResMarker = destination.string() + ".hi";

    if (bytes.empty() && !url.empty()) {
        Http http;
        const auto response = http.get(url);
        if (response.status >= 200 && response.status < 300 && !response.body.empty()) {
            bytes.assign(response.body.begin(), response.body.end());
            writeFile(destination, bytes);
            if (url != originalUrl) {
                std::ofstream(hiResMarker, std::ios::binary).close();
            }
        }
    }
    if (bytes.empty()) return result;

    auto decoded = decodeImage(bytes, 320);
    if (fromCache && url != originalUrl && !std::filesystem::exists(hiResMarker) &&
        std::max(decoded.width, decoded.height) < 320 && !url.empty()) {
        Http http;
        const auto response = http.get(url);
        if (response.status >= 200 && response.status < 300 && !response.body.empty()) {
            bytes.assign(response.body.begin(), response.body.end());
            writeFile(destination, bytes);
            std::ofstream(hiResMarker, std::ios::binary).close();
            decoded = decodeImage(bytes, 320);
        }
    }

    result.width = decoded.width;
    result.height = decoded.height;
    result.rgba = std::move(decoded.rgba);
    return result;
}

}  // namespace

AlbumArtCache::AlbumArtCache(Paths paths) : paths_(std::move(paths)) {
    for (int i = 0; i < 3; ++i) {
        workers_.emplace_back([this] { workerLoop(); });
    }
}

AlbumArtCache::~AlbumArtCache() {
    stop_.store(true);
    cv_.notify_all();
    for (auto& w : workers_) {
        if (w.joinable()) w.join();
    }
    for (auto& entry : lru_) {
        if (entry.texture) SDL_DestroyTexture(entry.texture);
    }
    lru_.clear();
    map_.clear();
}

void AlbumArtCache::workerLoop() {
    while (true) {
        Track nextTrack;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stop_.load() || !pending_.empty(); });
            if (stop_.load()) return;
            nextTrack = std::move(pending_.front());
            pending_.pop_front();
        }
        auto result = loadArt(paths_, nextTrack);
        if (!result.rgba.empty() && result.width > 0 && result.height > 0) {
            std::lock_guard<std::mutex> lock(mutex_);
            ready_.push_back(std::move(result));
        }
    }
}

void AlbumArtCache::request(const Track& track) {
    if (track.id.empty()) return;
    if (map_.find(track.id) != map_.end()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!queuedOrDone_.insert(track.id).second) return;
    pending_.push_back(track);
    cv_.notify_one();
}

void AlbumArtCache::insertTexture(const std::string& id, SDL_Texture* tex) {
    auto it = map_.find(id);
    if (it != map_.end()) {
        if (it->second->texture) SDL_DestroyTexture(it->second->texture);
        it->second->texture = tex;
        lru_.splice(lru_.begin(), lru_, it->second);
        return;
    }
    if (lru_.size() >= kMaxTextures) {
        auto last = lru_.back();
        if (last.texture) SDL_DestroyTexture(last.texture);
        map_.erase(last.id);
        lru_.pop_back();
    }
    lru_.push_front({id, tex});
    map_[id] = lru_.begin();
}

void AlbumArtCache::poll(SDL_Renderer* renderer) {
    if (!renderer) return;
    std::deque<AlbumArtResult> items;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        items.swap(ready_);
    }
    constexpr size_t kMaxUploadsPerPoll = 4;
    const size_t count = std::min(kMaxUploadsPerPoll, items.size());
    for (size_t i = 0; i < count; ++i) {
        const auto& result = items[i];
        SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                             result.width, result.height);
        if (!tex) continue;
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        if (SDL_UpdateTexture(tex, nullptr, result.rgba.data(), result.width * 4) == 0) {
            insertTexture(result.id, tex);
        } else {
            SDL_DestroyTexture(tex);
        }
    }
    if (items.size() > count) {
        std::lock_guard<std::mutex> lock(mutex_);
        ready_.insert(ready_.begin(), std::make_move_iterator(items.begin() + count),
                      std::make_move_iterator(items.end()));
    }
}

SDL_Texture* AlbumArtCache::get(const Track& track) {
    if (track.id.empty()) return nullptr;
    auto it = map_.find(track.id);
    if (it != map_.end()) {
        lru_.splice(lru_.begin(), lru_, it->second);
        return it->second->texture;
    }
    request(track);
    return nullptr;
}

SDL_Texture* AlbumArtCache::texture(const std::string& id) const {
    auto it = map_.find(id);
    if (it == map_.end()) return nullptr;
    return it->second->texture;
}

}  // namespace resona::ui
