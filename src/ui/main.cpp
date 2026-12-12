#include <SDL.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <future>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "domain/models.hpp"
#include "i18n/i18n.hpp"
#include "player/player_controller.hpp"
#include "search/search_service.hpp"
#include "storage/paths.hpp"
#include "tray/SystemTray.hpp"
#include "ui/album_art.hpp"
#include "ui/metro_draw.hpp"
#include "ui/metro_font.hpp"
#include "ui/metro_screens.hpp"
#include "ui/metro_state.hpp"
#include "ui/metro_svg.hpp"
#include "ui/metro_theme.hpp"
#include "ui/window_position.hpp"

namespace {

using namespace resona::ui::metro;

bool pointInRect(int x, int y, const SDL_Rect& r) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

std::string sanitizePaste(const char* text) {
    if (!text) return {};
    std::string out;
    for (const char* p = text; *p != '\0'; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c < 0x20) continue;  // single-line fields: drop CR/LF/tab and other controls
        out.push_back(*p);
    }
    return out;
}

const HitTarget* hitTestTop(const std::vector<HitTarget>& hits, int x, int y) {
    for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
        if (pointInRect(x, y, it->rect)) return &(*it);
    }
    return nullptr;
}

const HitTarget* hitTestTopLongPress(const std::vector<HitTarget>& hits, int x, int y) {
    for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
        if (it->onLongPress && pointInRect(x, y, it->rect)) return &(*it);
    }
    return nullptr;
}

const ScrollZone* findScrollZone(const std::vector<ScrollZone>& zones, int x, int y) {
    for (auto it = zones.rbegin(); it != zones.rend(); ++it) {
        if (pointInRect(x, y, it->rect)) return &(*it);
    }
    return nullptr;
}

void computeInitialWindowSize(int display, int& outW, int& outH) {
    SDL_Rect usable{0, 0, 1280, 900};
    if (SDL_GetDisplayUsableBounds(display, &usable) == 0 && usable.h > 200) {
        const int maxH = usable.h - 48;
        if (maxH < kCanvasHeight) {
            outH = maxH;
            outW = std::max(280, outH * kCanvasWidth / kCanvasHeight);
            return;
        }
    }
    outW = kCanvasWidth;
    outH = kCanvasHeight;
}

void placeMiniWindow(SDL_Window* window) {
    constexpr int kMargin = 24;
    const int display = SDL_GetWindowDisplayIndex(window);
    SDL_Rect usable{};
    if (display < 0 || SDL_GetDisplayUsableBounds(display, &usable) != 0) {
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        return;
    }
    SDL_SetWindowPosition(window,
                          std::max(usable.x, usable.x + usable.w - kMiniWidth - kMargin),
                          std::max(usable.y, usable.y + usable.h - kMiniHeight - kMargin));
}

void placeFullWindow(SDL_Window* window, int w, int h, const std::string& align) {
    if (align != "left" && align != "right") {
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        return;
    }
    const int display = SDL_GetWindowDisplayIndex(window);
    SDL_Rect usable{};
    if (display < 0 || SDL_GetDisplayUsableBounds(display, &usable) != 0) {
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        return;
    }
    constexpr int kGap = 24;
    const int centerX = usable.x + usable.w / 2;
    const int targetY = std::max(usable.y, usable.y + (usable.h - h) / 2);
    const int targetX = (align == "left")
                            ? std::max(usable.x, centerX - w - kGap / 2)
                            : std::min(usable.x + usable.w - w, centerX + kGap / 2);
    SDL_SetWindowPosition(window, targetX, targetY);
}

// SDL rejects non-positive size limits, so clearing min/max with (0, 0) is a
// no-op. Drop the minimum first (always valid), then set max, then min again;
// SDL only shrinks to a new max but grows to a new min, so this order works
// for both growing (mini -> full) and shrinking (full -> mini).
void applyFixedWindowSize(SDL_Window* window, int w, int h) {
    SDL_SetWindowMinimumSize(window, 1, 1);
    SDL_SetWindowMaximumSize(window, w, h);
    SDL_SetWindowMinimumSize(window, w, h);
    SDL_SetWindowSize(window, w, h);
}

void applyWindowIcon(SDL_Window* window) {
    std::vector<std::string> candidates;
    if (const char* custom = std::getenv("OMNITRIX_ICON")) candidates.emplace_back(custom);
    std::string base;
    if (char* raw = SDL_GetBasePath()) {
        base = raw;
        SDL_free(raw);
    }
    if (!base.empty()) {
        candidates.push_back(base + "assets/icons/app/omnitrix-player-256.png");
        candidates.push_back(base + "../share/icons/hicolor/256x256/apps/omnitrix-player.png");
        candidates.push_back(base + "../assets/icons/app/omnitrix-player-256.png");
    }
    candidates.push_back("assets/icons/app/omnitrix-player-256.png");

    static GdkPixbuf* pixbuf = nullptr;
    static SDL_Surface* surface = nullptr;
    for (const auto& path : candidates) {
        GError* error = nullptr;
        GdkPixbuf* pb = gdk_pixbuf_new_from_file(path.c_str(), &error);
        if (!pb) {
            if (error) g_error_free(error);
            continue;
        }
        const int w = gdk_pixbuf_get_width(pb);
        const int h = gdk_pixbuf_get_height(pb);
        const int n = gdk_pixbuf_get_n_channels(pb);
        const int stride = gdk_pixbuf_get_rowstride(pb);
        guchar* pixels = gdk_pixbuf_get_pixels(pb);
        surface = SDL_CreateRGBSurfaceFrom(pixels, w, h, n * 8, stride,
                                           0x000000FF, 0x0000FF00, 0x00FF0000,
                                           n == 4 ? 0xFF000000 : 0);
        if (!surface) {
            g_object_unref(pb);
            continue;
        }
        pixbuf = pb;
        (void)pixbuf;
        SDL_SetWindowIcon(window, surface);
        break;
    }
}

