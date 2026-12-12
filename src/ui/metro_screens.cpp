#include "ui/metro_screens.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <unordered_set>

#include "ui/metro_draw.hpp"
#include "ui/metro_theme.hpp"

#include "i18n/i18n.hpp"
#include "local/lyrics.hpp"

namespace resona::ui::metro {

namespace {

enum class TileSpan { T4x2, T2x2, T2x1, T1x1 };

// ============================================================================
// Shared Grid Placer (mirrors CSS grid-template-columns: repeat(4, 1fr);
// grid-auto-rows: 78px; gap: 8px; grid-auto-flow: dense)
// ============================================================================
class MetroGridPlacer {
public:
    MetroGridPlacer(int startX, int startY, int totalW, int rowH = 78, int gap = 8)
        : startX_(startX), startY_(startY), rowH_(rowH), gap_(gap) {
        colW_ = (totalW - 3 * gap) / 4;
    }

    SDL_Rect place(TileSpan span) {
        const int cols = (span == TileSpan::T4x2) ? 4 : (span == TileSpan::T1x1 ? 1 : 2);
        const int rows = (span == TileSpan::T4x2 || span == TileSpan::T2x2) ? 2 : 1;

        for (size_t r = 0;; ++r) {
            ensureRows(r + static_cast<size_t>(rows));
            for (int c = 0; c <= 4 - cols; ++c) {
                bool free = true;
                for (int dr = 0; dr < rows && free; ++dr) {
                    for (int dc = 0; dc < cols; ++dc) {
                        if (occupied_[r + dr][static_cast<size_t>(c + dc)]) {
                            free = false;
                            break;
                        }
                    }
                }
                if (free) {
                    for (int dr = 0; dr < rows; ++dr) {
                        for (int dc = 0; dc < cols; ++dc) {
                            occupied_[r + dr][static_cast<size_t>(c + dc)] = true;
                        }
                    }
                    const int x = startX_ + c * (colW_ + gap_);
                    const int y = startY_ + static_cast<int>(r) * (rowH_ + gap_);
                    const int w = cols * colW_ + (cols - 1) * gap_;
                    const int h = rows * rowH_ + (rows - 1) * gap_;
                    maxBottom_ = std::max(maxBottom_, y + h);
                    return {x, y, w, h};
                }
            }
        }
    }

    int totalHeight() const { return std::max(0, maxBottom_ - startY_); }

private:
    void ensureRows(size_t count) {
        while (occupied_.size() < count) {
            occupied_.push_back({false, false, false, false});
        }
    }

