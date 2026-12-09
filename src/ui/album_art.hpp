#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <list>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "domain/models.hpp"
#include "storage/paths.hpp"

struct SDL_Renderer;
struct SDL_Texture;

namespace resona::ui {

struct AlbumArtResult {
    std::string id;
    std::vector<unsigned char> rgba;
    int width = 0;
    int height = 0;
};

class AlbumArtCache {
public:
    explicit AlbumArtCache(Paths paths);
    ~AlbumArtCache();

    void request(const Track& track);
    void poll(SDL_Renderer* renderer);
    SDL_Texture* get(const Track& track);
    SDL_Texture* texture(const std::string& id) const;

private:
    struct CacheEntry {
        std::string id;
        SDL_Texture* texture = nullptr;
    };

    Paths paths_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Track> pending_;
    std::unordered_set<std::string> queuedOrDone_;
    std::deque<AlbumArtResult> ready_;
    std::atomic<bool> stop_{false};
    std::vector<std::thread> workers_;

    std::list<CacheEntry> lru_;
    std::unordered_map<std::string, std::list<CacheEntry>::iterator> map_;
    static constexpr size_t kMaxTextures = 96;

    void workerLoop();
    void insertTexture(const std::string& id, SDL_Texture* tex);
};

}  // namespace resona::ui