void printUsage() {
    std::cout << "metroplayer_ui [OPTIONS]\n"
               << "  --play <query|path|id|url>   Play a song on startup from 0:00\n"
               << "  --start-at <epoch_ms>        Synchronized start wall-clock timestamp (ms)\n"
               << "  --volume <0.0-2.0>           Initial playback volume\n"
               << "  --align <left|right|center>  Initial window horizontal alignment\n"
               << "  --view <name>                Initial view (start, feed, nowplaying, ...)\n"
               << "  --paused                     Start paused\n"
               << "  --sample                     Run with sample demo library\n"
               << "  --screenshot <path>          Capture startup screenshot to BMP\n"
               << "  --help                       Show this help\n";
}

void populateSampleData(MetroUiState& state) {
    auto makeSample = [](const std::string& id, const std::string& title, const std::string& artist,
                         const std::string& album, int64_t durMs, resona::TrackSource src) {
        resona::Track t;
        t.id = id;
        t.title = title;
        t.artist = artist;
        t.album = album;
        t.durationMs = durMs;
        t.durationText = resona::prettyDuration(durMs);
        t.source = src;
        return t;
    };

    std::vector<resona::Track> samples = {
        makeSample("t1", "Midnight Transit", "Kavinsky", "Outrun", 245000, resona::TrackSource::Local),
        makeSample("t2", "Midnight City", "M83", "Hurry Up, We're Dreaming", 243000, resona::TrackSource::YouTube),
        makeSample("t3", "Nightcall", "Kavinsky", "Nightcall EP", 258000, resona::TrackSource::Local),
        makeSample("t4", "Pacific Coast Highway", "Kavinsky", "Outrun", 312000, resona::TrackSource::Local),
        makeSample("t5", "After Midnight", "Blink-182", "Neighborhoods", 207000, resona::TrackSource::Local),
        makeSample("t6", "Sunset", "The Midnight", "Endless Summer", 281000, resona::TrackSource::YouTube),
        makeSample("t7", "Wayfarer", "Kavinsky", "Outrun", 274000, resona::TrackSource::Local),
        makeSample("t8", "Cosmic Drift", "Omnitrix Radio", "Alien Signal", 215000, resona::TrackSource::YouTube),
        makeSample("t9", "Turbo Killer", "Carpenter Brut", "Trilogy", 208000, resona::TrackSource::YouTube),
        makeSample("t10", "Days of Thunder", "The Midnight", "Days of Thunder", 292000, resona::TrackSource::YouTube),
    };

    state.localTracks = {samples[0], samples[2], samples[3], samples[4], samples[6]};
    state.catalogTracks = samples;
    state.likedTracks = {samples[0], samples[1], samples[2], samples[3], samples[4], samples[5]};
    state.historyTracks = {samples[0], samples[1], samples[2], samples[4], samples[3], samples[6], samples[5], samples[7]};
    state.playCounts = {{"t1", 42}, {"t2", 36}, {"t3", 29}, {"t4", 22}, {"t5", 15}, {"t6", 11}};
    state.searchHistory = {"Midnight", "Kavinsky", "Omnitrix", "Synthwave"};
    state.playlists = {};
    state.feed.curated = {
        {samples[0], "QUICK PICK"},
        {samples[1], "TRENDING"},
        {samples[5], "NEW RELEASE"},
        {samples[7], "QUICK PICK"},
        {samples[8], "TRENDING"},
        {samples[9], "NEW RELEASE"},
    };
    state.status.hasCurrent = true;
    state.status.current = samples[0];
    state.status.queue = {samples[0], samples[3], samples[1], samples[2], samples[5], samples[7]};
    state.status.queueIndex = 0;
    state.status.durationMs = 245000;
    state.status.positionMs = 102000;
    state.status.playing = true;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        std::string screenshotPath;
        bool useSample = false;
        std::string startView;
        bool startPaused = false;
        std::string startPlay;
        int64_t startAtEpochMs = 0;
        float startVolume = -1.0f;
        std::string windowAlign;

        auto matchValueFlag = [&](int& idx, const char* name, std::string& out) -> bool {
            const std::string arg = argv[idx];
            const std::string prefix = std::string(name) + "=";
            if (arg == name && idx + 1 < argc) {
                out = argv[++idx];
                return true;
            }
            if (arg.rfind(prefix, 0) == 0) {
                out = arg.substr(prefix.size());
                return true;
            }
            return false;
        };

        for (int i = 1; i < argc; ++i) {
            std::string val;
            if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
                printUsage();
                return 0;
            } else if (matchValueFlag(i, "--screenshot", val)) {
                screenshotPath = val;
            } else if (std::strcmp(argv[i], "--sample") == 0) {
                useSample = true;
            } else if (matchValueFlag(i, "--view", val)) {
                startView = val;
            } else if (std::strcmp(argv[i], "--paused") == 0) {
                startPaused = true;
            } else if (matchValueFlag(i, "--play", val)) {
                startPlay = val;
            } else if (matchValueFlag(i, "--start-at", val)) {
                try {
                    startAtEpochMs = std::stoll(val);
                } catch (...) {
                    startAtEpochMs = 0;
                }
            } else if (matchValueFlag(i, "--volume", val)) {
                try {
                    startVolume = std::clamp(std::stof(val), 0.0f, 2.0f);
                } catch (...) {
                    startVolume = -1.0f;
                }
            } else if (matchValueFlag(i, "--align", val)) {
                windowAlign = val;
            }
        }
        if (!startPlay.empty()) {
            useSample = false;
        }

        resona::i18n::setLanguage("en");

        resona::ui::initX11Threads();
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        SDL_SetHint("SDL_APP_NAME", "Omnitrix Player");
        SDL_SetHint("SDL_APP_ID", "omnitrix-player");
        SDL_SetHint("SDL_VIDEO_X11_WMCLASS", "omnitrix-player");
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
            std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
            return 1;
        }

        int initW = kCanvasWidth;
        int initH = kCanvasHeight;

        SDL_Window* window = SDL_CreateWindow("Omnitrix Player",
                                              SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                              initW, initH, SDL_WINDOW_SHOWN);
        if (!window) {
            std::cerr << "CreateWindow failed: " << SDL_GetError() << "\n";
            SDL_Quit();
            return 1;
        }
        int display = SDL_GetWindowDisplayIndex(window);
        if (display < 0) display = 0;
        computeInitialWindowSize(display, initW, initH);
        SDL_SetWindowSize(window, initW, initH);
        SDL_SetWindowMinimumSize(window, initW, initH);
        SDL_SetWindowMaximumSize(window, initW, initH);
        applyWindowIcon(window);
        placeFullWindow(window, initW, initH, windowAlign);

        SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!renderer) {
            renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
        }
        if (!renderer) {
            std::cerr << "CreateRenderer failed: " << SDL_GetError() << "\n";
            SDL_DestroyWindow(window);
            SDL_Quit();
            return 1;
        }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

        MetroFonts fonts;
        if (!fonts.load(renderer)) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Lumia Metro Player",
                                     "Failed to load Open Sans / system fonts", window);
            SDL_DestroyRenderer(renderer);
            SDL_DestroyWindow(window);
            SDL_Quit();
            return 1;
        }
        MetroSvgIcons svgIcons;
        svgIcons.load(renderer);

        resona::Paths paths;
        resona::PlayerController controller{paths};
        resona::ui::AlbumArtCache artCache{paths};
        resona::search::SearchService searchService{controller.searchHistory()};
        searchService.onRecordSearch = [&controller](const std::string& q) { controller.recordSearch(q); };
        searchService.onRemember = [&controller](const std::vector<resona::Track>& tracks) {
            controller.rememberTracks(tracks);
        };

        MetroUiState state;
        state.searchService = &searchService;
        state.startTicksMs = SDL_GetTicks();
        state.pageEnterMs = state.startTicksMs;
        std::array<int, 4> bigTiles{0, 1, 2, 3};
        std::array<int, 2> smallTiles{4, 5};
        std::mt19937 rng(static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::shuffle(bigTiles.begin(), bigTiles.end(), rng);
        std::shuffle(smallTiles.begin(), smallTiles.end(), rng);
        state.startTileOrder = {bigTiles[0], bigTiles[1], bigTiles[2], bigTiles[3],
                                smallTiles[0], smallTiles[1]};

        // Initial local scan & sync
        auto scanned = controller.localTracks();

        std::future<std::vector<resona::Track>> startPlayFuture;
        bool pendingStartPause = false;

        if (useSample) {
            state.demoMode = true;
            populateSampleData(state);
        } else {
            state.localTracks = std::move(scanned);
            state.catalogTracks = controller.catalog();
            state.likedTracks = controller.liked();
            state.historyTracks = controller.playHistory();
            state.playCounts = controller.playCounts();
            state.playlists = controller.playlists();
            state.downloads = controller.downloads();
            state.searchHistory = controller.searchHistory();
            state.setStatus(controller.status());
            state.lastLibraryRevision = controller.libraryRevision();
            state.lastLibrarySyncMs = SDL_GetTicks();
            if (state.localTracks.empty()) startLocalScan(controller, state);
            if (!startPlay.empty()) {
                if (startVolume >= 0.0f) {
                    controller.setVolume(startVolume);
                    state.status.volume = startVolume;
                }
                if (startAtEpochMs > 0) {
                    controller.setScheduledStartEpochMs(startAtEpochMs);
                }
                if (startView.empty()) {
                    state.currentPage = Page::NowPlaying;
                }
                pendingStartPause = startPaused;
                startPlayFuture = std::async(std::launch::async, [&controller, startPlay]() {
                    return controller.playQuery(startPlay);
                });
            } else if (screenshotPath.empty()) {
                // Load home feed asynchronously in background on startup
                startHomeFeedRefresh(controller, state, false);
            }
        }

        if (startPaused && startPlay.empty()) {
            state.status.playing = false;
        }
        if (!startView.empty()) {
            if (startView == "start") state.currentPage = Page::Start;
            else if (startView == "feed") state.currentPage = Page::Feed;
            else if (startView == "nowplaying") state.currentPage = Page::NowPlaying;
            else if (startView == "lyrics") {
                state.currentPage = Page::NowPlaying;
                state.setLyricsVisible(true);
                if (!state.status.current.id.empty()) ensureLyricsLoaded(controller, state, state.status.current);
            } else if (startView == "queue") {
                state.currentPage = Page::NowPlaying;
                state.queueOpen = true;
            } else if (startView == "search") state.currentPage = Page::Search;
            else if (startView == "playlists") state.currentPage = Page::Playlists;
            else if (startView == "playlistdetail") state.currentPage = Page::PlaylistDetail;
            else if (startView == "favourites") state.currentPage = Page::Favourites;
            else if (startView == "history") state.currentPage = Page::History;
            else if (startView == "local") state.currentPage = Page::Local;
            else if (startView == "mini") state.isMiniPlayer = true;
            else if (startView == "context") {
                state.currentPage = Page::Favourites;
                if (!state.likedTracks.empty()) {
                    openTrackContextBlade(state, state.likedTracks.front(), ContextMode::Favourites);
                }
            } else if (startView == "newplaylist") {
                state.currentPage = Page::Playlists;
                openNewPlaylistModal(state);
            } else if (startView == "importurl") {
                state.currentPage = Page::Playlists;
                openImportUrlModal(state);
            }
        }

        std::atomic<int> trayCommand{0};
        resona::tray::SystemTray tray([&trayCommand](resona::tray::Action action) {
            trayCommand.store(static_cast<int>(action) + 1, std::memory_order_relaxed);
        });

        SDL_Texture* tiltTarget = nullptr;
        bool running = true;
        int appliedWindowMode = -1;
        int fullModeW = initW;
        int fullModeH = initH;
        bool userInputActive = false;
        bool windowFocused = (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
        bool windowMinimized = (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0;
        bool hasRenderedOnce = false;
        Uint32 lastDemoTickMs = SDL_GetTicks();
        Uint32 nextFrameDueMs = 0;
        bool needsRender = true;

        while (running) {
            if (state.quitRequested) {
                running = false;
                break;
            }
            const Uint32 now = SDL_GetTicks();

            // Demo playback clock advance
            if (state.demoMode && state.status.playing && now - lastDemoTickMs >= 1000) {
                lastDemoTickMs = now;
                state.status.positionMs += 1000;
                if (state.status.durationMs > 0 && state.status.positionMs >= state.status.durationMs) {
                    state.status.positionMs = 0;
                }
                needsRender = true;
            }

            if (startPlayFuture.valid() &&
                startPlayFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                try {
                    (void)startPlayFuture.get();
                } catch (const std::exception& err) {
                    std::cerr << "Startup playback error: " << err.what() << "\n";
                }
                state.setStatus(controller.status());
                needsRender = true;
                if (screenshotPath.empty() && !state.feedLoading && state.feed.curated.empty()) {
                    startHomeFeedRefresh(controller, state, false);
                }
            }

            // Periodic status sync with PlayerController
            if (!state.demoMode && !state.hiddenToTray &&
                (state.lastSyncMs == 0 || now - state.lastSyncMs >= 200)) {
                state.lastSyncMs = now;
                const std::string prevId = state.status.current.id;
                const bool prevPlaying = state.status.playing;
                const bool prevBuffering = state.status.buffering;
                const int64_t prevPosition = state.status.positionMs;
                const size_t prevQueueSize = state.status.queue.size();
                const size_t prevQueueIndex = state.status.queueIndex;
                state.setStatus(controller.status());
                if (pendingStartPause && state.status.hasCurrent && state.status.playing) {
                    controller.pause();
                    controller.seek(0);
                    state.setStatus(controller.status());
                    pendingStartPause = false;
                }
                if (state.status.playing || state.status.playing != prevPlaying ||
                    state.status.current.id != prevId || state.status.buffering != prevBuffering ||
                    state.status.positionMs != prevPosition ||
                    state.status.queue.size() != prevQueueSize || state.status.queueIndex != prevQueueIndex) {
                    needsRender = true;
                }
                if (state.showLyrics && !state.status.current.id.empty() && state.status.current.id != prevId) {
                    ensureLyricsLoaded(controller, state, state.status.current);
                }
            }

            // Library sync: on mutation or as a slow fallback
            if (!state.demoMode && !state.hiddenToTray &&
                (controller.libraryRevision() != state.lastLibraryRevision ||
                 now - state.lastLibrarySyncMs >= 1000)) {
                state.lastLibrarySyncMs = now;
                const uint64_t revision = controller.libraryRevision();
                if (revision != state.lastLibraryRevision) {
                    state.lastLibraryRevision = revision;
                    needsRender = true;
                    auto local = controller.localTracks();
                    if (!local.empty()) state.localTracks = std::move(local);
                    state.catalogTracks = controller.catalog();
                    state.likedTracks = controller.liked();
                    state.historyTracks = controller.playHistory();
                    state.playCounts = controller.playCounts();
                    state.playlists = controller.playlists();
                    state.downloads = controller.downloads();
                    state.searchHistory = controller.searchHistory();
                    if (!state.searchFocused) controller.flushCatalog();
                }
            }

            // Poll SearchService & AlbumArtCache
            searchService.poll();
            artCache.poll(renderer);

            // Poll local scan
            if (state.scanLoading && state.scanFuture.valid() &&
                state.scanFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                state.scanLoading = false;
                try {
                    auto local = state.scanFuture.get();
                    if (!local.empty()) state.localTracks = std::move(local);
                    state.lastLibraryRevision = controller.libraryRevision();
                } catch (const std::exception&) {
                }
                needsRender = true;
            }

            // Poll Home Feed future
            if (state.feedLoading && state.feedFuture.valid() &&
                state.feedFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                state.feed = state.feedFuture.get();
                state.feedLoading = false;
                needsRender = true;
            }

            // Poll Lyrics future
            if (state.lyricsLoading && state.lyricsFuture.valid() &&
                state.lyricsFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                auto res = state.lyricsFuture.get();
                if (res.first == state.lyricsTrackId) {
                    state.lyricsData = std::move(res.second);
                }
                state.lyricsLoading = false;
                needsRender = true;
            }

            // Poll Playlist Import / single-song resolve future
            if (state.modalImporting && state.importFuture.valid() &&
                state.importFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                auto res = state.importFuture.get();
                state.modalImporting = false;
                needsRender = true;
                if (res.ok && res.isTrack) {
                    // Single song resolved: show it as the top Search result (no autoplay)
                    const std::string query = res.track.title.empty() ? res.track.videoId : res.track.title;
                    state.modal = ModalKind::None;
                    SDL_StopTextInput();
                    if (!state.demoMode) {
                        state.catalogTracks = controller.catalog();
                        state.lastLibraryRevision = controller.libraryRevision();
                    }
                    state.searchCombined.reset();
                    state.searchPinnedTrack = res.track;
                    state.searchPinnedQuery = query;
                    state.navigateTo(Page::Search);
                    state.searchQuery = query;
                    setEnd(state.searchEdit, state.searchQuery);
                    state.searchTextScrollPx = 0.0f;
                    state.searchTab = SearchTab::Songs;
                    state.searchScroll = 0.0f;
                    if (state.searchService) state.searchService->submit(query);
                } else if (res.ok) {
                    state.playlists = controller.playlists();
                    state.modal = ModalKind::None;
                    SDL_StopTextInput();
                } else {
                    state.modalError = res.message.empty() ? "Failed to import" : res.message;
                }
            }

            // Poll download completion / error
            {
                std::string finished, dlErr;
                {
                    std::lock_guard<std::mutex> lock(state.downloadMutex);
                    if (!state.downloadFinishedMsg.empty()) finished.swap(state.downloadFinishedMsg);
                    if (!state.downloadErrorMsg.empty()) dlErr.swap(state.downloadErrorMsg);
                }
                if (!finished.empty()) {
                    needsRender = true;
                    if (state.demoMode) {
                        for (auto& t : state.catalogTracks) {
                            if (t.id == finished) {
                                t.source = resona::TrackSource::Local;
                                state.localTracks.push_back(t);
                            }
                        }
                    } else {
                        state.localTracks = controller.localTracks();
                        state.downloads = controller.downloads();
                    }
                }
                if (!dlErr.empty()) {
                    needsRender = true;
                }
            }

            // Handle SystemTray commands
            const int command = trayCommand.exchange(0, std::memory_order_relaxed);
            if (command != 0) needsRender = true;
            switch (command) {
                case 1:  // OpenMiniPlayer
                    state.hiddenToTray = false;
                    state.backgrounded = false;
                    state.isMiniPlayer = true;
                    SDL_ShowWindow(window);
                    SDL_RestoreWindow(window);
                    SDL_RaiseWindow(window);
                    break;
                case 2:  // ToggleWindow
                    if (state.hiddenToTray) {
                        state.hiddenToTray = false;
                        state.backgrounded = false;
                        state.isMiniPlayer = false;
                        SDL_ShowWindow(window);
                        SDL_RestoreWindow(window);
                        SDL_RaiseWindow(window);
                    } else {
                        state.hiddenToTray = true;
                        SDL_HideWindow(window);
                    }
                    break;
                case 3:  // PlayPause
                    if (state.demoMode) state.status.playing = !state.status.playing;
                    else controller.togglePause();
                    break;
                case 4:  // NextTrack
                    if (!state.demoMode) controller.next();
                    break;
                case 5:  // PrevTrack
                    if (!state.demoMode) controller.previous();
                    break;
                case 6:  // Quit
                    running = false;
                    break;
                default:
                    break;
            }
            if (!running) break;

            // Keep SDL text input synced with active field
            const bool wantsTextInput = !state.isMiniPlayer &&
                                        ((state.currentPage == Page::Search && state.searchFocused &&
                                          state.contextKind == ContextKind::None && state.modal == ModalKind::None && !state.queueOpen) ||
                                         isTextModal(state.modal));
            if (wantsTextInput != userInputActive) {
                userInputActive = wantsTextInput;
                if (wantsTextInput) SDL_StartTextInput();
                else SDL_StopTextInput();
            }

            // Window mode switch (Full Metro Phone vs Floating Omnitrix Mini)
            const int windowMode = state.isMiniPlayer ? 3 : 0;
            if (windowMode != appliedWindowMode) {
                appliedWindowMode = windowMode;
                needsRender = true;
                if (windowMode == 3) {
                    int preW = initW, preH = initH;
                    SDL_GetWindowSize(window, &preW, &preH);
                    fullModeW = preW;
                    fullModeH = preH;
                    applyFixedWindowSize(window, kMiniWidth, kMiniHeight);
                    SDL_SetWindowResizable(window, SDL_FALSE);
                    SDL_SetWindowBordered(window, SDL_FALSE);
                    SDL_SetWindowAlwaysOnTop(window, SDL_TRUE);
                    placeMiniWindow(window);
                    SDL_ShowWindow(window);
                } else {
                    SDL_SetWindowAlwaysOnTop(window, SDL_FALSE);
                    SDL_SetWindowBordered(window, SDL_TRUE);
                    SDL_SetWindowResizable(window, SDL_FALSE);
                    applyFixedWindowSize(window, fullModeW, fullModeH);
                    placeFullWindow(window, fullModeW, fullModeH, windowAlign);
                    SDL_ShowWindow(window);
                }
            }

            // Compute viewport transform for Full Window
            int curW = initW, curH = initH;
            SDL_GetWindowSize(window, &curW, &curH);
            const float scale = std::min(static_cast<float>(curW) / kCanvasWidth,
                                         static_cast<float>(curH) / kCanvasHeight);
            const int vpW = std::max(1, static_cast<int>(kCanvasWidth * scale));
            const int vpH = std::max(1, static_cast<int>(kCanvasHeight * scale));
            SDL_Rect viewport{(curW - vpW) / 2, (curH - vpH) / 2, vpW, vpH};

            auto toLogicalX = [&](int wx) -> int {
                if (state.isMiniPlayer) return wx;
                return (wx - viewport.x) * kCanvasWidth / std::max(1, viewport.w);
            };
            auto toLogicalY = [&](int wy) -> int {
                if (state.isMiniPlayer) return wy;
                return (wy - viewport.y) * kCanvasHeight / std::max(1, viewport.h);
            };

            // Long-press check (460ms)
            if (!state.isMiniPlayer && state.pointerDown && !state.longPressTriggered &&
                !state.draggingScroll && !state.scrubbingNp && !state.swipingNp && !state.swipingMini) {
                if (now - state.downTimeMs >= 460) {
                    if (const auto* target = hitTestTopLongPress(state.hits, state.downX, state.downY)) {
                        state.longPressTriggered = true;
                        state.pressedTag.clear();
                        target->onLongPress();
                        needsRender = true;
                    }
                }
            }

            // Process SDL Events
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                needsRender = true;
                switch (event.type) {
                    case SDL_QUIT:
                        if (!state.hiddenToTray) running = false;
                        break;

                    case SDL_WINDOWEVENT:
                        if (event.window.event == SDL_WINDOWEVENT_CLOSE) {
                            state.hiddenToTray = true;
                            SDL_HideWindow(window);
                        } else if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                            windowFocused = false;
                        } else if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
                            windowFocused = true;
                            needsRender = true;
                        } else if (event.window.event == SDL_WINDOWEVENT_MINIMIZED ||
                                   event.window.event == SDL_WINDOWEVENT_HIDDEN) {
                            windowMinimized = true;
                        } else if (event.window.event == SDL_WINDOWEVENT_RESTORED ||
                                   event.window.event == SDL_WINDOWEVENT_SHOWN ||
                                   event.window.event == SDL_WINDOWEVENT_EXPOSED) {
                            windowMinimized = false;
                            needsRender = true;
                            if (state.backgrounded && event.window.event == SDL_WINDOWEVENT_RESTORED) {
                                if (resona::ui::pointerInPanelStrip(window)) state.isMiniPlayer = true;
                                state.backgrounded = false;
                            }
                        }
                        break;

                    case SDL_MOUSEBUTTONDOWN: {
                        const int lx = toLogicalX(event.button.x);
                        const int ly = toLogicalY(event.button.y);

                        if (event.button.button == SDL_BUTTON_RIGHT) {
                            if (!state.isMiniPlayer) {
                                if (const auto* target = hitTestTopLongPress(state.hits, lx, ly)) {
                                    target->onLongPress();
                                }
                            }
                            break;
                        }
                        if (event.button.button != SDL_BUTTON_LEFT) break;

                        state.pointerDown = true;
                        state.downX = lx;
                        state.downY = ly;
                        state.curX = lx;
                        state.curY = ly;
                        state.downTimeMs = now;
                        state.longPressTriggered = false;
                        state.draggingScroll = false;
                        state.scrubbingNp = false;
                        state.swipingNp = false;
                        state.swipingMini = false;
                        state.pressedTag.clear();

                        if (state.isMiniPlayer) {
                            if (pointInRect(lx, ly, state.miniPopupSeekRect)) {
                                const float pct = std::clamp(
                                    static_cast<float>(lx - state.miniPopupSeekRect.x) /
                                        std::max(1, state.miniPopupSeekRect.w),
                                    0.0f, 1.0f);
                                const int64_t dur = state.status.durationMs > 0 ? state.status.durationMs : state.status.current.durationMs;
                                if (dur > 0) {
                                    const int64_t targetMs = static_cast<int64_t>(pct * dur);
                                    if (state.demoMode) state.status.positionMs = targetMs;
                                    else controller.seek(targetMs);
                                }
                                state.pointerDown = false;
                                break;
                            }
                            if (const auto* hit = hitTestTop(state.hits, lx, ly)) {
                                state.pressedTag = hit->tag;
                            } else {
                                state.miniDragging = true;
                                state.miniDragStartX = event.button.x;
                                state.miniDragStartY = event.button.y;
                                SDL_GetWindowPosition(window, &state.miniWinStartX, &state.miniWinStartY);
                            }
                            break;
                        }

                        // Now Playing scrubber check
                        if (state.currentPage == Page::NowPlaying && !state.queueOpen &&
                            state.contextKind == ContextKind::None && state.modal == ModalKind::None &&
                            pointInRect(lx, ly, state.npScrubberRect)) {
                            state.scrubbingNp = true;
                            const float pct = std::clamp(
                                static_cast<float>(lx - state.npScrubberRect.x) /
                                    std::max(1, state.npScrubberRect.w),
                                0.0f, 1.0f);
                            const int64_t dur = state.status.durationMs > 0 ? state.status.durationMs : state.status.current.durationMs;
                            if (dur > 0) {
                                const int64_t targetMs = static_cast<int64_t>(pct * dur);
                                if (state.demoMode) state.status.positionMs = targetMs;
                                else controller.seek(targetMs);
                            }
                            break;
                        }

                        if (const auto* hit = hitTestTop(state.hits, lx, ly)) {
                            state.pressedTag = hit->tag;
                        }
                        if (const auto* sz = findScrollZone(state.scrollZones, lx, ly)) {
                            state.activeScrollPtr = sz->offset;
                            state.activeScrollMax = sz->maxOffset;
                            state.dragStartScroll = *sz->offset;
                        } else {
                            state.activeScrollPtr = nullptr;
                        }
                        break;
                    }

                    case SDL_MOUSEMOTION: {
                        if (state.miniDragging) {
                            if (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) {
                                SDL_SetWindowPosition(window,
                                                      state.miniWinStartX + event.motion.x - state.miniDragStartX,
                                                      state.miniWinStartY + event.motion.y - state.miniDragStartY);
                            } else {
                                state.miniDragging = false;
                            }
                            break;
                        }
                        if (!state.pointerDown || state.isMiniPlayer) break;

                        const int lx = toLogicalX(event.motion.x);
                        const int ly = toLogicalY(event.motion.y);
                        state.curX = lx;
                        state.curY = ly;
                        const int dx = lx - state.downX;
                        const int dy = ly - state.downY;

                        if (state.scrubbingNp) {
                            const float pct = std::clamp(
                                static_cast<float>(lx - state.npScrubberRect.x) /
                                    std::max(1, state.npScrubberRect.w),
                                0.0f, 1.0f);
                            const int64_t dur = state.status.durationMs > 0 ? state.status.durationMs : state.status.current.durationMs;
                            if (dur > 0) {
                                const int64_t targetMs = static_cast<int64_t>(pct * dur);
                                if (state.demoMode) state.status.positionMs = targetMs;
                                else controller.seek(targetMs);
                            }
                            break;
                        }

                        // Horizontal swipe detection on NowPlaying Cover/Lyrics or In-App Miniplayer
                        if (!state.draggingScroll && !state.swipingNp && !state.swipingMini &&
                            std::abs(dx) > 14 && std::abs(dx) > std::abs(dy)) {
                            if (state.currentPage == Page::NowPlaying && !state.queueOpen &&
                                state.contextKind == ContextKind::None && state.modal == ModalKind::None &&
                                pointInRect(state.downX, state.downY, state.npSwipeRect)) {
                                state.swipingNp = true;
                                state.pressedTag.clear();
                            } else if (state.currentPage != Page::NowPlaying && !state.queueOpen &&
                                       state.contextKind == ContextKind::None && state.modal == ModalKind::None &&
                                       pointInRect(state.downX, state.downY, state.miniSwipeRect)) {
                                state.swipingMini = true;
                                state.pressedTag.clear();
                            }
                        }

                        // Vertical scroll drag detection
                        if (!state.swipingNp && !state.swipingMini && state.activeScrollPtr &&
                            (state.draggingScroll || (std::abs(dy) > 8 && std::abs(dy) >= std::abs(dx)))) {
                            state.draggingScroll = true;
                            state.pressedTag.clear();
                            *state.activeScrollPtr = std::clamp(state.dragStartScroll - static_cast<float>(dy),
                                                                0.0f, state.activeScrollMax);
                            if (state.currentPage == Page::NowPlaying && state.showLyrics) {
                                state.lyricsUserScrollUntilMs = now + 4000;
                            }
                        }
                        break;
                    }

                    case SDL_MOUSEBUTTONUP: {
                        if (event.button.button != SDL_BUTTON_LEFT) break;
                        state.miniDragging = false;
                        if (!state.pointerDown) break;

                        const int lx = toLogicalX(event.button.x);
                        const int ly = toLogicalY(event.button.y);
                        const int dx = lx - state.downX;

                        if (state.swipingNp) {
                            if (std::abs(dx) > 45) {
                                state.setLyricsVisible(!state.showLyrics);
                                if (state.showLyrics && !state.status.current.id.empty()) {
                                    ensureLyricsLoaded(controller, state, state.status.current);
                                }
                            }
                        } else if (state.swipingMini) {
                            if (std::abs(dx) > 45) {
                                if (!state.demoMode) {
                                    if (dx < 0) controller.next();
                                    else controller.previous();
                                }
                            }
                        } else if (!state.longPressTriggered && !state.draggingScroll && !state.scrubbingNp) {
                            if (const auto* hit = hitTestTop(state.hits, lx, ly)) {
                                if (hit->onClick && (state.pressedTag.empty() || state.pressedTag == hit->tag)) {
                                    hit->onClick();
                                }
                            } else if (state.currentPage == Page::Search && state.searchFocused) {
                                state.searchFocused = false;
                            }
                        }

                        state.pointerDown = false;
                        state.draggingScroll = false;
                        state.scrubbingNp = false;
                        state.swipingNp = false;
                        state.swipingMini = false;
                        state.pressedTag.clear();
                        state.activeScrollPtr = nullptr;
                        break;
                    }

                    case SDL_MOUSEWHEEL: {
                        if (state.isMiniPlayer) break;
                        int mx = 0, my = 0;
                        SDL_GetMouseState(&mx, &my);
                        const int lx = toLogicalX(mx);
                        const int ly = toLogicalY(my);
                        float dy = static_cast<float>(event.wheel.y);
                        if (event.wheel.preciseY != 0.0f) dy = event.wheel.preciseY;

                        if (const auto* sz = findScrollZone(state.scrollZones, lx, ly)) {
                            *sz->offset = std::clamp(*sz->offset - dy * 42.0f, 0.0f, sz->maxOffset);
                            if (state.currentPage == Page::NowPlaying && state.showLyrics) {
                                state.lyricsUserScrollUntilMs = now + 4000;
                            }
                        } else if (!state.scrollZones.empty()) {
                            auto& sz = state.scrollZones.back();
                            *sz.offset = std::clamp(*sz.offset - dy * 42.0f, 0.0f, sz.maxOffset);
                        }
                        break;
                    }

                    case SDL_TEXTINPUT: {
                        if (isTextModal(state.modal)) {
                            if (!state.modalImporting &&
                                insertText(state.modalInput, state.modalEdit, event.text.text)) {
                                state.modalError.clear();
                            }
                        } else if (state.currentPage == Page::Search && state.searchFocused) {
                            if (insertText(state.searchQuery, state.searchEdit, event.text.text)) {
                                state.searchTab = SearchTab::Songs;
                                state.searchScroll = 0.0f;
                                searchService.onQueryChange(state.searchQuery);
                            }
                        }
                        break;
                    }

                    case SDL_KEYDOWN: {
                        const SDL_Keycode key = event.key.keysym.sym;
                        const SDL_Keymod mod = SDL_GetModState();
                        const bool ctrl = (mod & KMOD_CTRL) != 0;
                        const bool shift = (mod & KMOD_SHIFT) != 0;
                        const bool repeat = event.key.repeat != 0;

                        if (userInputActive) {
                            const bool modalField = isTextModal(state.modal);
                            const bool searchField = !modalField && state.currentPage == Page::Search && state.searchFocused;
                            std::string* fieldText = modalField ? &state.modalInput
                                                                  : (searchField ? &state.searchQuery : nullptr);
                            TextEdit* fieldEdit = modalField ? &state.modalEdit
                                                               : (searchField ? &state.searchEdit : nullptr);
                            const bool locked = modalField && state.modalImporting;
                            auto notifyTextChanged = [&]() {
                                if (modalField) {
                                    state.modalError.clear();
                                } else if (searchField) {
                                    state.searchTab = SearchTab::Songs;
                                    state.searchScroll = 0.0f;
                                    searchService.onQueryChange(state.searchQuery);
                                }
                            };

                            if (fieldText != nullptr && !locked) {
                                std::string& text = *fieldText;
                                TextEdit& edit = *fieldEdit;
                                if (ctrl && !repeat && key == SDLK_v) {
                                    char* clip = SDL_GetClipboardText();
                                    const std::string pasted = sanitizePaste(clip);
                                    SDL_free(clip);
                                    if (!pasted.empty() && insertText(text, edit, pasted)) notifyTextChanged();
                                    break;
                                }
                                if (ctrl && !repeat && key == SDLK_c) {
                                    if (hasSelection(edit)) SDL_SetClipboardText(selectedText(text, edit).c_str());
                                    break;
                                }
                                if (ctrl && !repeat && key == SDLK_x) {
                                    if (hasSelection(edit)) {
                                        SDL_SetClipboardText(selectedText(text, edit).c_str());
                                        if (eraseSelection(text, edit)) notifyTextChanged();
                                    }
                                    break;
                                }
                                if (ctrl && !repeat && key == SDLK_a) {
                                    selectAll(text, edit);
                                    break;
                                }
                                if (ctrl && !repeat && key == SDLK_u) {
                                    if (clearAll(text, edit)) notifyTextChanged();
                                    if (searchField) searchService.clear();
                                    break;
                                }
                                if (ctrl && key == SDLK_LEFT) {
                                    moveWordLeft(text, edit, shift);
                                    break;
                                }
                                if (ctrl && key == SDLK_RIGHT) {
                                    moveWordRight(text, edit, shift);
                                    break;
                                }
                                if (ctrl && key == SDLK_BACKSPACE) {
                                    if (deleteWordLeft(text, edit)) notifyTextChanged();
                                    break;
                                }
                                if (ctrl && key == SDLK_DELETE) {
                                    if (deleteWordRight(text, edit)) notifyTextChanged();
                                    break;
                                }
                                if (key == SDLK_LEFT) {
                                    moveLeft(text, edit, shift);
                                    break;
                                }
                                if (key == SDLK_RIGHT) {
                                    moveRight(text, edit, shift);
                                    break;
                                }
                                if (key == SDLK_HOME) {
                                    moveHome(edit, shift);
                                    break;
                                }
                                if (key == SDLK_END) {
                                    moveEnd(text, edit, shift);
                                    break;
                                }
                                if (key == SDLK_BACKSPACE) {
                                    if (backspace(text, edit)) notifyTextChanged();
                                    break;
                                }
                                if (key == SDLK_DELETE) {
                                    if (deleteForward(text, edit)) notifyTextChanged();
                                    break;
                                }
                            }
                            if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
                                if (repeat) break;
                                if (state.modal == ModalKind::NewPlaylist) {
                                    if (!state.modalInput.empty()) {
                                        if (!state.demoMode) controller.createPlaylist(state.modalInput);
                                        state.modal = ModalKind::None;
                                    }
                                } else if (state.modal == ModalKind::ImportUrl && !state.modalImporting) {
                                    if (!state.modalInput.empty()) startUrlImport(controller, state, state.modalInput);
                                } else if (state.currentPage == Page::Search && !state.searchQuery.empty()) {
                                    state.searchTab = SearchTab::Songs;
                                    searchService.submit(state.searchQuery);
                                }
                                break;
                            }
                            if (key == SDLK_ESCAPE) {
                                if (state.modal != ModalKind::None && !state.modalImporting) {
                                    state.modal = ModalKind::None;
                                } else if (state.searchFocused) {
                                    state.searchFocused = false;
                                }
                                break;
                            }
                            break;
                        }

                        switch (key) {
                            case SDLK_SPACE:
                                if (state.demoMode) state.status.playing = !state.status.playing;
                                else controller.togglePause();
                                break;
                            case SDLK_LEFT:
                                if (!state.demoMode) controller.previous();
                                break;
                            case SDLK_RIGHT:
                                if (!state.demoMode) controller.next();
                                break;
                            case SDLK_UP:
                                if (!state.scrollZones.empty()) {
                                    auto& sz = state.scrollZones.back();
                                    *sz.offset = std::clamp(*sz.offset - 56.0f, 0.0f, sz.maxOffset);
                                }
                                break;
                            case SDLK_DOWN:
                                if (!state.scrollZones.empty()) {
                                    auto& sz = state.scrollZones.back();
                                    *sz.offset = std::clamp(*sz.offset + 56.0f, 0.0f, sz.maxOffset);
                                }
                                break;
                            case SDLK_EQUALS:
                            case SDLK_PLUS: {
                                const float nv = std::clamp(static_cast<float>(state.status.volume) + 0.1f, 0.0f, 2.0f);
                                state.status.volume = nv;
                                if (!state.demoMode) controller.setVolume(nv);
                                break;
                            }
                            case SDLK_MINUS: {
                                const float nv = std::clamp(static_cast<float>(state.status.volume) - 0.1f, 0.0f, 2.0f);
                                state.status.volume = nv;
                                if (!state.demoMode) controller.setVolume(nv);
                                break;
                            }
                            case SDLK_m:
                            case SDLK_t:
                                state.isMiniPlayer = !state.isMiniPlayer;
                                break;
                            case SDLK_l:
                                if (state.currentPage == Page::NowPlaying) {
                                    state.setLyricsVisible(!state.showLyrics);
                                    if (state.showLyrics && !state.status.current.id.empty()) {
                                        ensureLyricsLoaded(controller, state, state.status.current);
                                    }
                                }
                                break;
                            case SDLK_q:
                                if (state.currentPage == Page::NowPlaying) {
                                    state.queueOpen = !state.queueOpen;
                                }
                                break;
                            case SDLK_ESCAPE:
                            case SDLK_BACKSPACE:
                                if (state.modal != ModalKind::None && !state.modalImporting) {
                                    state.modal = ModalKind::None;
                                } else if (state.contextKind != ContextKind::None) {
                                    state.contextKind = ContextKind::None;
                                } else if (state.queueOpen) {
                                    state.queueOpen = false;
                                } else if (state.isMiniPlayer) {
                                    state.isMiniPlayer = false;
                                } else if (state.currentPage != Page::Start) {
                                    state.navigateTo(state.backTarget);
                                }
                                break;
                            default:
                                break;
                        }
                        break;
                    }
                }
            }

            if (state.hiddenToTray) {
                SDL_Delay(50);
                continue;
            }

            const bool windowVisible = !windowMinimized;
            const bool canRender = windowVisible && (windowFocused || !hasRenderedOnce || !screenshotPath.empty() || needsRender);
            const Uint32 frameIntervalMs = uiAnimationFrameIntervalMs(state, now);
            const bool animationDue = canRender && frameIntervalMs > 0 && now >= nextFrameDueMs;

            if (canRender && (!screenshotPath.empty() || needsRender || animationDue)) {
                needsRender = false;

                // Render frame
                SDL_RenderSetScale(renderer, 1.0f, 1.0f);
                SDL_RenderSetViewport(renderer, nullptr);
                SDL_SetRenderDrawColor(renderer, kDeskBg.r, kDeskBg.g, kDeskBg.b, 255);
                SDL_RenderClear(renderer);

                if (state.isMiniPlayer) {
                    renderOmnitrixMiniPopup(renderer, curW, curH, fonts, controller, state);
                } else {
                    SDL_RenderSetViewport(renderer, &viewport);
                    SDL_RenderSetScale(renderer, static_cast<float>(viewport.w) / kCanvasWidth,
                                       static_cast<float>(viewport.h) / kCanvasHeight);
                    renderMetroApp(renderer, tiltTarget, fonts, svgIcons, artCache, controller, state);
                    SDL_RenderSetScale(renderer, 1.0f, 1.0f);
                    SDL_RenderSetViewport(renderer, nullptr);
                }

                if (!screenshotPath.empty()) {
                    static int frameCount = 0;
                    if (++frameCount >= 3) {
                        SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, curW, curH, 32, SDL_PIXELFORMAT_RGBA32);
                        if (surf) {
                            SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGBA32, surf->pixels, surf->pitch);
                            SDL_SaveBMP(surf, screenshotPath.c_str());
                            SDL_FreeSurface(surf);
                        }
                        running = false;
                    }
                }

                SDL_RenderPresent(renderer);
                hasRenderedOnce = true;
                nextFrameDueMs = SDL_GetTicks() +
                                 (windowFocused && frameIntervalMs > 0 ? frameIntervalMs : 33);
            }

            // Poll events while an animated screen is alive; idle screens only wake on demand.
            const bool activeAnimation = windowFocused && windowVisible && frameIntervalMs > 0;
            SDL_Delay(state.hiddenToTray ? 50 : (activeAnimation ? 4 : (windowFocused ? 12 : 40)));
        }

        if (startPlayFuture.valid()) {
            try {
                startPlayFuture.wait();
            } catch (...) {
            }
        }
        if (tiltTarget) SDL_DestroyTexture(tiltTarget);
        tray.stop();
        controller.flushCatalog();
        controller.stop();
        svgIcons.destroy();
        fonts.destroy();
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Fatal error: " << e.what() << "\n";
        return 1;
    }
}