    int startX_ = 0;
    int startY_ = 0;
    int colW_ = 80;
    int rowH_ = 78;
    int gap_ = 8;
    int maxBottom_ = 0;
    std::vector<std::array<bool, 4>> occupied_;
};

void registerHit(MetroUiState& state, SDL_Rect rect, const SDL_Rect* clip, const std::string& tag,
                 bool isTile, std::function<void()> onClick, std::function<void()> onLongPress = {}) {
    SDL_Rect clipped = rect;
    if (clip) {
        if (!SDL_IntersectRect(&rect, clip, &clipped)) return;
    }
    if (clipped.w <= 0 || clipped.h <= 0) return;
    state.hits.push_back({clipped, tag, isTile, std::move(onClick), std::move(onLongPress)});
}

void registerScroll(MetroUiState& state, SDL_Rect rect, float* offset, float maxOffset) {
    if (offset) {
        *offset = std::clamp(*offset, 0.0f, std::max(0.0f, maxOffset));
        state.scrollZones.push_back({rect, offset, std::max(0.0f, maxOffset)});
    }
}

bool isTagPressed(const MetroUiState& state, const std::string& tag) {
    return state.pointerDown && !state.draggingScroll && !tag.empty() && state.pressedTag == tag;
}

SDL_Rect applyTilePress(SDL_Rect rect, bool pressed) {
    if (!pressed) return rect;
    const int dx = std::max(2, rect.w / 32);
    const int dy = std::max(2, rect.h / 32);
    return {rect.x + dx, rect.y + dy, std::max(4, rect.w - 2 * dx), std::max(4, rect.h - 2 * dy)};
}

bool tileVisible(const SDL_Rect& rect, const SDL_Rect& clip) {
    return SDL_HasIntersection(&rect, &clip) == SDL_TRUE;
}

// Byte offsets of every UTF-8 codepoint boundary in s (including 0 and size)
std::vector<size_t> textBoundaries(const std::string& s) {
    std::vector<size_t> bounds;
    for (size_t i = 0; i < s.size();) {
        bounds.push_back(i);
        i = textedit_detail::nextBoundary(s, i);
    }
    bounds.push_back(s.size());
    return bounds;
}

// Nearest caret boundary for a click relX px from the text start (scroll-aware)
size_t caretByteFromX(const MetroFont& font, const std::string& text, float scrollPx, int relX) {
    const int target = relX + static_cast<int>(scrollPx);
    size_t best = 0;
    int bestDist = 0x7fffffff;
    for (const size_t b : textBoundaries(text)) {
        const int dist = std::abs(font.width(text.substr(0, b)) - target);
        if (dist < bestDist) {
            bestDist = dist;
            best = b;
        }
    }
    return best;
}

// Draws a single-line editable field: visible slice scrolls to keep the caret
// on screen, selection is highlighted, caret is a steady 2px bar (no blink).
void drawEditableText(SDL_Renderer* r, const MetroFont& font, const std::string& text,
                      const TextEdit& editIn, bool focused, int x, int textY, int maxW,
                      SDL_Color color, float& scrollPx) {
    if (!focused || text.empty() || maxW <= 0) {
        font.draw(r, font.fit(text, maxW), x, textY, color);
        return;
    }
    TextEdit edit = editIn;
    clamp(edit, text);
    const auto bounds = textBoundaries(text);
    std::vector<int> widths;
    widths.reserve(bounds.size());
    for (const size_t b : bounds) widths.push_back(font.width(text.substr(0, b)));
    const int totalW = widths.back();

    int caretIdx = 0;
    for (size_t i = 0; i < bounds.size(); ++i) {
        if (bounds[i] == edit.caret) caretIdx = static_cast<int>(i);
    }
    const int caretW = widths[static_cast<size_t>(caretIdx)];
    scrollPx = std::clamp(scrollPx, 0.0f, static_cast<float>(std::max(0, totalW - maxW)));
    if (caretW < scrollPx) scrollPx = static_cast<float>(caretW);
    if (caretW > scrollPx + maxW) scrollPx = static_cast<float>(caretW - maxW);
    scrollPx = std::clamp(scrollPx, 0.0f, static_cast<float>(std::max(0, totalW - maxW)));

    int startIdx = 0;
    while (startIdx < caretIdx && widths[static_cast<size_t>(startIdx) + 1] <= scrollPx) ++startIdx;
    int endIdx = caretIdx;
    while (endIdx + 1 < static_cast<int>(bounds.size()) &&
           widths[static_cast<size_t>(endIdx) + 1] <= scrollPx + maxW) {
        ++endIdx;
    }

    auto posOf = [&](int idx) {
        return x + widths[static_cast<size_t>(idx)] - widths[static_cast<size_t>(startIdx)];
    };
    const size_t selB = selBegin(edit);
    const size_t selE = selEnd(edit);
    if (selE > selB) {
        int selBIdx = startIdx;
        int selEIdx = endIdx;
        for (int i = startIdx; i <= endIdx; ++i) {
            if (bounds[static_cast<size_t>(i)] == selB) selBIdx = i;
            if (bounds[static_cast<size_t>(i)] == selE) selEIdx = i;
        }
        const std::string before = text.substr(bounds[static_cast<size_t>(startIdx)],
                                               bounds[static_cast<size_t>(selBIdx)] - bounds[static_cast<size_t>(startIdx)]);
        const std::string selected = text.substr(bounds[static_cast<size_t>(selBIdx)],
                                                   bounds[static_cast<size_t>(selEIdx)] - bounds[static_cast<size_t>(selBIdx)]);
        const std::string after = text.substr(bounds[static_cast<size_t>(selEIdx)],
                                                bounds[static_cast<size_t>(endIdx)] - bounds[static_cast<size_t>(selEIdx)]);
        font.draw(r, before, x, textY, color);
        if (!selected.empty()) {
            fillRect(r, {posOf(selBIdx), textY, posOf(selEIdx) - posOf(selBIdx), font.height()}, kCyan);
            font.draw(r, selected, posOf(selBIdx), textY, kBlack);
        }
        font.draw(r, after, posOf(selEIdx), textY, color);
    } else {
        font.draw(r, text.substr(bounds[static_cast<size_t>(startIdx)],
                                 bounds[static_cast<size_t>(endIdx)] - bounds[static_cast<size_t>(startIdx)]),
                  x, textY, color);
    }
    fillRect(r, {posOf(caretIdx), textY, 2, font.height()}, kCyan);
}

// 8.5s cycle matching @keyframes liveTileFlip
float liveTileFlipFactor(Uint32 ticksMs, Uint32 phaseOffsetMs = 0) {
    const Uint32 period = 8500;
    const float t = static_cast<float>((ticksMs + phaseOffsetMs) % period) / static_cast<float>(period);
    auto easeInOut = [](float u) {
        return u < 0.5f ? 4.0f * u * u * u : 1.0f - std::pow(-2.0f * u + 2.0f, 3.0f) * 0.5f;
    };
    if (t < 0.42f) return 0.0f;
    if (t < 0.48f) return easeInOut((t - 0.42f) / 0.06f);
    if (t < 0.92f) return 1.0f;
    if (t < 0.98f) return 1.0f - easeInOut((t - 0.92f) / 0.06f);
    return 0.0f;
}

float pageSlideOffsetX(const MetroUiState& state) {
    const Uint32 elapsed = SDL_GetTicks() - state.pageEnterMs;
    if (elapsed >= 220) return 0.0f;
    const float t = static_cast<float>(elapsed) / 220.0f;
    const float inv = 1.0f - t;
    return 24.0f * inv * inv * inv;
}

std::string formatMinutesSeconds(int64_t ms) {
    const int64_t sec = std::max<int64_t>(0, ms / 1000);
    const int64_t m = sec / 60;
    const int64_t s = sec % 60;
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%lld:%02lld", static_cast<long long>(m), static_cast<long long>(s));
    return buf;
}

std::vector<Track> mergedCatalogTracks(const MetroUiState& state) {
    std::vector<Track> all = state.localTracks;
    std::unordered_set<std::string> seen;
    for (const auto& t : all) seen.insert(t.id);
    auto append = [&](const std::vector<Track>& src) {
        for (const auto& t : src) {
            if (!t.id.empty() && seen.insert(t.id).second) all.push_back(t);
        }
    };
    append(state.likedTracks);
    append(state.historyTracks);
    append(state.catalogTracks);
    for (const auto& item : state.feed.curated) {
        if (!item.track.id.empty() && seen.insert(item.track.id).second) all.push_back(item.track);
    }
    return all;
}

std::vector<Track> mergedLocalTracks(const MetroUiState& state) {
    std::vector<Track> all = state.localTracks;
    std::unordered_set<std::string> seenPaths;
    std::unordered_set<std::string> seenIds;
    for (const auto& t : all) {
        if (!t.location.empty()) seenPaths.insert(t.location);
        if (!t.id.empty()) seenIds.insert(t.id);
    }
    for (const auto& dl : state.downloads) {
        if (seenPaths.count(dl.path) || seenIds.count(dl.id)) continue;
        Track t;
        t.source = TrackSource::Local;
        t.id = dl.id;
        t.title = dl.title;
        t.artist = dl.artist;
        t.durationMs = dl.durationMs;
        t.durationText = prettyDuration(dl.durationMs);
        t.location = dl.path;
        all.push_back(std::move(t));
    }
    return all;
}

bool isTrackInLocal(const MetroUiState& state, const Track& t) {
    if (t.source == TrackSource::Local) return true;
    for (const auto& dl : state.downloads) {
        if (dl.id == t.id) return true;
    }
    return false;
}

uint64_t libraryCacheKey(const MetroUiState& state) {
    uint64_t key = state.lastLibraryRevision * 1099511628211ull;
    key ^= state.localTracks.size() * 1315423911ull;
    key ^= state.likedTracks.size() * 2654435761ull;
    key ^= state.historyTracks.size() * 40503ull;
    key ^= state.catalogTracks.size() * 2246822519ull;
    key ^= state.feed.curated.size() * 3266489917ull;
    key ^= state.playlists.size() * 668265263ull;
    return key;
}

const std::vector<Track>& startCatalogPool(MetroUiState& state) {
    const uint64_t key = libraryCacheKey(state);
    if (!state.mergedCatalogValid || state.mergedCatalogKey != key) {
        state.mergedCatalogCache = mergedCatalogTracks(state);
        state.mergedCatalogKey = key;
        state.mergedCatalogValid = true;
    }
    return state.mergedCatalogCache;
}

size_t startLocalCount(MetroUiState& state) {
    const uint64_t key = libraryCacheKey(state) ^ (state.downloads.size() * 374761393ull);
    if (!state.localCountValid || state.localCountKey != key) {
        state.cachedLocalCount = mergedLocalTracks(state).size();
        state.localCountKey = key;
        state.localCountValid = true;
    }
    return state.cachedLocalCount;
}

Track currentOrFallbackTrack(const MetroUiState& state) {
    if (state.status.hasCurrent && !state.status.current.id.empty()) return state.status.current;
    if (!state.historyTracks.empty()) return state.historyTracks.front();
    if (!state.likedTracks.empty()) return state.likedTracks.front();
    if (!state.localTracks.empty()) return state.localTracks.front();
    if (!state.feed.curated.empty()) return state.feed.curated.front().track;
    Track empty;
    empty.title = "Ready to Play";
    empty.artist = "Lumia Metro";
    return empty;
}

std::optional<Track> resolveTrackFromState(const MetroUiState& state, const std::string& id) {
    for (const auto& t : state.localTracks) if (t.id == id) return t;
    for (const auto& t : state.likedTracks) if (t.id == id) return t;
    for (const auto& t : state.historyTracks) if (t.id == id) return t;
    for (const auto& t : state.catalogTracks) if (t.id == id) return t;
    for (const auto& item : state.feed.curated) if (item.track.id == id) return item.track;
    return std::nullopt;
}

void drawCollage2x2(SDL_Renderer* r, SDL_Rect box, const std::array<Track, 4>& tracks,
                    AlbumArtCache& artCache, const MetroFonts& fonts) {
    fillRect(r, box, kBlack);
    const int gap = 2;
    const int cellW = (box.w - gap) / 2;
    const int cellH = (box.h - gap) / 2;
    for (int i = 0; i < 4; ++i) {
        const int col = i % 2;
        const int row = i / 2;
        SDL_Rect cell{box.x + col * (cellW + gap), box.y + row * (cellH + gap), cellW, cellH};
        SDL_Texture* tex = tracks[static_cast<size_t>(i)].id.empty() ? nullptr : artCache.get(tracks[static_cast<size_t>(i)]);
        drawCoverArt(r, cell, tex, tracks[static_cast<size_t>(i)], static_cast<size_t>(i), fonts, false);
    }
}

std::array<Track, 4> playlistCollageTracks(const Playlist& pl, const MetroUiState& state,
                                           const std::vector<Track>* sharedPool = nullptr) {
    std::array<Track, 4> out{};
    const std::vector<Track> fallbackPool = sharedPool ? std::vector<Track>{} : mergedCatalogTracks(state);
    const auto& pool = sharedPool ? *sharedPool : fallbackPool;
    for (size_t i = 0; i < 4; ++i) {
        if (i < pl.trackIds.size()) {
            if (auto found = resolveTrackFromState(state, pl.trackIds[i])) {
                out[i] = *found;
                continue;
            }
        }
        if (!pool.empty()) {
            out[i] = pool[i % pool.size()];
        } else {
            out[i].id = "placeholder-" + std::to_string(i);
            out[i].title = pl.name;
        }
    }
    return out;
}

void drawSongLiveTile(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                      PlayerController& controller, MetroUiState& state,
                      SDL_Rect rect, const SDL_Rect* clip, const Track& track,
                      TileSpan span, size_t idx, bool showSourceBadge,
                      const std::string& feedTag, ContextMode ctxMode,
                      const std::string& extraPlaylistId,
                      const std::shared_ptr<const std::vector<Track>>& playbackContext,
                      bool fromSearch) {
    const std::string tag = "song_tile_" + track.id + "_" + std::to_string(idx);
    const bool pressed = isTagPressed(state, tag);
    SDL_Rect drawn = applyTilePress(rect, pressed);

    SDL_Texture* coverTex = artCache.get(track);
    drawCoverArt(r, drawn, coverTex, track, idx, fonts, false, false);

    // Song title only over bottom dark scrim across all tile sizes
    const std::string titleUpper = toUpperAscii(track.title.empty() ? "UNKNOWN TRACK" : track.title);
    int padL = 12;
    int padR = 12;
    int padB = 12;
    const MetroFont* titleFont = &fonts.semi14;
    if (span == TileSpan::T4x2) {
        padL = 14;
        padR = 14;
        padB = 14;
        titleFont = &fonts.tile19;
    } else if (span == TileSpan::T2x2) {
        padL = 12;
        padR = 12;
        padB = 12;
        titleFont = &fonts.semi14;
    } else if (span == TileSpan::T2x1) {
        padB = 10;
    } else if (span == TileSpan::T1x1) {
        padL = 10;
        padR = 8;
        padB = 9;
        titleFont = &fonts.semi11;
    }
    const int lineStep = titleFont->height() + 2;

    const int textW = std::max(16, drawn.w - padL - padR);
    auto lines = titleFont->wrap(titleUpper, textW, 2);
    if (lines.empty()) lines.push_back(titleUpper);
    const int blockH = (static_cast<int>(lines.size()) - 1) * lineStep + titleFont->height();

    // Two-stop dark bottom scrim sized to title block (not tile height %)
    const int scrimH = std::clamp(padB + blockH + 24, 48, std::max(48, drawn.h * 55 / 100));
    const int scrimTopY = drawn.y + drawn.h - scrimH;
    const int fadeH = scrimH / 2;
    fillGradVertical(r, {drawn.x, scrimTopY, drawn.w, fadeH}, {0, 0, 0, 0}, {0, 0, 0, 85});
    fillGradVertical(r,
                     {drawn.x, scrimTopY + fadeH, drawn.w, (drawn.y + drawn.h) - (scrimTopY + fadeH)},
                     {0, 0, 0, 85}, {0, 0, 0, 165});

    // Subtle top badge legibility wash (shorter, only when badge shown)
    if (showSourceBadge || !feedTag.empty()) {
        const int topWashH = std::min({28, drawn.h / 3, drawn.h - scrimH});
        if (topWashH > 0) {
            fillGradVertical(r, {drawn.x, drawn.y, drawn.w, topWashH}, {0, 0, 0, 50}, {0, 0, 0, 0});
        }
    }

    if (pressed) {
        fillRect(r, drawn, withAlpha(kWhite, 28));
    }

    // Subtle 3px Lumia color edge accent
    SDL_Color accent = lumiaColor(idx);
    if (pressed) accent = modulateColor(accent, 1.15f);
    fillRect(r, {drawn.x, drawn.y, 3, drawn.h}, accent);

    // Corner badges (source or Home Feed tag)
    if (showSourceBadge) {
        const std::string src = (track.source == TrackSource::Local || isTrackInLocal(state, track)) ? "LOCAL" : "YT";
        const int padH = (span == TileSpan::T1x1) ? 4 : 6;
        const int bh = (span == TileSpan::T1x1) ? 14 : 16;
        const int bw = fonts.bold9.width(src) + padH * 2;
        SDL_Rect badge{drawn.x + drawn.w - bw - 6, drawn.y + 6, bw, bh};
        fillRect(r, badge, {0, 0, 0, 185});
        fonts.bold9.draw(r, src, badge.x + padH, fonts.bold9.opticalCenterY(badge.y, badge.h, true), kWhite);
    } else if (!feedTag.empty()) {
        const int padH = (span == TileSpan::T1x1) ? 4 : 6;
        const int bh = (span == TileSpan::T1x1) ? 14 : 16;
        const int bw = fonts.bold9.width(feedTag) + padH * 2;
        const int bx = (span == TileSpan::T1x1) ? drawn.x + 6 : drawn.x + 10;
        const int by = (span == TileSpan::T1x1) ? drawn.y + 6 : drawn.y + 8;
        SDL_Rect badge{bx, by, std::min(bw, drawn.w - (bx - drawn.x) - 4), bh};
        fillRect(r, badge, {0, 0, 0, 175});
        fonts.bold9.draw(r, fonts.bold9.fit(feedTag, std::max(8, badge.w - padH * 2)),
                         badge.x + padH, fonts.bold9.opticalCenterY(badge.y, badge.h, true), kWhite);
    }

    int curY = drawn.y + drawn.h - padB - blockH;
    for (const auto& line : lines) {
        titleFont->draw(r, line, drawn.x + padL, curY, kWhite);
        curY += lineStep;
    }

    registerHit(
        state, rect, clip, tag, true,
        [&controller, &state, track, playbackContext, fromSearch]() {
            const std::vector<Track> emptyContext;
            playTrackAction(controller, state, track, playbackContext ? *playbackContext : emptyContext,
                            fromSearch, true);
        },
        [&state, track, ctxMode, extraPlaylistId]() {
            openTrackContextBlade(state, track, ctxMode, extraPlaylistId);
        });
}

void drawPlayShuffleToolbar(SDL_Renderer* r, const MetroFonts& fonts, PlayerController& controller,
                            MetroUiState& state, int y, const std::vector<Track>& tracks) {
    SDL_Rect box{16, y, kCanvasWidth - 32, 38};
    drawRectOutline(r, box, 2, kWhite);
    const int halfW = box.w / 2;
    SDL_Rect left{box.x + 2, box.y + 2, halfW - 2, box.h - 4};
    SDL_Rect right{box.x + halfW + 1, box.y + 2, box.w - halfW - 3, box.h - 4};
    fillRect(r, {box.x + halfW, box.y + 2, 1, box.h - 4}, kWhite45);

    const bool lp = isTagPressed(state, "toolbar_play_all");
    const bool rp = isTagPressed(state, "toolbar_shuffle");
    if (lp) fillRect(r, left, kWhite);
    if (rp) fillRect(r, right, kWhite);

    const SDL_Color lc = lp ? kBlack : kWhite;
    const SDL_Color rc = rp ? kBlack : kWhite;

    const int playTextW = fonts.reg14.width("play all");
    const int playGroupW = 14 + 7 + playTextW;
    const int playStartX = left.x + (left.w - playGroupW) / 2;
    drawPlayIcon(r, {playStartX, left.y + (left.h - 14) / 2, 14, 14}, lc);
    fonts.reg14.draw(r, "play all", playStartX + 21, fonts.reg14.opticalCenterY(left.y, left.h), lc);

    const int shufTextW = fonts.reg14.width("shuffle");
    const int shufGroupW = 15 + 7 + shufTextW;
    const int shufStartX = right.x + (right.w - shufGroupW) / 2;
    drawShuffleIcon(r, {shufStartX, right.y + (right.h - 15) / 2, 15, 15}, rc);
    fonts.reg14.draw(r, "shuffle", shufStartX + 22, fonts.reg14.opticalCenterY(right.y, right.h), rc);

    registerHit(state, left, nullptr, "toolbar_play_all", false, [&controller, &state, tracks]() {
        playTrackListAction(controller, state, tracks, false);
    });
    registerHit(state, right, nullptr, "toolbar_shuffle", false, [&controller, &state, tracks]() {
        playTrackListAction(controller, state, tracks, true);
    });
}

void drawSubpageHeader(SDL_Renderer* r, const MetroFonts& fonts, MetroUiState& state,
                       const std::string& titleLower, Page backPage,
                       const std::string& rightTagText = "") {
    SDL_Rect backRect{16, kStatusBarH + 14, 36, 36};
    const bool pressed = isTagPressed(state, "hdr_back");
    drawCircleButton(r, backRect, pressed);
    drawBackArrow(r, backRect, pressed ? kBlack : kWhite);
    registerHit(state, backRect, nullptr, "hdr_back", false, [&state, backPage]() {
        state.navigateTo(backPage);
    });

    const int titleX = 64;
    const int maxTitleW = rightTagText.empty() ? (kCanvasWidth - titleX - 16)
                                               : (kCanvasWidth - titleX - fonts.semi11.width(rightTagText) - 28);
    if (titleLower.size() > 14) {
        fonts.header34.draw(r, fonts.header34.fit(titleLower, maxTitleW), titleX,
                            fonts.header34.opticalCenterY(backRect.y, backRect.h), kWhite);
    } else {
        fonts.header40.draw(r, fonts.header40.fit(titleLower, maxTitleW), titleX,
                            fonts.header40.opticalCenterY(backRect.y, backRect.h), kWhite);
    }

    if (!rightTagText.empty()) {
        const int rw = fonts.semi11.width(rightTagText);
        fonts.semi11.draw(r, rightTagText, kCanvasWidth - 16 - rw,
                          fonts.semi11.opticalCenterY(backRect.y, backRect.h, true), kWhite60);
    }
}

void renderInAppMiniplayer(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                           PlayerController& controller, MetroUiState& state) {
    if (state.currentPage == Page::NowPlaying) return;

    const Track cur = currentOrFallbackTrack(state);
    const int y = kCanvasHeight - kInAppMiniH;
    SDL_Rect barRect{0, y, kCanvasWidth, kInAppMiniH};
    state.miniSwipeRect = barRect;

    // 2px progress line along top edge
    fillRect(r, {0, y, kCanvasWidth, 2}, {0, 0, 0, 64});
    int64_t dur = state.status.durationMs > 0 ? state.status.durationMs : cur.durationMs;
    float frac = dur > 0 ? std::clamp(static_cast<float>(state.status.positionMs) / static_cast<float>(dur), 0.0f, 1.0f) : 0.0f;
    if (state.demoMode && dur <= 0) frac = 0.38f;
    fillRect(r, {0, y, static_cast<int>(kCanvasWidth * frac), 2}, kWhite);

    fillRect(r, {0, y + 2, kCanvasWidth, kInAppMiniH - 2}, kCyan);

    SDL_Rect coverRect{12, y + 11, 44, 44};
    drawCoverArt(r, coverRect, artCache.get(cur), cur, 0, fonts, false);

    const int nextBtnX = kCanvasWidth - 12 - 36;
    const int playBtnX = nextBtnX - 10 - 36;
    const int textX = coverRect.x + coverRect.w + 12;
    const int textW = playBtnX - textX - 8;

    const std::string titleText = toUpperAscii(cur.title.empty() ? "READY TO PLAY" : cur.title);
    fonts.bold15.draw(r, fonts.bold15.fit(titleText, textW), textX, y + 13, kWhite);
    fonts.light13.draw(r, fonts.light13.fit(cur.artist, textW), textX, y + 34, kWhite90);

    SDL_Rect playRect{playBtnX, y + 15, 36, 36};
    const bool playPressed = isTagPressed(state, "mini_play");
    drawCircleButton(r, playRect, playPressed);
    if (state.status.playing) {
        drawPauseIcon(r, playRect, playPressed ? kBlack : kWhite);
    } else {
        drawPlayIcon(r, playRect, playPressed ? kBlack : kWhite);
    }

    SDL_Rect nextRect{nextBtnX, y + 15, 36, 36};
    drawNextIcon(r, {nextRect.x + 8, nextRect.y + 8, 20, 20},
                 isTagPressed(state, "mini_next") ? kWhite60 : kWhite);

    // Register body hit first, then controls on top
    registerHit(state, {0, y + 2, playBtnX - 4, kInAppMiniH - 2}, nullptr, "mini_body", false, [&state]() {
        state.navigateTo(Page::NowPlaying);
    });
    registerHit(state, playRect, nullptr, "mini_play", false, [&controller, &state]() {
        if (state.demoMode) state.status.playing = !state.status.playing;
        else controller.togglePause();
    });
    registerHit(state, nextRect, nullptr, "mini_next", false, [&controller, &state]() {
        if (!state.demoMode) controller.next();
    });
}

void drawStartIconTile(SDL_Renderer* r, const MetroFonts& fonts, MetroSvgIcons& svgIcons,
                       MetroUiState& state, SDL_Rect tile, SDL_Color color,
                       const std::string& tag, const std::string& iconName,
                       const std::string& label, std::optional<size_t> count,
                       std::function<void()> onClick) {
    const bool pressed = isTagPressed(state, tag);
    SDL_Rect drawn = applyTilePress(tile, pressed);
    fillRect(r, drawn, pressed ? modulateColor(color, 1.08f) : color);

    const bool isTall = (drawn.h >= 120);
    const bool isWide = (drawn.w >= 120);
    const int padX = isWide ? 12 : 8;

    if (count.has_value()) {
        const std::string cnt = std::to_string(*count);
        if (isTall) {
            fonts.hero21.draw(r, cnt, drawn.x + drawn.w - padX - fonts.hero21.width(cnt),
                              drawn.y + 10, kWhite);
        } else if (isWide) {
            fonts.semi14.draw(r, cnt, drawn.x + drawn.w - padX - fonts.semi14.width(cnt),
                              drawn.y + 8, kWhite);
        } else {
            fonts.semi11.draw(r, cnt, drawn.x + drawn.w - padX - fonts.semi11.width(cnt),
                              drawn.y + 7, kWhite);
        }
    }

    const int topBandH = isTall ? 12 : (isWide ? 6 : 10);
    const int labelBandH = isTall ? 30 : (isWide ? 24 : 22);
    const int bodyH = std::max(16, drawn.h - topBandH - labelBandH);
    const int iconSize = std::clamp(std::min((drawn.w * 42) / 100, (bodyH * 62) / 100), 28, 56);
    const int iconX = drawn.x + (drawn.w - iconSize) / 2;
    const int iconY = drawn.y + topBandH + std::max(0, (bodyH - iconSize) / 2);
    svgIcons.draw(r, iconName, {iconX, iconY, iconSize, iconSize}, kWhite);

    if (isWide) {
        fonts.reg14.draw(r, label, drawn.x + padX, drawn.y + drawn.h - (isTall ? 26 : 24), kWhite);
    } else {
        fonts.semi11.draw(r, label, drawn.x + padX, drawn.y + drawn.h - 20, kWhite);
    }

    registerHit(state, tile, nullptr, tag, true, std::move(onClick));
}

// ============================================================================
// PAGE 0A: START SCREEN HUB (Non-Scrollable 4x6 Mosaic)
// ============================================================================
void renderStartHub(SDL_Renderer* r, const MetroFonts& fonts, MetroSvgIcons& svgIcons,
                    AlbumArtCache& artCache, PlayerController& controller, MetroUiState& state,
                    int slideX) {
    const int padX = 16;
    const int contentW = kCanvasWidth - 2 * padX;
    const int topY = kStatusBarH + 8;

    SDL_Rect feedTile{kCanvasWidth - padX - 124 + slideX, topY + 2, 124, 52};

    // Top row: 'start' + live-flipping 'feed' tile
    fonts.header46.draw(r, "start", padX + slideX,
                        fonts.header46.opticalCenterY(feedTile.y, feedTile.h), kWhite);

    const bool feedPressed = isTagPressed(state, "start_feed");
    SDL_Rect feedDrawn = applyTilePress(feedTile, feedPressed);
    {
        const float flip = liveTileFlipFactor(SDL_GetTicks(), 0);
        const int offset = static_cast<int>(std::round(flip * feedDrawn.h));
        SDL_RenderSetClipRect(r, &feedDrawn);

        // Face 1: DISCOVER + compass + feed
        SDL_Rect f1{feedDrawn.x, feedDrawn.y - offset, feedDrawn.w, feedDrawn.h};
        fillRect(r, f1, feedPressed ? modulateColor(kAmber, 1.08f) : kAmber);
        fonts.bold9.draw(r, "DISCOVER", f1.x + 10, f1.y + 7, kWhite90);
        drawCompassIcon(r, {f1.x + f1.w - 22, f1.y + 5, 14, 14}, kWhite90);
        fonts.reg14.draw(r, "feed", f1.x + 10, f1.y + f1.h - 22, kWhite);

        // Face 2: TRENDING + arrow + top feed track
        SDL_Rect f2{feedDrawn.x, feedDrawn.y + feedDrawn.h - offset, feedDrawn.w, feedDrawn.h};
        fillRect(r, f2, kAmberDark);
        fonts.bold9.draw(r, "TRENDING", f2.x + 10, f2.y + 7, kWhite90);
        drawRightArrowIcon(r, {f2.x + f2.w - 22, f2.y + 6, 12, 12}, kWhite90, 1.7f);
        std::string previewTitle = "DISCOVER MIX";
        if (state.feed.curated.size() > 1) previewTitle = toUpperAscii(state.feed.curated[1].track.title);
        else if (!state.feed.curated.empty()) previewTitle = toUpperAscii(state.feed.curated[0].track.title);
        fonts.semi11.draw(r, fonts.semi11.fit(previewTitle, f2.w - 20), f2.x + 10, f2.y + f2.h - 21, kWhite);

        SDL_RenderSetClipRect(r, nullptr);
    }
    registerHit(state, feedTile, nullptr, "start_feed", true, [&state]() {
        state.navigateTo(Page::Feed);
    });

    // Viewport-locked 4x6 grid above in-app miniplayer
    const int gridY = topY + 62;
    const int gridH = (kCanvasHeight - kInAppMiniH) - gridY - 10;
    const int gap = 8;
    const int colW = (contentW - 3 * gap) / 4;
    const int rowH = (gridH - 5 * gap) / 6;

    auto cellRect = [&](int col, int row, int spanC, int spanR) -> SDL_Rect {
        return {
            padX + slideX + col * (colW + gap),
            gridY + row * (rowH + gap),
            spanC * colW + (spanC - 1) * gap,
            spanR * rowH + (spanR - 1) * gap,
        };
    };
    const SDL_Rect tileSlots[6] = {
        cellRect(0, 2, 2, 2), cellRect(2, 2, 2, 2), cellRect(0, 4, 2, 2),
        cellRect(2, 5, 2, 1), cellRect(2, 4, 1, 1), cellRect(3, 4, 1, 1),
    };
    auto tileRect = [&](int tile) -> SDL_Rect { return tileSlots[state.startTileOrder[tile]]; };

    const Track cur = currentOrFallbackTrack(state);

    // 4x2 Hero Now Playing Tile (#0050EF Cobalt)
    SDL_Rect npTile = cellRect(0, 0, 4, 2);
    const bool npPressed = isTagPressed(state, "start_now_playing");
    SDL_Rect npDrawn = applyTilePress(npTile, npPressed);
    fillRect(r, npDrawn, npPressed ? modulateColor(kCobalt, 1.08f) : kCobalt);
    {
        const int artSize = std::min(140, npDrawn.h - 44);
        SDL_Rect artRect{npDrawn.x + 12, npDrawn.y + 12, artSize, artSize};
        drawCoverArt(r, artRect, artCache.get(cur), cur, 3, fonts, false);
        fonts.reg14.draw(r, "now playing", npDrawn.x + 12, npDrawn.y + npDrawn.h - 24, kWhite90);

        const int tx = artRect.x + artRect.w + 14;
        const int tw = npDrawn.x + npDrawn.w - tx - 14;

        const char* statusText = state.status.playing
                                     ? "PLAYING NOW"
                                     : (state.status.hasCurrent ? "PAUSED" : "READY");
        const std::string titleUpper = toUpperAscii(cur.title.empty() ? "READY TO PLAY" : cur.title);
        auto titleLines = fonts.hero21.wrap(titleUpper, tw, 2);
        if (titleLines.empty()) titleLines.push_back(titleUpper);

        const int statusH = fonts.bold9.height();
        const int titleLineStep = fonts.hero21.height() + 2;
        const int titleH = (static_cast<int>(titleLines.size()) - 1) * titleLineStep + fonts.hero21.height();
        const int artistH = fonts.light13.height();
        const int gapStatusTitle = 10;
        const int gapTitleArtist = 8;
        const int totalTextH = statusH + gapStatusTitle + titleH + gapTitleArtist + artistH;

        int curY = npDrawn.y + std::max(14, (npDrawn.h - totalTextH) / 2);
        fonts.bold9.draw(r, statusText, tx, curY, kWhite75);
        curY += statusH + gapStatusTitle;

        const int titleTopY = curY;
        for (const auto& line : titleLines) {
            fonts.hero21.draw(r, line, tx, curY, kWhite);
            curY += titleLineStep;
        }
        curY = titleTopY + titleH + gapTitleArtist;
        fonts.light13.draw(r, fonts.light13.fit(cur.artist, tw), tx, curY, kWhite85);
    }
    registerHit(state, npTile, nullptr, "start_now_playing", true, [&state]() {
        state.navigateTo(Page::NowPlaying);
    });

    // Fixed Scaled SVG Hub Tiles
    drawStartIconTile(r, fonts, svgIcons, state, tileRect(0), kMagenta, "start_playlists",
                      "playlists", "playlists", state.playlists.size(), [&state]() {
                          state.navigateTo(Page::Playlists);
                      });

    drawStartIconTile(r, fonts, svgIcons, state, tileRect(1), kEmerald, "start_favourites",
                      "favourites", "favourites", state.likedTracks.size(), [&state]() {
                          state.navigateTo(Page::Favourites);
                      });

    drawStartIconTile(r, fonts, svgIcons, state, tileRect(2), kCyan, "start_search",
                      "search", "search", std::nullopt, [&state]() {
                          state.navigateTo(Page::Search);
                      });

    drawStartIconTile(r, fonts, svgIcons, state, tileRect(4), kCrimson, "start_history",
                      "history", "history", state.historyTracks.size(), [&state]() {
                          state.navigateTo(Page::History);
                      });

    drawStartIconTile(r, fonts, svgIcons, state, tileRect(5), kLime, "start_local",
                      "local", "local", startLocalCount(state), [&controller, &state]() {
                          startLocalScan(controller, state);
                          state.navigateTo(Page::Local);
                      });

    drawStartIconTile(r, fonts, svgIcons, state, tileRect(3), kSteel, "start_shuffle_all",
                      "shuffle", "shuffle all", std::nullopt, [&controller, &state]() {
                          const auto& pool = startCatalogPool(state);
                          if (pool.empty()) return;
                          playTrackListAction(controller, state, pool, true);
                      });
}

// ============================================================================
// PAGE 0B: DEDICATED HOME FEED SCREEN (Non-Scrollable 4x6 Mosaic)
// ============================================================================
void renderFeedPage(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                    PlayerController& controller, MetroUiState& state, int slideX) {
    const int padX = 16;
    const int contentW = kCanvasWidth - 2 * padX;
    const int topY = kStatusBarH + 8;

    SDL_Rect backRect{padX + slideX, kStatusBarH + 14, 36, 36};
    const bool bp = isTagPressed(state, "feed_back");
    drawCircleButton(r, backRect, bp);
    drawBackArrow(r, backRect, bp ? kBlack : kWhite);
    registerHit(state, backRect, nullptr, "feed_back", false, [&state]() {
        state.navigateTo(Page::Start);
    });

    fonts.header42.draw(r, "feed", padX + 48 + slideX,
                        fonts.header42.opticalCenterY(backRect.y, backRect.h), kWhite);

    SDL_Rect refRect{kCanvasWidth - padX - 36 + slideX, kStatusBarH + 14, 36, 36};
    const bool rp = isTagPressed(state, "feed_refresh");
    drawCircleButton(r, refRect, rp);
    drawRefreshIcon(r, refRect, rp ? kBlack : (state.feedLoading ? kCyan : kWhite));
    registerHit(state, refRect, nullptr, "feed_refresh", false, [&controller, &state]() {
        startHomeFeedRefresh(controller, state, true);
    });

    const int gridY = topY + 62;
    const int gridH = (kCanvasHeight - kInAppMiniH) - gridY - 10;
    const int gap = 8;
    const int colW = (contentW - 3 * gap) / 4;
    const int rowH = (gridH - 5 * gap) / 6;

    auto cellRect = [&](int col, int row, int spanC, int spanR) -> SDL_Rect {
        return {
            padX + slideX + col * (colW + gap),
            gridY + row * (rowH + gap),
            spanC * colW + (spanC - 1) * gap,
            spanR * rowH + (spanR - 1) * gap,
        };
    };

    const struct SlotDef {
        int col, row, sc, sr;
        TileSpan span;
        const char* defaultTag;
    } slots[6] = {
        {0, 0, 4, 2, TileSpan::T4x2, "QUICK PICK"},
        {0, 2, 2, 2, TileSpan::T2x2, "TRENDING"},
        {2, 2, 2, 2, TileSpan::T2x2, "NEW RELEASE"},
        {0, 4, 1, 1, TileSpan::T1x1, "QUICK PICK"},
        {1, 4, 1, 1, TileSpan::T1x1, "TRENDING"},
        {2, 4, 2, 1, TileSpan::T2x1, "NEW RELEASE"},
    };
    // Note: in HTML spans = ["tile-4x2", "tile-2x2", "tile-2x2", "tile-1x1", "tile-1x1", "tile-2x1"]
    // Row 0-1: 4x2; Row 2-3: 2x2 + 2x2; Row 4-5: Wait! In HTML 4x6 grid, row 4 has 1x1, 1x1, 2x1 (takes 1 row -> rows 0..4 = 5 rows, or 2 rows for 4x2+2x2+1x1). Using rowH = (gridH - 4*gap)/5 fills cleanly!
    const int rowH5 = (gridH - 4 * gap) / 5;
    auto cellRect5 = [&](int col, int row, int spanC, int spanR) -> SDL_Rect {
        return {
            padX + slideX + col * (colW + gap),
            gridY + row * (rowH5 + gap),
            spanC * colW + (spanC - 1) * gap,
            spanR * rowH5 + (spanR - 1) * gap,
        };
    };
    (void)cellRect;

    std::vector<FeedItem> items = state.feed.curated;
    if (items.empty()) {
        const auto pool = mergedCatalogTracks(state);
        for (size_t i = 0; i < std::min<size_t>(6, pool.size()); ++i) {
            items.push_back({pool[i], slots[i].defaultTag});
        }
    }

    if (items.empty()) {
        const std::string msg = state.feedLoading ? "LOADING HOME FEED..." : "TAP REFRESH TO DISCOVER MUSIC";
        fonts.semi11.draw(r, msg, padX + slideX, gridY + 24, kWhite45);
        return;
    }

    std::vector<Track> feedContext;
    for (const auto& it : items) feedContext.push_back(it.track);
    const auto feedContextPtr = std::make_shared<const std::vector<Track>>(std::move(feedContext));

    for (size_t i = 0; i < std::min<size_t>(6, items.size()); ++i) {
        const SDL_Rect rect = cellRect5(slots[i].col, slots[i].row, slots[i].sc, slots[i].sr);
        drawSongLiveTile(r, fonts, artCache, controller, state, rect, nullptr, items[i].track,
                         slots[i].span, i, false,
                         items[i].tag.empty() ? slots[i].defaultTag : items[i].tag,
                         ContextMode::Default, "", feedContextPtr, false);
    }
}

// ============================================================================
// PAGE 1: NOW PLAYING (Swipe Cover <-> Synced Lyrics, Animated Download Ring)
// ============================================================================
void renderNowPlaying(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                      PlayerController& controller, MetroUiState& state, int slideX) {
    const Track track = currentOrFallbackTrack(state);
    const int padX = 16;
    const int contentW = kCanvasWidth - 2 * padX;
    const int extraY = kCanvasHeight - 640;
    int y = kStatusBarH + 8;

    // Header row
    SDL_Rect backRect{padX + slideX, y, 36, 36};
    const bool bp = isTagPressed(state, "np_back");
    drawCircleButton(r, backRect, bp);
    drawBackArrow(r, backRect, bp ? kBlack : kWhite);
    registerHit(state, backRect, nullptr, "np_back", false, [&state]() {
        state.navigateTo(state.backTarget);
    });

    fonts.light13.draw(r, "NOW PLAYING", padX + 48 + slideX, y + 10, kWhite);

    // Download button / animated ring
    bool isDl = false;
    int dlPct = 0;
    {
        std::lock_guard<std::mutex> lock(state.downloadMutex);
        isDl = state.downloadActive && state.downloadingTrackId == track.id;
        dlPct = std::clamp(static_cast<int>(std::round(state.downloadProgress * 100.0f)), 0, 100);
    }
    const bool savedInLocal = isTrackInLocal(state, track);

    SDL_Rect dlRect{kCanvasWidth - padX - 76 + slideX, y, 36, 36};
    if (isDl) {
        // Compact download: small icon with thin progress bar below (no ring to reduce clutter)
        drawDownloadIcon(r, {dlRect.x + 6, dlRect.y + 4, 24, 24}, kCyan);
        // Thin progress bar at bottom of button rect
        const int barH = 3;
        const int barY = dlRect.y + dlRect.h - barH;
        fillRect(r, {dlRect.x, barY, dlRect.w, barH}, kWhite25);
        const int fillW = static_cast<int>(dlRect.w * (dlPct / 100.0f));
        fillRect(r, {dlRect.x, barY, fillW, barH}, kCyan);
    } else if (savedInLocal) {
        drawDownloadedCheckIcon(r, {dlRect.x + 6, dlRect.y + 6, 24, 24}, kCyan);
    } else {
        drawDownloadIcon(r, {dlRect.x + 6, dlRect.y + 6, 24, 24},
                         isTagPressed(state, "np_download") ? kCyan : kWhite);
        registerHit(state, dlRect, nullptr, "np_download", false, [&controller, &state, track]() {
            startDownloadWithProgress(controller, state, track);
        });
    }

    // Queue button
    SDL_Rect queueBtn{kCanvasWidth - padX - 36 + slideX, y, 36, 36};
    drawQueueListIcon(r, {queueBtn.x + 6, queueBtn.y + 6, 24, 24},
                      isTagPressed(state, "np_queue") ? kCyan : kWhite);
    registerHit(state, queueBtn, nullptr, "np_queue", false, [&state]() {
        state.queueOpen = true;
    });

    y += 46;

    // Center 310x310 Visual Box (Cover <-> Synced Lyrics) - slightly smaller for breathing room
    const int boxSize = std::min(310, contentW);
    SDL_Rect visualRect{padX + (contentW - boxSize) / 2 + slideX, y, boxSize, boxSize};
    state.npSwipeRect = visualRect;

    const float p = state.showLyrics ? 1.0f : 0.0f;
    const SDL_Rect viewport = visualRect;
    const int slide = static_cast<int>(std::round(p * viewport.w));
    SDL_Rect coverRect = viewport;
    coverRect.x -= slide;
    SDL_Rect lyricsRect = viewport;
    lyricsRect.x += viewport.w - slide;

    SDL_RenderSetClipRect(r, &viewport);

    if (p < 1.0f) {
        fillRect(r, coverRect, {23, 23, 23, 255});
        drawCoverArt(r, coverRect, artCache.get(track), track, 0, fonts, false);

        // Bottom-right "SWIPE FOR LYRICS" pill
        const std::string hint = "SWIPE FOR LYRICS";
        const int hw = fonts.bold9.width(hint) + 18;
        SDL_Rect hintRect{coverRect.x + coverRect.w - hw, coverRect.y + coverRect.h - 22, hw, 22};
        fillRect(r, hintRect, {0, 0, 0, 200});
        fonts.bold9.draw(r, hint, hintRect.x + 9, fonts.bold9.opticalCenterY(hintRect.y, hintRect.h, true), kWhite90);

        if (p <= 0.0f) {
            registerHit(state, hintRect, &viewport, "np_toggle_lyrics_badge", false, [&controller, &state, track]() {
                state.setLyricsVisible(true);
                ensureLyricsLoaded(controller, state, track);
            });
        }
    }

    if (p > 0.0f) {
        ensureLyricsLoaded(controller, state, track);
        fillRect(r, lyricsRect, kSurfaceLyrics);
        drawRectOutline(r, lyricsRect, 1, kWhite15);
        fillRect(r, {lyricsRect.x, lyricsRect.y, 2, lyricsRect.h}, kCyan);

        // Lyrics header strip
        SDL_Rect lHdr{lyricsRect.x + 2, lyricsRect.y, lyricsRect.w - 2, 30};
        fillRect(r, {lHdr.x, lHdr.y + lHdr.h - 1, lHdr.w, 1}, {255, 255, 255, 28});
        const int hdrTextY = fonts.bold9.opticalCenterY(lHdr.y, lHdr.h, true);
        fonts.bold9.draw(r, "SYNCED LYRICS — SWIPE FOR COVER", lHdr.x + 12, hdrTextY, kCyan);
        if (p >= 1.0f) {
            registerHit(state, lHdr, &viewport, "np_lyrics_hdr_toggle", false, [&state]() {
                state.setLyricsVisible(false);
            });
        }

        // Romanize toggle: Latin transliteration for Hindi/Arabic/Russian lyrics
        const std::string romLabel = state.lyricsRomanized ? "ROMANIZE ON" : "ROMANIZE";
        const int romW = fonts.bold9.width(romLabel) + 16;
        SDL_Rect romBtn{lHdr.x + lHdr.w - 10 - romW, lHdr.y + 5, romW, 20};
        fillRect(r, romBtn, state.lyricsRomanized ? withAlpha(kCyan, 56) : kBlack);
        drawRectOutline(r, romBtn, 1, state.lyricsRomanized ? kCyan : kWhite45);
        fonts.bold9.draw(r, romLabel, romBtn.x + 8,
                         fonts.bold9.opticalCenterY(romBtn.y, romBtn.h, true),
                         state.lyricsRomanized ? kCyan : kWhite60);
        if (p >= 1.0f) {
            registerHit(state, romBtn, &viewport, "np_lyrics_romanize", false, [&state]() {
                state.lyricsRomanized = !state.lyricsRomanized;
            });
        }

        SDL_Rect lBody{lyricsRect.x + 2, lHdr.y + lHdr.h, lyricsRect.w - 2, lyricsRect.h - lHdr.h - 1};
        SDL_RenderSetClipRect(r, &lBody);

        if (state.lyricsLoading) {
            fonts.semi11.draw(r, "LOADING LYRICS...", lBody.x + 18, lBody.y + 24, kCyan);
            state.lyricsMaxScroll = 0.0f;
        } else if (!state.lyricsData.synced.empty()) {
            const auto& lines = state.lyricsData.synced;
            int activeIdx = 0;
            for (size_t i = 0; i < lines.size(); ++i) {
                if (state.status.positionMs >= lines[i].timestampMs) activeIdx = static_cast<int>(i);
                else break;
            }

            // First measure total height and active Y for auto-scroll
            int ly = 18;
            int activeCenterY = 0;
            struct MeasuredLine {
                int yStart;
                int blockH;
                std::vector<std::string> wrapped;
                bool active;
                int64_t ts;
            };
            std::vector<MeasuredLine> measured;
            measured.reserve(lines.size());
            const int textW = lBody.w - 38;
            for (size_t i = 0; i < lines.size(); ++i) {
                const bool active = static_cast<int>(i) == activeIdx;
                const auto& fnt = active ? fonts.lyricActive24 : fonts.lyricInactive20;
                const int lineStep = active ? 27 : 23;
                const std::string srcText = state.lyricsRomanized
                                                ? transliterateToLatin(lines[i].text)
                                                : lines[i].text;
                auto wrapped = fnt.wrap(srcText, textW, 4);
                if (wrapped.empty()) wrapped.push_back(srcText);
                const int blockH = static_cast<int>(wrapped.size()) * lineStep;
                if (active) activeCenterY = ly + blockH / 2;
                measured.push_back({ly, blockH, std::move(wrapped), active,
                                    lines[i].timestampMs});
                ly += blockH + 14;
            }
            state.lyricsMaxScroll = std::max(0.0f, static_cast<float>(ly + 18 - lBody.h));

            // Smooth auto-scroll to keep active line centered unless user dragged recently
            if (SDL_GetTicks() > state.lyricsUserScrollUntilMs && activeIdx != state.lastAutoScrollLine) {
                state.lastAutoScrollLine = activeIdx;
                const float desired = std::clamp(static_cast<float>(activeCenterY - lBody.h / 2),
                                                 0.0f, state.lyricsMaxScroll);
                state.lyricsScroll = desired;
            }
            state.lyricsScroll = std::clamp(state.lyricsScroll, 0.0f, state.lyricsMaxScroll);
            registerScroll(state, lBody, &state.lyricsScroll, state.lyricsMaxScroll);

            const int scrollOff = static_cast<int>(state.lyricsScroll);
            for (size_t i = 0; i < measured.size(); ++i) {
                const auto& ml = measured[i];
                const int drawY0 = lBody.y + ml.yStart - scrollOff;
                if (drawY0 + ml.blockH < lBody.y || drawY0 > lBody.y + lBody.h) continue;
                const auto& fnt = ml.active ? fonts.lyricActive24 : fonts.lyricInactive20;
                const int lineStep = ml.active ? 27 : 23;
                if (ml.active) {
                    fillRect(r, {lBody.x, drawY0 - 4, lBody.w, ml.blockH + 8}, withAlpha(kCyan, 24));
                    fillRect(r, {lBody.x, drawY0 - 4, 3, ml.blockH + 8}, kCyan);
                }
                const SDL_Color col = ml.active ? kWhite : kWhite55;
                int cy = drawY0;
                for (const auto& wl : ml.wrapped) {
                    fnt.draw(r, wl, lBody.x + 18, cy, col);
                    cy += lineStep;
                }
                SDL_Rect lineHit{lBody.x, drawY0, lBody.w, ml.blockH};
                registerHit(state, lineHit, &lBody, "lyric_" + std::to_string(i), false,
                            [&controller, &state, ts = ml.ts]() {
                                if (state.demoMode) state.status.positionMs = ts;
                                else controller.seek(ts);
                            });
            }
        } else if (!state.lyricsData.plain.empty()) {
            std::istringstream iss(state.lyricsData.plain);
            std::string raw;
            int ly = 16;
            const int textW = lBody.w - 38;
            struct PlainRow {
                int y;
                std::string text;
            };
            std::vector<PlainRow> rows;
            while (std::getline(iss, raw)) {
                if (!raw.empty() && raw.back() == '\r') raw.pop_back();
                if (raw.empty()) {
                    ly += 12;
                    continue;
                }
                const std::string srcText = state.lyricsRomanized ? transliterateToLatin(raw) : raw;
                for (const auto& wl : fonts.lyricInactive20.wrap(srcText, textW, 4)) {
                    rows.push_back({ly, wl});
                    ly += 24;
                }
            }
            state.lyricsMaxScroll = std::max(0.0f, static_cast<float>(ly + 16 - lBody.h));
            state.lyricsScroll = std::clamp(state.lyricsScroll, 0.0f, state.lyricsMaxScroll);
            registerScroll(state, lBody, &state.lyricsScroll, state.lyricsMaxScroll);
            const int scrollOff = static_cast<int>(state.lyricsScroll);
            for (const auto& row : rows) {
                const int dy = lBody.y + row.y - scrollOff;
                if (dy + 24 < lBody.y || dy > lBody.y + lBody.h) continue;
                fonts.lyricInactive20.draw(r, row.text, lBody.x + 18, dy, kWhite75);
            }
        } else {
            fonts.semi11.draw(r, "NO LYRICS AVAILABLE FOR THIS TRACK", lBody.x + 18, lBody.y + 24, kWhite60);
            state.lyricsMaxScroll = 0.0f;
        }

        SDL_RenderSetClipRect(r, &viewport);
    }

    SDL_RenderSetClipRect(r, nullptr);

    y += boxSize + 18 + extraY / 4;

    // Metadata Row + Heart
    SDL_Rect heartRect{kCanvasWidth - padX - 32 + slideX, y + 4, 32, 32};
    const int metaW = heartRect.x - (padX + slideX) - 10;
    fonts.title30.draw(r, fonts.title30.fit(track.title, metaW), padX + slideX, y, kWhite);
    const std::string sub = track.album.empty() ? track.artist : (track.artist + " — " + track.album);
    fonts.body17.draw(r, fonts.body17.fit(sub, metaW), padX + slideX, y + 34, kWhite60);

    const bool liked = state.demoMode
                           ? std::any_of(state.likedTracks.begin(), state.likedTracks.end(),
                                         [&](const Track& t) { return t.id == track.id; })
                           : controller.isLiked(track.id);
    drawHeartIcon(r, heartRect, liked ? kMagenta : kWhite, liked);
    registerHit(state, heartRect, nullptr, "np_heart", false, [&controller, &state, track, liked]() {
        if (state.demoMode) {
            if (liked) {
                state.likedTracks.erase(std::remove_if(state.likedTracks.begin(), state.likedTracks.end(),
                                                       [&](const Track& t) { return t.id == track.id; }),
                                        state.likedTracks.end());
            } else {
                state.likedTracks.insert(state.likedTracks.begin(), track);
            }
        } else {
            controller.setLiked(track.id, !liked);
        }
    });

    y += 70 + extraY / 4;

    // Scrubber Bar + Timestamps
    const int64_t durMs = state.status.durationMs > 0 ? state.status.durationMs : track.durationMs;
    const int64_t posMs = std::clamp<int64_t>(state.status.positionMs, 0, std::max<int64_t>(1, durMs));
    const float pct = durMs > 0 ? std::clamp(static_cast<float>(posMs) / static_cast<float>(durMs), 0.0f, 1.0f) : 0.0f;

    SDL_Rect scrubHit{padX + slideX, y - 6, contentW, 20};
    state.npScrubberRect = scrubHit;
    const int barY = y + 2;
    fillRect(r, {padX + slideX, barY, contentW, 3}, kWhite25);
    const int fillW = static_cast<int>(contentW * pct);
    fillRect(r, {padX + slideX, barY, fillW, 3}, kCyan);
    const int thumbX = std::clamp(padX + slideX + fillW - 6, padX + slideX, padX + slideX + contentW - 12);
    fillRect(r, {thumbX, barY - 4, 12, 12}, kWhite);

    const std::string elStr = formatMinutesSeconds(posMs);
    const std::string remStr = "-" + formatMinutesSeconds(std::max<int64_t>(0, durMs - posMs));
    fonts.light13.draw(r, elStr, padX + slideX, y + 14, kWhite60);
    fonts.light13.draw(r, remStr, padX + slideX + contentW - fonts.light13.width(remStr), y + 14, kWhite60);

    y += 44 + extraY / 4;

    // Transport Controls Row: Shuffle | Prev (48) | Play/Pause (64) | Next (48) | Repeat
    const int rowCenterY = y + 32;
    SDL_Rect shufRect{padX + 4 + slideX, rowCenterY - 14, 28, 28};
    drawShuffleIcon(r, {shufRect.x + 4, shufRect.y + 4, 20, 20}, state.status.shuffle ? kCyan : kWhite60);
    registerHit(state, shufRect, nullptr, "np_shuffle", false, [&controller, &state]() {
        const bool nextVal = !state.status.shuffle;
        state.status.shuffle = nextVal;
        if (!state.demoMode) controller.setShuffle(nextVal);
    });

    SDL_Rect prevRect{padX + 54 + slideX, rowCenterY - 24, 48, 48};
    const bool pp = isTagPressed(state, "np_prev");
    drawCircleButton(r, prevRect, pp);
    drawPrevIcon(r, {prevRect.x + 12, prevRect.y + 12, 24, 24}, pp ? kBlack : kWhite);
    registerHit(state, prevRect, nullptr, "np_prev", false, [&controller, &state]() {
        if (state.demoMode) state.status.positionMs = 0;
        else controller.previous();
    });

    SDL_Rect playRect{(kCanvasWidth - 64) / 2 + slideX, rowCenterY - 32, 64, 64};
    const bool playP = isTagPressed(state, "np_play");
    drawCircleButton(r, playRect, playP);
    if (state.status.playing) {
        drawPauseIcon(r, {playRect.x + 16, playRect.y + 16, 32, 32}, playP ? kBlack : kWhite);
    } else {
        drawPlayIcon(r, {playRect.x + 18, playRect.y + 16, 32, 32}, playP ? kBlack : kWhite);
    }
    registerHit(state, playRect, nullptr, "np_play", false, [&controller, &state]() {
        if (state.demoMode) state.status.playing = !state.status.playing;
        else controller.togglePause();
    });

    SDL_Rect nextRect{kCanvasWidth - padX - 54 - 48 + slideX, rowCenterY - 24, 48, 48};
    const bool np = isTagPressed(state, "np_next");
    drawCircleButton(r, nextRect, np);
    drawNextIcon(r, {nextRect.x + 12, nextRect.y + 12, 24, 24}, np ? kBlack : kWhite);
    registerHit(state, nextRect, nullptr, "np_next", false, [&controller, &state]() {
        if (!state.demoMode) controller.next();
    });

    SDL_Rect repRect{kCanvasWidth - padX - 32 + slideX, rowCenterY - 14, 28, 28};
    const bool repActive = state.status.repeat != "off";
    drawRepeatIcon(r, {repRect.x + 4, repRect.y + 4, 20, 20}, repActive ? kCyan : kWhite60, state.status.repeat == "one");
    registerHit(state, repRect, nullptr, "np_repeat", false, [&controller, &state]() {
        std::string nextMode = "all";
        if (state.status.repeat == "all") {
            nextMode = "one";
        } else if (state.status.repeat == "one") {
            nextMode = "off";
        }
        state.status.repeat = nextMode;
        if (!state.demoMode) controller.setRepeat(nextMode);
    });

    // UP NEXT Footer
    std::string upNextTitle = "END OF QUEUE";
    if (!state.status.queue.empty()) {
        const size_t nextIdx = (state.status.queueIndex + 1) % state.status.queue.size();
        if (state.status.queue.size() > 1 || state.status.repeat == "all") {
            upNextTitle = toUpperAscii(state.status.queue[nextIdx].title);
        }
    }
    const std::string upNextText = "UP NEXT: " + upNextTitle;
    const int upY = kCanvasHeight - 36;
    const std::string fittedUp = fonts.semi11.fit(upNextText, contentW);
    const int uw = fonts.semi11.width(fittedUp);
    SDL_Rect upRect{padX + slideX, upY - 4, contentW, 24};
    fonts.semi11.draw(r, fittedUp, (kCanvasWidth - uw) / 2 + slideX, upY, kWhite60);
    registerHit(state, upRect, nullptr, "np_up_next", false, [&state]() {
        state.queueOpen = true;
    });
}

// ============================================================================
// PAGE 2: SEARCH (Local + YouTube Songs & Search History Tabs)
// ============================================================================
void renderSearchPage(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                      PlayerController& controller, MetroUiState& state, int slideX) {
    drawSubpageHeader(r, fonts, state, "search", Page::Start);
    const int padX = 16;
    const int contentW = kCanvasWidth - 2 * padX;
    int y = kStatusBarH + 62;

    // 2px White-bordered Input Box (54px tall, 3px cyan ring when focused)
    SDL_Rect inputBox{padX + slideX, y, contentW, 54};
    fillRect(r, inputBox, kBlack);
    drawRectOutline(r, inputBox, state.searchFocused ? 3 : 2, state.searchFocused ? kCyan : kWhite);

    const int searchIconX = inputBox.x + inputBox.w - 44;
    const int clearBtnX = searchIconX - 36;
    const int textMaxW = (state.searchQuery.empty() ? searchIconX : clearBtnX) - (inputBox.x + 16);
    const int inputTextY = fonts.body17.opticalCenterY(inputBox.y, inputBox.h);

    if (state.searchQuery.empty()) {
        const std::string ph = state.searchFocused ? "|" : "Search songs or YouTube...";
        fonts.body17.draw(r, fonts.body17.fit(ph, textMaxW), inputBox.x + 16, inputTextY,
                          state.searchFocused ? kCyan : kWhite60);
    } else {
        drawEditableText(r, fonts.body17, state.searchQuery, state.searchEdit, state.searchFocused,
                         inputBox.x + 16, inputTextY, textMaxW, kWhite, state.searchTextScrollPx);
    }

    if (!state.searchQuery.empty()) {
        SDL_Rect clrRect{clearBtnX, inputBox.y + 11, 32, 32};
        drawCloseIcon(r, {clrRect.x + 9, clrRect.y + 9, 14, 14}, kWhite75, 1.8f);
        registerHit(state, clrRect, nullptr, "search_clear", false, [&state]() {
            state.searchQuery.clear();
            setEnd(state.searchEdit, state.searchQuery);
            state.searchTextScrollPx = 0.0f;
            state.searchScroll = 0.0f;
            if (state.searchService) state.searchService->clear();
        });
    }

    SDL_Rect goRect{searchIconX, inputBox.y + 7, 40, 40};
    drawSearchIcon(r, {goRect.x + 9, goRect.y + 9, 22, 22}, kWhite, 2.2f);
    registerHit(state, goRect, nullptr, "search_submit", false, [&state]() {
        state.searchTab = SearchTab::Songs;
        state.searchScroll = 0.0f;
        if (state.searchService && !state.searchQuery.empty()) {
            state.searchService->submit(state.searchQuery);
        }
    });
    const int focusEndX = state.searchQuery.empty() ? searchIconX : clearBtnX;
    registerHit(state, {inputBox.x, inputBox.y, focusEndX - inputBox.x, inputBox.h}, nullptr, "search_focus", false,
                [&state, &fonts, inputBox]() {
        state.searchFocused = true;
        SDL_StartTextInput();
        if (!state.searchQuery.empty()) {
            const int relX = state.curX - (inputBox.x + 16);
            state.searchEdit.caret = state.searchEdit.anchor =
                caretByteFromX(fonts.body17, state.searchQuery, state.searchTextScrollPx, relX);
        }
    });

    y += 66;

    // Tabs: songs | history
    const int songsW = std::max(72, fonts.tab28.width("songs") + 6);
    const int histW = std::max(84, fonts.tab28.width("history") + 6);
    SDL_Rect songsTabRect{padX + slideX, y, songsW, 34};
    SDL_Rect histTabRect{padX + songsW + 18 + slideX, y, histW, 34};
    fonts.tab28.draw(r, "songs", songsTabRect.x, songsTabRect.y,
                     state.searchTab == SearchTab::Songs ? kCyan : kWhite55);
    fonts.tab28.draw(r, "history", histTabRect.x, histTabRect.y,
                     state.searchTab == SearchTab::History ? kCyan : kWhite55);

    registerHit(state, songsTabRect, nullptr, "search_tab_songs", false, [&state]() {
        state.searchTab = SearchTab::Songs;
        state.searchScroll = 0.0f;
    });
    registerHit(state, histTabRect, nullptr, "search_tab_history", false, [&state]() {
        state.searchTab = SearchTab::History;
        state.searchScroll = 0.0f;
    });

    y += 44;

    SDL_Rect scrollRect{padX + slideX, y, contentW, (kCanvasHeight - kInAppMiniH) - y};
    SDL_RenderSetClipRect(r, &scrollRect);

    if (state.searchTab == SearchTab::History) {
        const auto& queries = state.searchHistory;
        if (queries.empty()) {
            fonts.body17.draw(r, "no recent searches yet", scrollRect.x, scrollRect.y + 24, kWhite45);
            SDL_RenderSetClipRect(r, nullptr);
            return;
        }
        MetroGridPlacer placer(scrollRect.x, scrollRect.y - static_cast<int>(state.searchScroll), contentW);
        for (size_t i = 0; i < queries.size(); ++i) {
            const TileSpan span = (i % 3 == 0) ? TileSpan::T4x2 : TileSpan::T2x2;
            const SDL_Rect tile = placer.place(span);
            if (!tileVisible(tile, scrollRect)) continue;
            const std::string tag = "shist_" + std::to_string(i);
            const bool pressed = isTagPressed(state, tag);
            SDL_Rect drawn = applyTilePress(tile, pressed);
            SDL_Color col = lumiaColor(i);
            if (pressed) col = modulateColor(col, 1.08f);
            fillRect(r, drawn, col);
            fonts.bold9.draw(r, "RECENT QUERY", drawn.x + 12, drawn.y + 12, kWhite75);
            fonts.blade24.draw(r, fonts.blade24.fit("\"" + queries[i] + "\"", drawn.w - 24),
                               drawn.x + 12, drawn.y + drawn.h - 36, kWhite);
            const std::string q = queries[i];
            registerHit(state, tile, &scrollRect, tag, true, [&state, q]() {
                state.searchQuery = q;
                setEnd(state.searchEdit, state.searchQuery);
                state.searchTextScrollPx = 0.0f;
                state.searchTab = SearchTab::Songs;
                state.searchScroll = 0.0f;
                if (state.searchService) state.searchService->submit(q);
            });
        }
        const float maxScroll = std::max(0.0f, static_cast<float>(placer.totalHeight() + 24 - scrollRect.h));
        registerScroll(state, scrollRect, &state.searchScroll, maxScroll);
        SDL_RenderSetClipRect(r, nullptr);
        return;
    }

    const resona::search::SearchState emptySearchState{};
    const auto& searchState = state.searchService ? state.searchService->state() : emptySearchState;
    const bool cacheValid =
        state.searchCombined &&
        state.searchCombinedQuery == state.searchQuery &&
        state.searchCombinedResultsVersion == searchState.resultsVersion &&
        state.searchCombinedLibraryRevision == state.lastLibraryRevision &&
        state.searchCombinedLocalCount == state.localTracks.size() &&
        state.searchCombinedDownloadCount == state.downloads.size() &&
        state.searchCombinedCatalogCount == state.catalogTracks.size();

    static constexpr std::array<TileSpan, 6> pattern = {
        TileSpan::T4x2, TileSpan::T2x2, TileSpan::T2x2,
        TileSpan::T1x1, TileSpan::T1x1, TileSpan::T4x2,
    };

    if (!cacheValid) {
        std::vector<Track> combined;
        std::unordered_set<std::string> seen;
        auto appendUnique = [&](const std::vector<Track>& list) {
            for (const auto& t : list) {
                if (!t.id.empty() && seen.insert(t.id).second) combined.push_back(t);
            }
        };
        const auto localPool = mergedLocalTracks(state);
        if (state.searchQuery.empty()) {
            appendUnique(localPool);
            appendUnique(state.catalogTracks);
        } else {
            // Pinned track resolved from an imported single-song URL comes first
            if (state.searchPinnedTrack && state.searchPinnedQuery == state.searchQuery) {
                const Track& pinned = *state.searchPinnedTrack;
                if (!pinned.id.empty() && seen.insert(pinned.id).second) combined.push_back(pinned);
            }
            // Instant local + catalog matches, then remote YouTube results
            const std::string qLow = toLowerAscii(state.searchQuery);
            auto matchesQuery = [&](const Track& t) {
                return toLowerAscii(t.title).find(qLow) != std::string::npos ||
                       toLowerAscii(t.artist).find(qLow) != std::string::npos;
            };
            for (const auto& t : localPool) {
                if (matchesQuery(t) && seen.insert(t.id).second) combined.push_back(t);
            }
            for (const auto& t : state.catalogTracks) {
                if (!t.id.empty() && matchesQuery(t) && seen.insert(t.id).second) combined.push_back(t);
            }
            appendUnique(searchState.songs);
        }

        state.searchCombinedRects.clear();
        state.searchCombinedRects.reserve(combined.size());
        MetroGridPlacer placer(0, 0, contentW);
        for (size_t i = 0; i < combined.size(); ++i) {
            state.searchCombinedRects.push_back(placer.place(pattern[i % pattern.size()]));
        }
        state.searchCombinedHeight = placer.totalHeight();
        state.searchCombined = std::make_shared<const std::vector<Track>>(std::move(combined));
        state.searchCombinedQuery = state.searchQuery;
        state.searchCombinedResultsVersion = searchState.resultsVersion;
        state.searchCombinedLibraryRevision = state.lastLibraryRevision;
        state.searchCombinedLocalCount = state.localTracks.size();
        state.searchCombinedDownloadCount = state.downloads.size();
        state.searchCombinedCatalogCount = state.catalogTracks.size();
    }

    const auto& combined = *state.searchCombined;

    if (searchState.status == resona::search::SearchStatus::Loading && combined.empty()) {
        fonts.body17.draw(r, "searching youtube & local library...", scrollRect.x, scrollRect.y + 24, kCyan);
        SDL_RenderSetClipRect(r, nullptr);
        return;
    }

    if (combined.empty()) {
        fonts.body17.draw(r, fonts.body17.fit("no matching songs found in local or youtube", contentW),
                          scrollRect.x, scrollRect.y + 24, kWhite45);
        SDL_RenderSetClipRect(r, nullptr);
        return;
    }

    const int originY = scrollRect.y - static_cast<int>(state.searchScroll);
    for (size_t i = 0; i < combined.size() && i < state.searchCombinedRects.size(); ++i) {
        SDL_Rect tile = state.searchCombinedRects[i];
        tile.x += scrollRect.x;
        tile.y += originY;
        if (!tileVisible(tile, scrollRect)) continue;
        const TileSpan span = pattern[i % pattern.size()];
        drawSongLiveTile(r, fonts, artCache, controller, state, tile, &scrollRect, combined[i],
                         span, i, true, "", ContextMode::Default, "", state.searchCombined, true);
    }

    const float maxScroll = std::max(0.0f, static_cast<float>(state.searchCombinedHeight + 24 - scrollRect.h));
    registerScroll(state, scrollRect, &state.searchScroll, maxScroll);

    // Load more YouTube continuation results when scrolled near bottom
    if (state.searchService && maxScroll > 0.0f && state.searchScroll >= maxScroll - 120.0f &&
        !searchState.continuationToken.empty() && !searchState.loadingMore) {
        state.searchService->loadMore();
    }

    SDL_RenderSetClipRect(r, nullptr);
}

// ============================================================================
// PAGE 3: PLAYLISTS & PLAYLIST DETAIL
// ============================================================================
void renderPlaylistsPage(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                         MetroUiState& state, int slideX) {
    drawSubpageHeader(r, fonts, state, "playlists", Page::Start);
    const int padX = 16;
    const int contentW = kCanvasWidth - 2 * padX;
    const int y = kStatusBarH + 62;
    SDL_Rect scrollRect{padX + slideX, y, contentW, (kCanvasHeight - kInAppMiniH) - y};
    SDL_RenderSetClipRect(r, &scrollRect);

    MetroGridPlacer placer(scrollRect.x, scrollRect.y - static_cast<int>(state.playlistsScroll), contentW);

    // Tile 1 (2x2): new playlist (#0050EF)
    {
        SDL_Rect tile = placer.place(TileSpan::T2x2);
        const bool p = isTagPressed(state, "pl_new");
        SDL_Rect drawn = applyTilePress(tile, p);
        fillRect(r, drawn, p ? modulateColor(kCobalt, 1.08f) : kCobalt);
        drawPlusIcon(r, {drawn.x + (drawn.w - 44) / 2, drawn.y + (drawn.h - 58) / 2, 44, 44}, kBlack);
        fonts.reg14.draw(r, "new playlist", drawn.x + 12, drawn.y + drawn.h - 26, kWhite);
        registerHit(state, tile, &scrollRect, "pl_new", true, [&state]() {
            openNewPlaylistModal(state);
        });
    }

    // Tile 2 (2x2): import url (#F0A30A)
    {
        SDL_Rect tile = placer.place(TileSpan::T2x2);
        const bool p = isTagPressed(state, "pl_import");
        SDL_Rect drawn = applyTilePress(tile, p);
        fillRect(r, drawn, p ? modulateColor(kAmber, 1.08f) : kAmber);
        drawLinkIcon(r, {drawn.x + (drawn.w - 44) / 2, drawn.y + (drawn.h - 58) / 2, 44, 44}, kBlack);
        fonts.reg14.draw(r, "import url", drawn.x + 12, drawn.y + drawn.h - 26, kWhite);
        registerHit(state, tile, &scrollRect, "pl_import", true, [&state]() {
            openImportUrlModal(state);
        });
    }

    const std::array<TileSpan, 4> spans = {TileSpan::T4x2, TileSpan::T2x2, TileSpan::T2x2, TileSpan::T4x2};
    const auto collagePool = mergedCatalogTracks(state);
    for (size_t i = 0; i < state.playlists.size(); ++i) {
        const auto& pl = state.playlists[i];
        const TileSpan span = spans[i % spans.size()];
        SDL_Rect tile = placer.place(span);
        if (!tileVisible(tile, scrollRect)) continue;
        const std::string tag = "pl_item_" + pl.id;
        const bool p = isTagPressed(state, tag);
        SDL_Rect drawn = applyTilePress(tile, p);
        SDL_Color bg = lumiaColor(i + 2);
        if (p) bg = modulateColor(bg, 1.08f);
        fillRect(r, drawn, bg);

        const auto covers = playlistCollageTracks(pl, state, &collagePool);
        if (span == TileSpan::T4x2) {
            const int cSize = std::min(140, drawn.h - 16);
            drawCollage2x2(r, {drawn.x + 12, drawn.y + (drawn.h - cSize) / 2, cSize, cSize}, covers, artCache, fonts);
            const int tx = drawn.x + 12 + cSize + 12;
            const int tw = drawn.x + drawn.w - tx - 10;
            fonts.hero21.draw(r, fonts.hero21.fit(toUpperAscii(pl.name), tw), tx, drawn.y + drawn.h / 2 - 22, kWhite);
            fonts.reg14.draw(r, std::to_string(pl.trackIds.size()) + " tracks", tx, drawn.y + drawn.h / 2 + 4, kWhite85);
        } else {
            drawCollage2x2(r, {drawn.x + 12, drawn.y + 12, 80, 80}, covers, artCache, fonts);
            const std::string cnt = std::to_string(pl.trackIds.size());
            const int cntW = fonts.reg14.width(cnt);
            fonts.semi14.draw(r, fonts.semi14.fit(toUpperAscii(pl.name), drawn.w - cntW - 28),
                              drawn.x + 12, drawn.y + drawn.h - 26, kWhite);
            fonts.reg14.draw(r, cnt, drawn.x + drawn.w - 12 - cntW, drawn.y + drawn.h - 26, kWhite);
        }

        registerHit(
            state, tile, &scrollRect, tag, true,
            [&state, id = pl.id]() {
                state.playlistDetailScroll = 0.0f;
                state.navigateTo(Page::PlaylistDetail, id);
            },
            [&state, pl]() {
                openPlaylistContextBlade(state, pl);
            });
    }

    const float maxScroll = std::max(0.0f, static_cast<float>(placer.totalHeight() + 24 - scrollRect.h));
    registerScroll(state, scrollRect, &state.playlistsScroll, maxScroll);
    SDL_RenderSetClipRect(r, nullptr);
}

void renderPlaylistDetailPage(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                              PlayerController& controller, MetroUiState& state, int slideX) {
    const Playlist* found = nullptr;
    for (const auto& pl : state.playlists) {
        if (pl.id == state.selectedPlaylistId) {
            found = &pl;
            break;
        }
    }
    if (!found && !state.playlists.empty()) found = &state.playlists.front();

    if (!found) {
        drawSubpageHeader(r, fonts, state, "playlists", Page::Playlists);
        fonts.semi11.draw(r, "NO PLAYLISTS YET", 16 + slideX, kStatusBarH + 90, kWhite45);
        return;
    }

    drawSubpageHeader(r, fonts, state, toLowerAscii(found->name), Page::Playlists);
    std::vector<Track> tracks;
    for (const auto& id : found->trackIds) {
        if (auto t = resolveTrackFromState(state, id)) tracks.push_back(*t);
        else if (auto t2 = controller.track(id)) tracks.push_back(*t2);
    }

    const int yBar = kStatusBarH + 62;
    drawPlayShuffleToolbar(r, fonts, controller, state, yBar, tracks);

    const int padX = 16;
    const int contentW = kCanvasWidth - 2 * padX;
    const int gridY = yBar + 50;
    SDL_Rect scrollRect{padX + slideX, gridY, contentW, (kCanvasHeight - kInAppMiniH) - gridY};
    SDL_RenderSetClipRect(r, &scrollRect);

    if (tracks.empty()) {
        fonts.body17.draw(r, "this playlist is empty — long-press any song to add", scrollRect.x, scrollRect.y + 20, kWhite45);
        SDL_RenderSetClipRect(r, nullptr);
        return;
    }

    const std::array<TileSpan, 6> pattern = {
        TileSpan::T4x2, TileSpan::T2x2, TileSpan::T2x2,
        TileSpan::T1x1, TileSpan::T1x1, TileSpan::T4x2,
    };
    const auto tracksPtr = std::make_shared<const std::vector<Track>>(tracks);
    MetroGridPlacer placer(scrollRect.x, scrollRect.y - static_cast<int>(state.playlistDetailScroll), contentW);
    for (size_t i = 0; i < tracks.size(); ++i) {
        const TileSpan span = pattern[i % pattern.size()];
        const SDL_Rect tile = placer.place(span);
        if (!tileVisible(tile, scrollRect)) continue;
        drawSongLiveTile(r, fonts, artCache, controller, state, tile, &scrollRect, tracks[i],
                         span, i, true, "", ContextMode::PlaylistDetail, found->id, tracksPtr, false);
    }
    const float maxScroll = std::max(0.0f, static_cast<float>(placer.totalHeight() + 24 - scrollRect.h));
    registerScroll(state, scrollRect, &state.playlistDetailScroll, maxScroll);
    SDL_RenderSetClipRect(r, nullptr);
}

// ============================================================================
// PAGE 4: FAVOURITES (Play-count Weighted Mosaic)
// ============================================================================
void renderFavouritesPage(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                          PlayerController& controller, MetroUiState& state, int slideX) {
    drawSubpageHeader(r, fonts, state, "favourites", Page::Start, "HOLD TILE FOR OPTIONS");

    std::vector<Track> favs = state.likedTracks;
    std::sort(favs.begin(), favs.end(), [&](const Track& a, const Track& b) {
        const auto ita = state.playCounts.find(a.id);
        const auto itb = state.playCounts.find(b.id);
        const int ca = ita != state.playCounts.end() ? ita->second : 0;
        const int cb = itb != state.playCounts.end() ? itb->second : 0;
        return ca > cb;
    });

    const int yBar = kStatusBarH + 62;
    drawPlayShuffleToolbar(r, fonts, controller, state, yBar, favs);

    const int padX = 16;
    const int contentW = kCanvasWidth - 2 * padX;
    const int gridY = yBar + 50;
    SDL_Rect scrollRect{padX + slideX, gridY, contentW, (kCanvasHeight - kInAppMiniH) - gridY};
    SDL_RenderSetClipRect(r, &scrollRect);

    if (favs.empty()) {
        fonts.body17.draw(r, fonts.body17.fit("no favourite songs yet — tap the heart in now playing", contentW),
                          scrollRect.x, scrollRect.y + 24, kWhite45);
        SDL_RenderSetClipRect(r, nullptr);
        return;
    }

    const auto favsPtr = std::make_shared<const std::vector<Track>>(favs);
    MetroGridPlacer placer(scrollRect.x, scrollRect.y - static_cast<int>(state.favouritesScroll), contentW);
    for (size_t i = 0; i < favs.size(); ++i) {
        const auto it = state.playCounts.find(favs[i].id);
        const int cnt = it != state.playCounts.end() ? it->second : 0;
        TileSpan span = TileSpan::T1x1;
        if (i == 0 || cnt >= 35) span = TileSpan::T4x2;
        else if (i <= 2 || cnt >= 20) span = TileSpan::T2x2;
        const SDL_Rect tile = placer.place(span);
        if (!tileVisible(tile, scrollRect)) continue;
        drawSongLiveTile(r, fonts, artCache, controller, state, tile, &scrollRect, favs[i],
                         span, i, false, "", ContextMode::Favourites, "", favsPtr, false);
    }
    const float maxScroll = std::max(0.0f, static_cast<float>(placer.totalHeight() + 24 - scrollRect.h));
    registerScroll(state, scrollRect, &state.favouritesScroll, maxScroll);
    SDL_RenderSetClipRect(r, nullptr);
}

// ============================================================================
// PAGE 5: HISTORY
// ============================================================================
void renderHistoryPage(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                       PlayerController& controller, MetroUiState& state, int slideX) {
    drawSubpageHeader(r, fonts, state, "history", Page::Start);

    // Clear history button on top right
    const std::string clrText = "clear history";
    const int clrW = fonts.semi11.width(clrText) + 22;
    SDL_Rect clrBtn{kCanvasWidth - 16 - clrW + slideX, kStatusBarH + 18, clrW, 28};
    const bool cp = isTagPressed(state, "hist_clear");
    fillRect(r, clrBtn, cp ? kWhite : kBlack);
    drawRectOutline(r, clrBtn, 2, kWhite);
    fonts.semi11.draw(r, clrText, clrBtn.x + 11, fonts.semi11.opticalCenterY(clrBtn.y, clrBtn.h), cp ? kBlack : kWhite);
    registerHit(state, clrBtn, nullptr, "hist_clear", false, [&controller, &state]() {
        if (state.demoMode) state.historyTracks.clear();
        else controller.clearPlayHistory();
        state.historyScroll = 0.0f;
    });

    const int padX = 16;
    const int contentW = kCanvasWidth - 2 * padX;
    const int gridY = kStatusBarH + 62;
    SDL_Rect scrollRect{padX + slideX, gridY, contentW, (kCanvasHeight - kInAppMiniH) - gridY};
    SDL_RenderSetClipRect(r, &scrollRect);

    if (state.historyTracks.empty()) {
        fonts.body17.draw(r, "playback history is empty", scrollRect.x, scrollRect.y + 24, kWhite45);
        SDL_RenderSetClipRect(r, nullptr);
        return;
    }

    const std::array<TileSpan, 6> pattern = {
        TileSpan::T4x2, TileSpan::T2x2, TileSpan::T2x2,
        TileSpan::T1x1, TileSpan::T1x1, TileSpan::T4x2,
    };
    const auto historyPtr = std::make_shared<const std::vector<Track>>(state.historyTracks);
    MetroGridPlacer placer(scrollRect.x, scrollRect.y - static_cast<int>(state.historyScroll), contentW);
    for (size_t i = 0; i < state.historyTracks.size(); ++i) {
        const TileSpan span = pattern[i % pattern.size()];
        const SDL_Rect tile = placer.place(span);
        if (!tileVisible(tile, scrollRect)) continue;
        drawSongLiveTile(r, fonts, artCache, controller, state, tile, &scrollRect, state.historyTracks[i],
                         span, i, false, "", ContextMode::History, "", historyPtr, false);
    }
    const float maxScroll = std::max(0.0f, static_cast<float>(placer.totalHeight() + 24 - scrollRect.h));
    registerScroll(state, scrollRect, &state.historyScroll, maxScroll);
    SDL_RenderSetClipRect(r, nullptr);
}

// ============================================================================
// PAGE 6: LOCAL (/MUSIC)
// ============================================================================
void renderLocalPage(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                     PlayerController& controller, MetroUiState& state, int slideX) {
    drawSubpageHeader(r, fonts, state, "local", Page::Start, "/MUSIC");
    const auto locals = mergedLocalTracks(state);

    const int yBar = kStatusBarH + 62;
    drawPlayShuffleToolbar(r, fonts, controller, state, yBar, locals);

    const int padX = 16;
    const int contentW = kCanvasWidth - 2 * padX;
    const int gridY = yBar + 50;
    SDL_Rect scrollRect{padX + slideX, gridY, contentW, (kCanvasHeight - kInAppMiniH) - gridY};
    SDL_RenderSetClipRect(r, &scrollRect);

    if (locals.empty()) {
        fonts.body17.draw(r, "no audio files found in ~/Music", scrollRect.x, scrollRect.y + 24, kWhite45);
        SDL_RenderSetClipRect(r, nullptr);
        return;
    }

    const std::array<TileSpan, 6> pattern = {
        TileSpan::T4x2, TileSpan::T2x2, TileSpan::T2x2,
        TileSpan::T1x1, TileSpan::T1x1, TileSpan::T4x2,
    };
    const auto localsPtr = std::make_shared<const std::vector<Track>>(locals);
    MetroGridPlacer placer(scrollRect.x, scrollRect.y - static_cast<int>(state.localScroll), contentW);
    for (size_t i = 0; i < locals.size(); ++i) {
        const TileSpan span = pattern[i % pattern.size()];
        const SDL_Rect tile = placer.place(span);
        if (!tileVisible(tile, scrollRect)) continue;
        drawSongLiveTile(r, fonts, artCache, controller, state, tile, &scrollRect, locals[i],
                         span, i, false, "", ContextMode::Default, "", localsPtr, false);
    }
    const float maxScroll = std::max(0.0f, static_cast<float>(placer.totalHeight() + 24 - scrollRect.h));
    registerScroll(state, scrollRect, &state.localScroll, maxScroll);
    SDL_RenderSetClipRect(r, nullptr);
}

// ============================================================================
// OVERLAY 1: PLAYBACK QUEUE DRAWER
// ============================================================================
void renderQueueOverlay(SDL_Renderer* r, const MetroFonts& fonts, AlbumArtCache& artCache,
                        PlayerController& controller, MetroUiState& state) {
    SDL_Rect bg{0, kStatusBarH, kCanvasWidth, kCanvasHeight - kStatusBarH};
    fillRect(r, bg, {4, 5, 8, 245});

    // Header
    SDL_Rect backRect{16, kStatusBarH + 14, 36, 36};
    const bool bp = isTagPressed(state, "queue_close");
    drawCircleButton(r, backRect, bp);
    drawBackArrow(r, backRect, bp ? kBlack : kWhite);
    registerHit(state, backRect, nullptr, "queue_close", false, [&state]() {
        state.queueOpen = false;
    });

    fonts.bold9.draw(r, "UP NEXT", 64, kStatusBarH + 11, kCyan);
    fonts.blade24.draw(r, "playback queue", 64, kStatusBarH + 24, kWhite);

    const std::string cntStr = std::to_string(state.status.queue.size()) + " TRACKS";
    fonts.semi11.draw(r, cntStr, kCanvasWidth - 16 - fonts.semi11.width(cntStr),
                      fonts.semi11.opticalCenterY(backRect.y, backRect.h, true), kWhite75);
    fillRect(r, {0, kStatusBarH + 62, kCanvasWidth, 1}, kWhite25);

    SDL_Rect listArea{16, kStatusBarH + 70, kCanvasWidth - 32, kCanvasHeight - (kStatusBarH + 70)};
    SDL_RenderSetClipRect(r, &listArea);

    const int rowH = 62;
    const int gap = 8;
    const int totalH = static_cast<int>(state.status.queue.size()) * (rowH + gap);
    const float maxScroll = std::max(0.0f, static_cast<float>(totalH + 16 - listArea.h));
    state.queueScroll = std::clamp(state.queueScroll, 0.0f, maxScroll);
    registerScroll(state, listArea, &state.queueScroll, maxScroll);

    if (state.status.queue.empty()) {
        fonts.body17.draw(r, "queue is empty", listArea.x, listArea.y + 20, kWhite55);
        SDL_RenderSetClipRect(r, nullptr);
        return;
    }

    const int scrollOff = static_cast<int>(state.queueScroll);
    for (size_t i = 0; i < state.status.queue.size(); ++i) {
        const auto& t = state.status.queue[i];
        const int ry = listArea.y + static_cast<int>(i) * (rowH + gap) - scrollOff;
        if (ry + rowH < listArea.y || ry > listArea.y + listArea.h) continue;

        const bool isCurrent = (i == state.status.queueIndex && state.status.hasCurrent);
        SDL_Rect row{listArea.x, ry, listArea.w, rowH};
        fillRect(r, row, isCurrent ? kCyan : SDL_Color{22, 22, 26, 245});
        if (isCurrent) {
            fillRect(r, {row.x, row.y, 3, row.h}, kWhite);
        }

        SDL_Rect art{row.x + 10, row.y + 9, 44, 44};
        drawCoverArt(r, art, artCache.get(t), t, i, fonts, false);

        const int btnDownX = row.x + row.w - 34;
        const int btnUpX = btnDownX - 28;
        const int tx = art.x + art.w + 12;
        const int tw = btnUpX - tx - 8;

        fonts.semi14.draw(r, fonts.semi14.fit(toUpperAscii(t.title), tw), tx, row.y + 12, kWhite);
        fonts.light13.draw(r, fonts.light13.fit(t.artist, tw), tx, row.y + 33, isCurrent ? kWhite : kWhite85);

        SDL_Rect upBtn{btnUpX, row.y + 19, 24, 24};
        SDL_Rect dnBtn{btnDownX, row.y + 19, 24, 24};
        const bool upPressed = isTagPressed(state, "q_up_" + std::to_string(i));
        const bool dnPressed = isTagPressed(state, "q_dn_" + std::to_string(i));
        if (upPressed) fillRect(r, upBtn, kWhite);
        if (dnPressed) fillRect(r, dnBtn, kWhite);
        drawRectOutline(r, upBtn, 1, upPressed ? kWhite : kWhite45);
        drawRectOutline(r, dnBtn, 1, dnPressed ? kWhite : kWhite45);
        drawUpArrowIcon(r, upBtn, upPressed ? kBlack : (i == 0 ? kWhite35 : kWhite), 1.8f);
        drawDownArrowIcon(r, dnBtn, dnPressed ? kBlack : (i + 1 >= state.status.queue.size() ? kWhite35 : kWhite), 1.8f);

        registerHit(state, {row.x, row.y, btnUpX - row.x - 4, row.h}, &listArea,
                    "q_row_" + std::to_string(i), false, [&controller, &state, i]() {
                        if (!state.demoMode) controller.jumpToQueueIndex(i);
                        else if (i < state.status.queue.size()) {
                            state.status.queueIndex = i;
                            state.status.current = state.status.queue[i];
                            state.status.playing = true;
                        }
                        state.queueOpen = false;
                    });
        registerHit(state, upBtn, &listArea, "q_up_" + std::to_string(i), false, [&controller, &state, i]() {
            if (i == 0) return;
            if (!state.demoMode) controller.moveQueueItem(i, i - 1);
            else {
                std::swap(state.status.queue[i], state.status.queue[i - 1]);
                if (state.status.queueIndex == i) state.status.queueIndex = i - 1;
                else if (state.status.queueIndex == i - 1) state.status.queueIndex = i;
            }
        });
        registerHit(state, dnBtn, &listArea, "q_dn_" + std::to_string(i), false, [&controller, &state, i]() {
            if (i + 1 >= state.status.queue.size()) return;
            if (!state.demoMode) controller.moveQueueItem(i, i + 1);
            else {
                std::swap(state.status.queue[i], state.status.queue[i + 1]);
                if (state.status.queueIndex == i) state.status.queueIndex = i + 1;
                else if (state.status.queueIndex == i + 1) state.status.queueIndex = i;
            }
        });
    }

    SDL_RenderSetClipRect(r, nullptr);
}

// ============================================================================
// OVERLAY 2: LONG-PRESS PURE WHITE METRO CONTEXT BLADE
// ============================================================================
void renderContextBlade(SDL_Renderer* r, const MetroFonts& fonts, PlayerController& controller, MetroUiState& state) {
    // Backdrop click closes blade
    SDL_Rect fullScreen{0, 0, kCanvasWidth, kCanvasHeight};
    fillRect(r, fullScreen, {0, 0, 0, 128});

    struct ActionItem {
        std::string label;
        bool danger = false;
        std::function<void()> fn;
    };
    std::vector<ActionItem> actions;
    std::string headerText;

    if (state.contextKind == ContextKind::Track) {
        const Track t = state.contextTrack;
        headerText = toUpperAscii(t.title) + " — " + toUpperAscii(t.artist);
        const bool inLocal = isTrackInLocal(state, t);

        actions.push_back({"play next", false, [&controller, &state, t]() {
            if (state.demoMode) {
                state.status.queue.insert(
                    state.status.queue.begin() + std::min(state.status.queueIndex + 1, state.status.queue.size()), t);
            } else {
                controller.playNext(t);
            }
        }});
        actions.push_back({"add to queue", false, [&controller, &state, t]() {
            if (state.demoMode) state.status.queue.push_back(t);
            else controller.enqueue(t);
        }});
        actions.push_back({"add to playlist", false, [&state, t]() {
            openAddToPlaylistModal(state, t.id);
        }});
        actions.push_back({inLocal ? "saved in /music" : "download offline", false, [&controller, &state, t, inLocal]() {
            if (!inLocal) startDownloadWithProgress(controller, state, t);
        }});

        if (state.contextMode == ContextMode::Favourites) {
            actions.push_back({"remove from favourites", true, [&controller, &state, t]() {
                if (state.demoMode) {
                    state.likedTracks.erase(std::remove_if(state.likedTracks.begin(), state.likedTracks.end(),
                                                           [&](const Track& x) { return x.id == t.id; }),
                                            state.likedTracks.end());
                } else {
                    controller.setLiked(t.id, false);
                }
            }});
        } else if (state.contextMode == ContextMode::History) {
            actions.push_back({"remove from history", true, [&controller, &state, t]() {
                if (state.demoMode) {
                    state.historyTracks.erase(std::remove_if(state.historyTracks.begin(), state.historyTracks.end(),
                                                             [&](const Track& x) { return x.id == t.id; }),
                                              state.historyTracks.end());
                } else {
                    controller.removePlayHistory(t.id);
                }
            }});
        } else if (state.contextMode == ContextMode::PlaylistDetail && !state.contextExtraPlaylistId.empty()) {
            const std::string plId = state.contextExtraPlaylistId;
            actions.push_back({"remove from playlist", true, [&controller, &state, plId, t]() {
                if (state.demoMode) {
                    for (auto& pl : state.playlists) {
                        if (pl.id == plId) {
                            pl.trackIds.erase(std::remove(pl.trackIds.begin(), pl.trackIds.end(), t.id), pl.trackIds.end());
                        }
                    }
                } else {
                    controller.removeFromPlaylist(plId, t.id);
                }
            }});
        }
    } else if (state.contextKind == ContextKind::Playlist) {
        const Playlist pl = state.contextPlaylist;
        headerText = toUpperAscii(pl.name) + " — " + std::to_string(pl.trackIds.size()) + " TRACKS";
        actions.push_back({"play playlist", false, [&controller, &state, pl]() {
            std::vector<Track> tracks;
            for (const auto& id : pl.trackIds) {
                if (auto t = resolveTrackFromState(state, id)) tracks.push_back(*t);
                else if (auto t2 = controller.track(id)) tracks.push_back(*t2);
            }
            playTrackListAction(controller, state, tracks, false);
        }});
        actions.push_back({"shuffle playlist", false, [&controller, &state, pl]() {
            std::vector<Track> tracks;
            for (const auto& id : pl.trackIds) {
                if (auto t = resolveTrackFromState(state, id)) tracks.push_back(*t);
                else if (auto t2 = controller.track(id)) tracks.push_back(*t2);
            }
            playTrackListAction(controller, state, tracks, true);
        }});
        actions.push_back({"delete playlist", true, [&controller, &state, pl]() {
            if (state.demoMode) {
                state.playlists.erase(std::remove_if(state.playlists.begin(), state.playlists.end(),
                                                     [&](const Playlist& p) { return p.id == pl.id; }),
                                      state.playlists.end());
            } else {
                controller.deletePlaylist(pl.id);
            }
        }});
    }

    const int rowH = 46;
    const int bladeH = 52 + static_cast<int>(actions.size()) * rowH + 14;
    const int bladeY = (kCanvasHeight - bladeH) / 2;
    SDL_Rect blade{0, bladeY, kCanvasWidth, bladeH};

    // Register backdrop dismissal outside blade
    registerHit(state, {0, 0, kCanvasWidth, bladeY}, nullptr, "ctx_dismiss_top", false, [&state]() {
        state.contextKind = ContextKind::None;
    });
    registerHit(state, {0, bladeY + bladeH, kCanvasWidth, kCanvasHeight - (bladeY + bladeH)}, nullptr,
                "ctx_dismiss_bot", false, [&state]() {
                    state.contextKind = ContextKind::None;
                });

    fillRect(r, blade, kWhite);
    fillRect(r, {0, blade.y, kCanvasWidth, 2}, kCyan);
    fonts.semi11.draw(r, fonts.semi11.fit(headerText, kCanvasWidth - 48), 24, blade.y + 15, kNeutral500);
    fillRect(r, {24, blade.y + 39, kCanvasWidth - 48, 1}, kNeutral200);

    int ay = blade.y + 48;
    for (size_t i = 0; i < actions.size(); ++i) {
        SDL_Rect actRect{20, ay, kCanvasWidth - 40, rowH};
        const std::string tag = "ctx_act_" + std::to_string(i);
        const bool p = isTagPressed(state, tag);
        if (actions[i].danger && p) fillRect(r, actRect, kCrimson);
        const SDL_Color col = actions[i].danger ? (p ? kWhite : kCrimson) : (p ? kCyan : kBlack);
        fonts.blade24.draw(r, actions[i].label, 24, fonts.blade24.opticalCenterY(ay, rowH), col);
        registerHit(state, actRect, nullptr, tag, false, [&state, fn = actions[i].fn]() {
            state.contextKind = ContextKind::None;
            fn();
        });
        ay += rowH;
    }
}

// ============================================================================
// OVERLAY 3: METRO MODALS (New Playlist / Import URL / Add to Playlist)
// ============================================================================
void renderMetroModal(SDL_Renderer* r, const MetroFonts& fonts, PlayerController& controller, MetroUiState& state) {
    SDL_Rect overlay{0, kStatusBarH, kCanvasWidth, kCanvasHeight - kStatusBarH};
    fillRect(r, overlay, {0, 0, 0, 217});

    const int padX = 16;
    const int boxW = kCanvasWidth - 2 * padX;
    const int boxX = padX;
    const int boxY = kStatusBarH + 64;
    const int boxH = (state.modal == ModalKind::AddToPlaylist) ? 340 : 210;
    SDL_Rect box{boxX, boxY, boxW, boxH};

    // Click outside box closes modal (unless importing)
    registerHit(state, {0, kStatusBarH, kCanvasWidth, boxY - kStatusBarH}, nullptr, "modal_bg_top", false, [&state]() {
        if (!state.modalImporting) {
            state.modal = ModalKind::None;
            SDL_StopTextInput();
        }
    });
    registerHit(state, {0, boxY + boxH, kCanvasWidth, kCanvasHeight - (boxY + boxH)}, nullptr, "modal_bg_bot", false, [&state]() {
        if (!state.modalImporting) {
            state.modal = ModalKind::None;
            SDL_StopTextInput();
        }
    });

    fillRect(r, box, kSurfaceModal);
    drawRectOutline(r, box, 2, kWhite);

    std::string title = "new playlist";
    std::string subtitle = "create a sharp-edged metro live tile playlist";
    if (state.modal == ModalKind::ImportUrl) {
        title = "import url";
        subtitle = "paste a youtube song or playlist link";
    } else if (state.modal == ModalKind::AddToPlaylist) {
        title = "add to playlist";
        subtitle = "select destination playlist tile";
    }

    fonts.blade24.draw(r, title, box.x + 20, box.y + 16, kWhite);
    fonts.light13.draw(r, fonts.light13.fit(subtitle, box.w - 40), box.x + 20, box.y + 48, kWhite60);

    if (isTextModal(state.modal)) {
        SDL_Rect input{box.x + 20, box.y + 78, box.w - 40, 40};
        fillRect(r, input, kBlack);
        drawRectOutline(r, input, 2, kWhite);

        const int inTextY = fonts.reg14.opticalCenterY(input.y, input.h);
        if (state.modalInput.empty()) {
            fonts.reg14.draw(r, "|", input.x + 12, inTextY, kCyan);
        } else {
            drawEditableText(r, fonts.reg14, state.modalInput, state.modalEdit, true,
                             input.x + 12, inTextY, input.w - 24, kWhite, state.modalTextScrollPx);
        }
        registerHit(state, input, nullptr, "modal_input", false, [&state, &fonts, input]() {
            if (!state.modalInput.empty()) {
                const int relX = state.curX - (input.x + 12);
                state.modalEdit.caret = state.modalEdit.anchor =
                    caretByteFromX(fonts.reg14, state.modalInput, state.modalTextScrollPx, relX);
            }
        });

        if (!state.modalError.empty()) {
            fonts.semi11.draw(r, fonts.semi11.fit(state.modalError, box.w - 40), box.x + 20, box.y + 122, kCrimson);
        } else if (state.modalImporting) {
            fonts.semi11.draw(r, "RESOLVING YOUTUBE LINK...", box.x + 20, box.y + 122, kAmber);
        }

        const int btnW = (box.w - 52) / 2;
        SDL_Rect okBtn{box.x + 20, box.y + box.h - 56, btnW, 36};
        SDL_Rect cancelBtn{box.x + 32 + btnW, box.y + box.h - 56, btnW, 36};

        const SDL_Color okBg = (state.modal == ModalKind::NewPlaylist) ? kCyan : kAmber;
        const SDL_Color okFg = (state.modal == ModalKind::NewPlaylist) ? kWhite : kBlack;
        fillRect(r, okBtn, okBg);
        const std::string okLabel = (state.modal == ModalKind::NewPlaylist) ? "create"
                                    : (state.modalImporting ? "resolving..." : "import");
        fonts.semi14.draw(r, okLabel, okBtn.x + (okBtn.w - fonts.semi14.width(okLabel)) / 2,
                          fonts.semi14.opticalCenterY(okBtn.y, okBtn.h), okFg);

        drawRectOutline(r, cancelBtn, 1, kWhite75);
        fonts.reg14.draw(r, "cancel", cancelBtn.x + (cancelBtn.w - fonts.reg14.width("cancel")) / 2,
                         fonts.reg14.opticalCenterY(cancelBtn.y, cancelBtn.h), kWhite);

        registerHit(state, okBtn, nullptr, "modal_confirm", false, [&controller, &state]() {
            if (state.modal == ModalKind::NewPlaylist) {
                std::string name = state.modalInput;
                while (!name.empty() && name.front() == ' ') name.erase(name.begin());
                while (!name.empty() && name.back() == ' ') name.pop_back();
                if (name.empty()) {
                    state.modalError = "Enter a playlist title";
                    return;
                }
                if (state.demoMode) {
                    Playlist pl;
                    pl.id = "pl:" + std::to_string(SDL_GetTicks());
                    pl.name = toUpperAscii(name);
                    if (!state.status.current.id.empty()) pl.trackIds.push_back(state.status.current.id);
                    state.playlists.insert(state.playlists.begin(), pl);
                } else {
                    controller.createPlaylist(name);
                }
                state.modal = ModalKind::None;
                SDL_StopTextInput();
            } else if (state.modal == ModalKind::ImportUrl && !state.modalImporting) {
                if (state.modalInput.empty()) {
                    state.modalError = "Paste a YouTube song or playlist link";
                    return;
                }
                startUrlImport(controller, state, state.modalInput);
            }
        });
        registerHit(state, cancelBtn, nullptr, "modal_cancel", false, [&state]() {
            if (!state.modalImporting) {
                state.modal = ModalKind::None;
                SDL_StopTextInput();
            }
        });
    } else if (state.modal == ModalKind::AddToPlaylist) {
        SDL_Rect listRect{box.x + 20, box.y + 78, box.w - 40, box.h - 144};
        SDL_RenderSetClipRect(r, &listRect);
        if (state.playlists.empty()) {
            fonts.semi11.draw(r, "NO PLAYLISTS YET", listRect.x, listRect.y + 12, kWhite45);
        } else {
            const int rowH = 44;
            const int gap = 8;
            const int totalH = static_cast<int>(state.playlists.size()) * (rowH + gap);
            const float maxS = std::max(0.0f, static_cast<float>(totalH - listRect.h));
            state.modalListScroll = std::clamp(state.modalListScroll, 0.0f, maxS);
            registerScroll(state, listRect, &state.modalListScroll, maxS);

            for (size_t i = 0; i < state.playlists.size(); ++i) {
                const auto& pl = state.playlists[i];
                const int ry = listRect.y + static_cast<int>(i) * (rowH + gap) - static_cast<int>(state.modalListScroll);
                if (ry + rowH < listRect.y || ry > listRect.y + listRect.h) continue;
                SDL_Rect pRow{listRect.x, ry, listRect.w, rowH};
                fillRect(r, pRow, lumiaColor(i + 2));
                fonts.semi14.draw(r, fonts.semi14.fit(toUpperAscii(pl.name), pRow.w - 90), pRow.x + 12, pRow.y + 13, kWhite);
                const std::string cnt = std::to_string(pl.trackIds.size()) + " tracks";
                fonts.light13.draw(r, cnt, pRow.x + pRow.w - 12 - fonts.light13.width(cnt), pRow.y + 13, kWhite);
                registerHit(state, pRow, &listRect, "modal_pick_pl_" + std::to_string(i), false, [&controller, &state, pl]() {
                    if (state.demoMode) {
                        for (auto& p : state.playlists) {
                            if (p.id == pl.id && std::find(p.trackIds.begin(), p.trackIds.end(), state.modalTargetTrackId) == p.trackIds.end()) {
                                p.trackIds.push_back(state.modalTargetTrackId);
                            }
                        }
                    } else {
                        controller.addToPlaylist(pl.id, state.modalTargetTrackId);
                    }
                    state.modal = ModalKind::None;
                });
            }
        }
        SDL_RenderSetClipRect(r, nullptr);

        SDL_Rect cancelBtn{box.x + 20, box.y + box.h - 52, box.w - 40, 36};
        drawRectOutline(r, cancelBtn, 1, kWhite75);
        fonts.reg14.draw(r, "cancel", cancelBtn.x + (cancelBtn.w - fonts.reg14.width("cancel")) / 2,
                         fonts.reg14.opticalCenterY(cancelBtn.y, cancelBtn.h), kWhite);
        registerHit(state, cancelBtn, nullptr, "modal_cancel", false, [&state]() {
            state.modal = ModalKind::None;
        });
    }
}

void renderMainViewportContent(SDL_Renderer* r, const MetroFonts& fonts, MetroSvgIcons& svgIcons,
                               AlbumArtCache& artCache, PlayerController& controller,
                               MetroUiState& state, int yOffset) {
    (void)yOffset;
    const int slideX = static_cast<int>(std::round(pageSlideOffsetX(state)));

    switch (state.currentPage) {
        case Page::Start:
            renderStartHub(r, fonts, svgIcons, artCache, controller, state, slideX);
            break;
        case Page::Feed:
            renderFeedPage(r, fonts, artCache, controller, state, slideX);
            break;
        case Page::NowPlaying:
            renderNowPlaying(r, fonts, artCache, controller, state, slideX);
            break;
        case Page::Search:
            renderSearchPage(r, fonts, artCache, controller, state, slideX);
            break;
        case Page::Playlists:
            renderPlaylistsPage(r, fonts, artCache, state, slideX);
            break;
        case Page::PlaylistDetail:
            renderPlaylistDetailPage(r, fonts, artCache, controller, state, slideX);
            break;
        case Page::Favourites:
            renderFavouritesPage(r, fonts, artCache, controller, state, slideX);
            break;
        case Page::History:
            renderHistoryPage(r, fonts, artCache, controller, state, slideX);
            break;
        case Page::Local:
            renderLocalPage(r, fonts, artCache, controller, state, slideX);
            break;
    }

    renderInAppMiniplayer(r, fonts, artCache, controller, state);
}

}  // namespace

// ============================================================================
// PUBLIC API
// ============================================================================

void renderMetroApp(SDL_Renderer* r, SDL_Texture*& tiltTarget, const MetroFonts& fonts,
                    MetroSvgIcons& svgIcons, AlbumArtCache& artCache, PlayerController& controller,
                    MetroUiState& state) {
    state.hits.clear();
    state.scrollZones.clear();

    fillRect(r, {0, 0, kCanvasWidth, kCanvasHeight}, kBlack);

    const bool contextOpen = (state.contextKind != ContextKind::None);
    const bool useSnapshot = contextOpen || state.queueOpen;
    if (useSnapshot) {
        if (!tiltTarget) {
            tiltTarget = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
                                           kCanvasWidth, kCanvasHeight);
            if (tiltTarget) SDL_SetTextureBlendMode(tiltTarget, SDL_BLENDMODE_BLEND);
        }
        if (tiltTarget) {
            SDL_Texture* prevTarget = SDL_GetRenderTarget(r);
            SDL_SetRenderTarget(r, tiltTarget);
            fillRect(r, {0, 0, kCanvasWidth, kCanvasHeight}, kBlack);
            renderMainViewportContent(r, fonts, svgIcons, artCache, controller, state, 0);
            SDL_SetRenderTarget(r, prevTarget);

            // Clear hits from background so obscured viewport cannot be clicked while overlay is open
            state.hits.clear();
            state.scrollZones.clear();

            if (contextOpen) {
                // Draw scaled-back viewport at 0.93 scale & 35% opacity
                const int tw = static_cast<int>(kCanvasWidth * 0.93f);
                const int th = static_cast<int>(kCanvasHeight * 0.93f);
                SDL_Rect dst{(kCanvasWidth - tw) / 2, (kCanvasHeight - th) / 2, tw, th};
                SDL_SetTextureAlphaMod(tiltTarget, 90);
                SDL_SetTextureColorMod(tiltTarget, 185, 185, 185);
                SDL_RenderCopy(r, tiltTarget, nullptr, &dst);
            } else {
                // Soft diffused blur-like dim underneath ~96% Queue Drawer backdrop
                SDL_SetTextureColorMod(tiltTarget, 145, 145, 145);
                SDL_SetTextureAlphaMod(tiltTarget, 42);
                const int offsets[5][2] = {{-6, -6}, {6, -6}, {-6, 6}, {6, 6}, {0, 0}};
                for (const auto& off : offsets) {
                    SDL_Rect dst{off[0] - 4, off[1] - 4, kCanvasWidth + 8, kCanvasHeight + 8};
                    SDL_RenderCopy(r, tiltTarget, nullptr, &dst);
                }
            }
            SDL_SetTextureAlphaMod(tiltTarget, 255);
            SDL_SetTextureColorMod(tiltTarget, 255, 255, 255);
        } else {
            renderMainViewportContent(r, fonts, svgIcons, artCache, controller, state, 0);
        }
    } else {
        renderMainViewportContent(r, fonts, svgIcons, artCache, controller, state, 0);
    }

