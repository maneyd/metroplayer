#pragma once

#include <SDL.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "domain/models.hpp"
#include "search/search_service.hpp"
#include "ui/text_edit.hpp"

namespace resona::ui::metro {

enum class Page {
    Start,
    Feed,
    NowPlaying,
    Search,
    Playlists,
    PlaylistDetail,
    Favourites,
    History,
    Local
};

enum class SearchTab {
    Songs,
    History
};

enum class ModalKind {
    None,
    NewPlaylist,
    ImportUrl,
    AddToPlaylist
};

inline bool isTextModal(ModalKind kind) {
    return kind == ModalKind::NewPlaylist || kind == ModalKind::ImportUrl;
}

enum class ContextKind {
    None,
    Track,
    Playlist
};

enum class ContextMode {
    Default,
    Favourites,
    History,
    PlaylistDetail
};

struct HitTarget {
    SDL_Rect rect{};
    std::string tag;
    bool isTile = false;
    std::function<void()> onClick;
    std::function<void()> onLongPress;
};

struct ScrollZone {
    SDL_Rect rect{};
    float* offset = nullptr;
    float maxOffset = 0.0f;
};

// Result of the async Import URL operation (playlist import or single-song resolve)
struct UrlImportOutcome {
    bool ok = false;
    bool isTrack = false;  // true: single song resolved; false: playlist imported
    std::string message;   // error text, or playlist name on playlist success
    Track track;           // valid when ok && isTrack
};

struct MetroUiState {
    Page currentPage = Page::Start;
    Page backTarget = Page::Start;
    std::string selectedPlaylistId;

    // Navigation & visual transitions
    Uint32 pageEnterMs = 0;
    Uint32 startTicksMs = 0;
    std::array<int, 6> startTileOrder{0, 1, 2, 3, 4, 5};

    // Now Playing view toggles & drag gestures
    bool showLyrics = false;
    bool queueOpen = false;
    float lyricsScroll = 0.0f;
    float lyricsMaxScroll = 0.0f;
    Uint32 lyricsUserScrollUntilMs = 0;
    int lastAutoScrollLine = -1;

    // Per-page scroll offsets
    float searchScroll = 0.0f;
    float playlistsScroll = 0.0f;
    float playlistDetailScroll = 0.0f;
    float favouritesScroll = 0.0f;
    float historyScroll = 0.0f;
    float localScroll = 0.0f;
    float queueScroll = 0.0f;
    float modalListScroll = 0.0f;

    // Search screen state
    std::string searchQuery;
    TextEdit searchEdit;
    float searchTextScrollPx = 0.0f;
    SearchTab searchTab = SearchTab::Songs;
    bool searchFocused = false;
    resona::search::SearchService* searchService = nullptr;
    // Track resolved from an imported single-song URL, pinned first in results for its query
    std::optional<Track> searchPinnedTrack;
    std::string searchPinnedQuery;

    // Cached search results/layout; rebuilt only when the inputs change
    std::shared_ptr<const std::vector<Track>> searchCombined;
    std::vector<SDL_Rect> searchCombinedRects;
    int searchCombinedHeight = 0;
    std::string searchCombinedQuery;
    uint64_t searchCombinedResultsVersion = 0;
    uint64_t searchCombinedLibraryRevision = 0;
    size_t searchCombinedLocalCount = 0;
    size_t searchCombinedDownloadCount = 0;
    size_t searchCombinedCatalogCount = 0;

    std::future<std::vector<Track>> scanFuture;
    bool scanLoading = false;

    // Library snapshots synced from PlayerController
    PlayerSnapshot status;
    // Guards publication of `status`: writers must go through setStatus()
    // (whole-snapshot assignment under lock) so the struct can never be torn
    // mid-render if a background poller is added later. Render-side reads of
    // the field stay on the UI thread, which owns this state.
    mutable std::mutex statusMutex;

