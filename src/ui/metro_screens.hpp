#pragma once

#include <SDL.h>

#include "player/player_controller.hpp"
#include "ui/album_art.hpp"
#include "ui/metro_font.hpp"
#include "ui/metro_state.hpp"
#include "ui/metro_svg.hpp"

namespace resona::ui::metro {

// Render full 390x640 Lumia Metro interface
void renderMetroApp(SDL_Renderer* r, SDL_Texture*& tiltTarget, const MetroFonts& fonts,
                    MetroSvgIcons& svgIcons, AlbumArtCache& artCache, PlayerController& controller,
                    MetroUiState& state);

// Render standalone 356x124 Floating Omnitrix Mini-Player Popup (Lumia UI style)
void renderOmnitrixMiniPopup(SDL_Renderer* r, int winW, int winH, const MetroFonts& fonts,
                             PlayerController& controller, MetroUiState& state);

// Trigger / refresh async services from UI actions
void startHomeFeedRefresh(PlayerController& controller, MetroUiState& state, bool showRefreshToast);
void startLocalScan(PlayerController& controller, MetroUiState& state);
void startDownloadWithProgress(PlayerController& controller, MetroUiState& state, const Track& track);
void ensureLyricsLoaded(PlayerController& controller, MetroUiState& state, const Track& track);
void startPlaylistImport(PlayerController& controller, MetroUiState& state, const std::string& url);

// Open context blade / modals
void openTrackContextBlade(MetroUiState& state, const Track& track, ContextMode mode,
                           const std::string& extraPlaylistId = "");
void openPlaylistContextBlade(MetroUiState& state, const Playlist& playlist);
void openNewPlaylistModal(MetroUiState& state);
void openImportUrlModal(MetroUiState& state);
void openAddToPlaylistModal(MetroUiState& state, const std::string& trackId);

// Track playback helper honoring demoMode or real PlayerController
void playTrackAction(PlayerController& controller, MetroUiState& state, const Track& track,
                     const std::vector<Track>& context, bool fromSearch, bool goToNowPlaying = true);
void playTrackListAction(PlayerController& controller, MetroUiState& state,
                          const std::vector<Track>& tracks, bool shuffleMode);

bool uiHasActiveAnimation(const MetroUiState& state, Uint32 now);

// Minimum frame interval for the current UI state. 0 means the screen is static
// and only needs redrawing when its content changes.
Uint32 uiAnimationFrameIntervalMs(const MetroUiState& state, Uint32 now);

}  // namespace resona::ui::metro
