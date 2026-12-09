#pragma once

#include <SDL.h>

#include "domain/models.hpp"
#include "ui/metro_font.hpp"

namespace resona::ui::metro {

// Sharp 0px-radius Metro primitives
void fillRect(SDL_Renderer* r, SDL_Rect rect, SDL_Color color);
void fillGradVertical(SDL_Renderer* r, SDL_Rect rect, SDL_Color top, SDL_Color bottom);
void drawRectOutline(SDL_Renderer* r, SDL_Rect rect, int thickness, SDL_Color color);
void drawLineThick(SDL_Renderer* r, float x0, float y0, float x1, float y1, float thickness, SDL_Color color);

// Anti-aliased circles & arcs (strictly for metro-circle-btn, download ring, and glyphs)
void fillCircleAA(SDL_Renderer* r, float cx, float cy, float radius, SDL_Color color);
void drawRingAA(SDL_Renderer* r, float cx, float cy, float rInner, float rOuter, SDL_Color color);
void drawArcRingAA(SDL_Renderer* r, float cx, float cy, float rInner, float rOuter,
                   float startRad, float endRad, SDL_Color color);

// Vector Metro Glyphs
void drawBackArrow(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawRefreshIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawSearchIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, float stroke = 2.2f);
void drawClockIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawMusicNoteIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawShuffleIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawRepeatIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, bool repeatOne);
void drawHeartIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, bool filled);
void drawDownloadIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawDownloadedCheckIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawQueueListIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawPlusIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawLinkIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawCompassIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawSettingsIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawPlayIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawPauseIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawPrevIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawNextIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawExpandIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color);
void drawCloseIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, float stroke = 2.0f);
void drawUpArrowIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, float stroke = 1.8f);
void drawDownArrowIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, float stroke = 1.8f);
void drawRightArrowIcon(SDL_Renderer* r, SDL_Rect box, SDL_Color color, float stroke = 1.8f);
void drawOmnitrixHourglass(SDL_Renderer* r, float cx, float cy, float radius, SDL_Color color);

// Metro Circle Transport / Navigation Button (only allowed circle)
void drawCircleButton(SDL_Renderer* r, SDL_Rect rect, bool pressed, bool filledWhite = false);

// Album Artwork (aspect-fill texture or procedural Lumia geometric cover art)
void drawCoverArt(SDL_Renderer* r, SDL_Rect rect, SDL_Texture* tex, const Track& track,
                  size_t colorSeed, const MetroFonts& fonts, bool showGeometricLabel = true,
                  bool drawInnerOutline = true);

}  // namespace resona::ui::metro