    void setStatus(PlayerSnapshot snap) {
        std::lock_guard<std::mutex> lock(statusMutex);
        status = std::move(snap);
    }
    PlayerSnapshot statusSnapshot() const {
        std::lock_guard<std::mutex> lock(statusMutex);
        return status;
    }
    std::vector<Track> localTracks;
    std::vector<Track> catalogTracks;
    std::vector<Track> likedTracks;
    std::vector<Track> historyTracks;
    std::unordered_map<std::string, int> playCounts;
    std::vector<Playlist> playlists;
    std::vector<DownloadedSong> downloads;
    std::vector<std::string> searchHistory;

    // Cached aggregates for animated screens (rebuilt only when the library changes)
    std::vector<Track> mergedCatalogCache;
    uint64_t mergedCatalogKey = 0;
    bool mergedCatalogValid = false;
    size_t cachedLocalCount = 0;
    uint64_t localCountKey = 0;
    bool localCountValid = false;

    // Home Feed state (ported from Resona)
    HomeFeed feed;
    bool feedLoading = false;
    std::future<HomeFeed> feedFuture;

    // Lyrics state (ported from Resona)
    std::string lyricsTrackId;
    CachedLyrics lyricsData;
    bool lyricsLoading = false;
    std::future<std::pair<std::string, CachedLyrics>> lyricsFuture;

    // Romanize lyrics (Latin transliteration for Hindi/Arabic/Russian etc.)
    bool lyricsRomanized = false;

    // Download progress state (per track id)
    std::mutex downloadMutex;
    std::string downloadingTrackId;
    float downloadProgress = 0.0f;
    bool downloadActive = false;
    std::string downloadFinishedMsg;
    std::string downloadErrorMsg;

    // Context Blade state
    ContextKind contextKind = ContextKind::None;
    ContextMode contextMode = ContextMode::Default;
    Track contextTrack;
    Playlist contextPlaylist;
    std::string contextExtraPlaylistId;

    // Modal state
    ModalKind modal = ModalKind::None;
    std::string modalInput;
    TextEdit modalEdit;
    float modalTextScrollPx = 0.0f;
    std::string modalTargetTrackId;
    bool modalImporting = false;
    std::string modalError;
    std::future<UrlImportOutcome> importFuture;

    // Window & Mini-player state
    bool isMiniPlayer = false;
    bool hiddenToTray = false;
    bool quitRequested = false;
    bool backgrounded = false;
    bool demoMode = false;
    bool miniDragging = false;
    int miniDragStartX = 0;
    int miniDragStartY = 0;
    int miniWinStartX = 0;
    int miniWinStartY = 0;

    // Pointer interaction / gesture tracking
    bool pointerDown = false;
    int downX = 0;
    int downY = 0;
    int curX = 0;
    int curY = 0;
    Uint32 downTimeMs = 0;
    bool longPressTriggered = false;
    bool draggingScroll = false;
    float dragStartScroll = 0.0f;
    float* activeScrollPtr = nullptr;
    float activeScrollMax = 0.0f;
    std::string pressedTag;

    bool scrubbingNp = false;
    bool swipingNp = false;
    bool swipingMini = false;
    SDL_Rect npSwipeRect{};
    SDL_Rect npScrubberRect{};
    SDL_Rect miniSwipeRect{};
    SDL_Rect miniPopupSeekRect{};

    Uint32 lastSyncMs = 0;
    Uint32 lastLibrarySyncMs = 0;
    uint64_t lastLibraryRevision = 0;

    // Immediate-mode hit targets & scroll zones populated during render
    std::vector<HitTarget> hits;
    std::vector<ScrollZone> scrollZones;

    void setLyricsVisible(bool visible) {
        if (showLyrics == visible) return;
        showLyrics = visible;
    }

    void navigateTo(Page p, const std::string& playlistId = "") {
        if (p != currentPage) {
            if (p == Page::PlaylistDetail) {
                backTarget = Page::Playlists;
            } else if (p == Page::NowPlaying && currentPage != Page::NowPlaying) {
                backTarget = currentPage;
            } else {
                backTarget = Page::Start;
            }
            pageEnterMs = SDL_GetTicks();
        }
        currentPage = p;
        if (!playlistId.empty()) selectedPlaylistId = playlistId;
        searchFocused = false;
    }
};

}  // namespace resona::ui::metro