    if (state.queueOpen) {
        state.hits.clear();
        state.scrollZones.clear();
        renderQueueOverlay(r, fonts, artCache, controller, state);
    }

    if (contextOpen) {
        renderContextBlade(r, fonts, controller, state);
    }

    if (state.modal != ModalKind::None) {
        state.hits.clear();
        state.scrollZones.clear();
        renderMetroModal(r, fonts, controller, state);
    }

    drawRectOutline(r, {0, 0, kCanvasWidth, kCanvasHeight}, 2, kChassisBorder);
}

void renderOmnitrixMiniPopup(SDL_Renderer* r, int winW, int winH, const MetroFonts& fonts,
                             PlayerController& controller, MetroUiState& state) {
    state.hits.clear();
    state.scrollZones.clear();

    const int cardW = std::min(kMiniWidth, winW);
    const int cardH = std::min(kMiniHeight, winH);
    const int x = (winW - cardW) / 2;
    const int y = (winH - cardH) / 2;
    SDL_Rect card{x, y, cardW, cardH};

    const bool playing = state.status.playing;
    const SDL_Color borderCol = playing ? kCyan : kBorderMuted;

    // Sharp 0px Lumia popup surface
    fillRect(r, card, kSurfaceOmni);
    drawRectOutline(r, card, 2, borderCol);

    // Top Header Strip
    SDL_Rect expBtn{x + cardW - 56, y + 7, 22, 22};
    SDL_Rect clsBtn{x + cardW - 30, y + 7, 22, 22};
    fillRect(r, {x + 14, y + 14, 8, 8}, playing ? kLime : kMutedGrey);
    fonts.bold9.draw(r, "OMNITRIX MINI", x + 28, fonts.bold9.opticalCenterY(expBtn.y, expBtn.h, true), kWhite75);
    drawExpandIcon(r, {expBtn.x + 3, expBtn.y + 3, 16, 16},
                   isTagPressed(state, "omni_expand") ? kCyan : kWhite75);
    drawCloseIcon(r, {clsBtn.x + 3, clsBtn.y + 3, 16, 16},
                  isTagPressed(state, "omni_close") ? kCrimson : kWhite75, 2.0f);

    registerHit(state, expBtn, nullptr, "omni_expand", false, [&state]() {
        state.isMiniPlayer = false;
        state.backgrounded = false;
    });
    registerHit(state, clsBtn, nullptr, "omni_close", false, [&state]() {
        state.isMiniPlayer = false;
        state.hiddenToTray = false;
        state.quitRequested = true;
    });

    // Middle Row: Hourglass Box + Title/Artist + Prev / Play / Next
    SDL_Rect artBox{x + 14, y + 36, 48, 48};
    fillRect(r, artBox, kOmniArtBg);
    drawRectOutline(r, artBox, 1, {255, 255, 255, 26});
    drawOmnitrixHourglass(r, artBox.x + 24.0f, artBox.y + 24.0f, 15.0f, playing ? kLime : kWhite45);
    registerHit(state, artBox, nullptr, "omni_art_expand", false, [&state]() {
        state.isMiniPlayer = false;
        state.backgrounded = false;
    });

    const int nextX = x + cardW - 14 - 32;
    const int playX = nextX - 8 - 36;
    const int prevX = playX - 8 - 32;

    const Track cur = currentOrFallbackTrack(state);
    const int tx = artBox.x + artBox.w + 12;
    const int tw = prevX - tx - 10;
    fonts.semi14.draw(r, fonts.semi14.fit(toUpperAscii(cur.title), tw), tx, y + 40, kWhite);
    fonts.semi11.draw(r, fonts.semi11.fit(toUpperAscii(cur.artist), tw), tx, y + 60, kWhite60);

    // Controls
    SDL_Rect prevRect{prevX, y + 44, 32, 32};
    const bool pp = isTagPressed(state, "omni_prev");
    drawCircleButton(r, prevRect, pp);
    drawPrevIcon(r, {prevRect.x + 8, prevRect.y + 8, 16, 16}, pp ? kBlack : kWhite);
    registerHit(state, prevRect, nullptr, "omni_prev", false, [&controller, &state]() {
        if (state.demoMode) state.status.positionMs = 0;
        else controller.previous();
    });

    SDL_Rect playRect{playX, y + 42, 36, 36};
    const float pcx = playRect.x + playRect.w * 0.5f;
    const float pcy = playRect.y + playRect.h * 0.5f;
    const bool playPressed = isTagPressed(state, "omni_play");
    if (playing) {
        fillCircleAA(r, pcx, pcy, playPressed ? 16.5f : 18.0f, kCyan);
        drawPauseIcon(r, {playRect.x + 9, playRect.y + 9, 18, 18}, kWhite);
    } else {
        drawRingAA(r, pcx, pcy, 16.0f, 18.0f, kWhite75);
        drawPlayIcon(r, {playRect.x + 10, playRect.y + 9, 18, 18}, kWhite);
    }
    registerHit(state, playRect, nullptr, "omni_play", false, [&controller, &state]() {
        if (state.demoMode) state.status.playing = !state.status.playing;
        else controller.togglePause();
    });

    SDL_Rect nextRect{nextX, y + 44, 32, 32};
    const bool np = isTagPressed(state, "omni_next");
    drawCircleButton(r, nextRect, np);
    drawNextIcon(r, {nextRect.x + 8, nextRect.y + 8, 16, 16}, np ? kBlack : kWhite);
    registerHit(state, nextRect, nullptr, "omni_next", false, [&controller, &state]() {
        if (!state.demoMode) controller.next();
    });

    // Bottom 3px progress track
    SDL_Rect progBg{x + 14, y + cardH - 16, cardW - 28, 3};
    state.miniPopupSeekRect = {progBg.x, progBg.y - 6, progBg.w, 16};
    fillRect(r, progBg, kWhite15);
    const int64_t dur = state.status.durationMs > 0 ? state.status.durationMs : cur.durationMs;
    float frac = dur > 0 ? std::clamp(static_cast<float>(state.status.positionMs) / static_cast<float>(dur), 0.0f, 1.0f) : 0.0f;
    if (state.demoMode && dur <= 0) frac = 0.38f;
    fillRect(r, {progBg.x, progBg.y, static_cast<int>(progBg.w * frac), 3}, kCyan);
}

void startHomeFeedRefresh(PlayerController& controller, MetroUiState& state, bool showRefreshToast) {
    (void)showRefreshToast;
    if (state.feedLoading || state.demoMode) {
        if (state.demoMode && showRefreshToast) {
            std::reverse(state.feed.curated.begin(), state.feed.curated.end());
        }
        return;
    }
    state.feedLoading = true;
    state.feedFuture = std::async(std::launch::async, [&controller]() {
        return controller.getHomeFeed();
    });
}

void startLocalScan(PlayerController& controller, MetroUiState& state) {
    if (state.demoMode || state.scanLoading) return;
    state.scanLoading = true;
    state.scanFuture = std::async(std::launch::async, [&controller]() {
        return controller.scan({Paths().musicDir()});
    });
}

void startDownloadWithProgress(PlayerController& controller, MetroUiState& state, const Track& track) {
    if (track.id.empty()) return;
    if (isTrackInLocal(state, track)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state.downloadMutex);
        if (state.downloadActive) {
            return;
        }
        state.downloadActive = true;
        state.downloadingTrackId = track.id;
        state.downloadProgress = 0.0f;
        state.downloadFinishedMsg.clear();
        state.downloadErrorMsg.clear();
    }

    if (state.demoMode) {
        std::thread([&state, id = track.id]() {
            for (int p = 10; p <= 100; p += 10) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                std::lock_guard<std::mutex> lock(state.downloadMutex);
                state.downloadProgress = static_cast<float>(p) / 100.0f;
            }
            std::lock_guard<std::mutex> lock(state.downloadMutex);
            state.downloadActive = false;
            state.downloadFinishedMsg = id;
        }).detach();
        return;
    }

    std::thread([&controller, &state, track]() {
        try {
            controller.download(track.id, [&state](float frac) {
                std::lock_guard<std::mutex> lock(state.downloadMutex);
                state.downloadProgress = frac;
            });
            std::lock_guard<std::mutex> lock(state.downloadMutex);
            state.downloadActive = false;
            state.downloadFinishedMsg = track.id;
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lock(state.downloadMutex);
            state.downloadActive = false;
            state.downloadErrorMsg = e.what();
        }
    }).detach();
}

void ensureLyricsLoaded(PlayerController& controller, MetroUiState& state, const Track& track) {
    if (track.id.empty() || state.lyricsTrackId == track.id || state.lyricsLoading) return;
    state.lyricsTrackId = track.id;
    state.lyricsData = {};
    state.lyricsScroll = 0.0f;
    state.lastAutoScrollLine = -1;

    if (state.demoMode) {
        state.lyricsData.cached = true;
        state.lyricsData.synced = {
            {0, "Engines humming under sodium lights"},
            {28000, "Chrome reflections on the wet asphalt"},
            {62000, "Midnight transit through the neon haze"},
            {98000, "Redline pulse in the dashboard glow"},
            {135000, "No turning back from the outer ring"},
            {175000, "Analog echoes in the static air"},
            {212000, "Horizon breaking at four in the morning"},
        };
        return;
    }

    state.lyricsLoading = true;
    state.lyricsFuture = std::async(std::launch::async, [&controller, track]() {
        return std::make_pair(track.id, controller.getLyrics(track));
    });
}

void startUrlImport(PlayerController& controller, MetroUiState& state, const std::string& url) {
    state.modalError.clear();

    const size_t first = url.find_first_not_of(" \t\r\n");
    const size_t last = url.find_last_not_of(" \t\r\n");
    const std::string trimmed = first == std::string::npos ? std::string() : url.substr(first, last - first + 1);
    const auto videoId = extractVideoId(trimmed);
    const bool bareVideoId = videoId.has_value() && trimmed.size() == 11 && *videoId == trimmed;
    const bool isPlaylist = extractPlaylistId(trimmed).has_value() && !bareVideoId;

    if (!isPlaylist && !videoId.has_value()) {
        state.modalError = "That doesn't look like a YouTube song or playlist link";
        return;
    }

    if (state.demoMode) {
        if (isPlaylist) {
            Playlist pl;
            pl.id = "pl:" + std::to_string(SDL_GetTicks());
            pl.name = "YT OUTRUN MIX";
            for (size_t i = 0; i < std::min<size_t>(4, state.localTracks.size()); ++i) {
                pl.trackIds.push_back(state.localTracks[i].id);
            }
            state.playlists.insert(state.playlists.begin(), pl);
            state.modal = ModalKind::None;
            SDL_StopTextInput();
            return;
        }
        state.modalImporting = true;
        state.importFuture = std::async(std::launch::async, [videoId]() {
            UrlImportOutcome out;
            out.ok = true;
            out.isTrack = true;
            out.track.source = TrackSource::YouTube;
            out.track.videoId = videoId.value_or("");
            out.track.id = trackIdForVideo(out.track.videoId);
            out.track.title = "Demo YouTube Song";
            out.track.artist = "Demo Artist";
            out.track.durationMs = 187000;
            out.track.durationText = prettyDuration(out.track.durationMs);
            return out;
        });
        return;
    }

    state.modalImporting = true;
    if (isPlaylist) {
        state.importFuture = std::async(std::launch::async, [&controller, url]() {
            UrlImportOutcome out;
            try {
                const Playlist pl = controller.importPlaylistFromUrl(url);
                out.ok = true;
                out.isTrack = false;
                out.message = pl.name;
            } catch (const std::exception& e) {
                out.ok = false;
                out.message = e.what();
            }
            return out;
        });
    } else {
        state.importFuture = std::async(std::launch::async, [&controller, url]() {
            UrlImportOutcome out;
            try {
                out.track = controller.resolveSongFromUrl(url);
                out.ok = true;
                out.isTrack = true;
            } catch (const std::exception& e) {
                out.ok = false;
                out.isTrack = true;
                out.message = e.what();
            }
            return out;
        });
    }
}

void openTrackContextBlade(MetroUiState& state, const Track& track, ContextMode mode,
                           const std::string& extraPlaylistId) {
    state.contextKind = ContextKind::Track;
    state.contextMode = mode;
    state.contextTrack = track;
    state.contextExtraPlaylistId = extraPlaylistId;
}

void openPlaylistContextBlade(MetroUiState& state, const Playlist& playlist) {
    state.contextKind = ContextKind::Playlist;
    state.contextPlaylist = playlist;
}

void openNewPlaylistModal(MetroUiState& state) {
    state.modal = ModalKind::NewPlaylist;
    state.modalInput.clear();
    setEnd(state.modalEdit, state.modalInput);
    state.modalTextScrollPx = 0.0f;
    state.modalError.clear();
    state.modalImporting = false;
    SDL_StartTextInput();
}

void openImportUrlModal(MetroUiState& state) {
    state.modal = ModalKind::ImportUrl;
    state.modalInput.clear();
    setEnd(state.modalEdit, state.modalInput);
    state.modalTextScrollPx = 0.0f;
    state.modalError.clear();
    state.modalImporting = false;
    SDL_StartTextInput();
}

void openAddToPlaylistModal(MetroUiState& state, const std::string& trackId) {
    state.modal = ModalKind::AddToPlaylist;
    state.modalTargetTrackId = trackId;
    state.modalListScroll = 0.0f;
    state.modalError.clear();
}

void playTrackAction(PlayerController& controller, MetroUiState& state, const Track& track,
                     const std::vector<Track>& context, bool fromSearch, bool goToNowPlaying) {
    if (state.demoMode) {
        state.status.hasCurrent = true;
        state.status.current = track;
        state.status.durationMs = track.durationMs;
        state.status.positionMs = 0;
        state.status.playing = true;
        if (!context.empty()) {
            state.status.queue = context;
            for (size_t i = 0; i < context.size(); ++i) {
                if (context[i].id == track.id) {
                    state.status.queueIndex = i;
                    break;
                }
            }
        }
    } else {
        if (fromSearch) controller.playFromSearch(track, context);
        else if (!context.empty()) controller.playInContext(track, context);
        else controller.play(track);
        state.setStatus(controller.status());
    }
    if (state.showLyrics) {
        ensureLyricsLoaded(controller, state, track);
    }
    if (goToNowPlaying) {
        state.navigateTo(Page::NowPlaying);
    }
}

Uint32 uiAnimationFrameIntervalMs(const MetroUiState& state, Uint32 now) {
    // Fluid interactions and screen transitions need a high frame rate.
    if (now - state.pageEnterMs < 240) return 16;
    if (state.pointerDown || state.draggingScroll || state.scrubbingNp || state.swipingNp || state.swipingMini) return 16;
    if (state.modalImporting) return 100;

    // Ambient animation only: keep it smooth enough without burning a core.
    if (state.status.playing) {
        if (state.currentPage == Page::Start) return 100;
    }
    if (state.currentPage == Page::NowPlaying &&
        (state.lyricsLoading || (state.downloadActive && state.downloadingTrackId == state.status.current.id))) {
        return 100;
    }
    if (state.currentPage == Page::Feed && state.feedLoading) return 100;
    if (state.currentPage == Page::Start) {
        const float f1 = liveTileFlipFactor(now);
        if (f1 > 0.0f && f1 < 1.0f) return 100;
    }
    return 0;
}

bool uiHasActiveAnimation(const MetroUiState& state, Uint32 now) {
    return uiAnimationFrameIntervalMs(state, now) > 0;
}

void playTrackListAction(PlayerController& controller, MetroUiState& state,
                          const std::vector<Track>& tracks, bool shuffleMode) {
    if (tracks.empty()) return;
    if (state.demoMode) {
        std::vector<Track> q = tracks;
        if (shuffleMode) std::reverse(q.begin(), q.end());
        state.status.queue = q;
        state.status.queueIndex = 0;
        state.status.current = q.front();
        state.status.durationMs = q.front().durationMs;
        state.status.positionMs = 0;
        state.status.playing = true;
        state.status.hasCurrent = true;
        state.status.shuffle = shuffleMode;
    } else {
        controller.playList(tracks, shuffleMode);
        state.setStatus(controller.status());
    }
    state.navigateTo(Page::NowPlaying);
}

}  // namespace resona::ui::metro
