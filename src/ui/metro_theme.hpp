#pragma once

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>

namespace resona::ui::metro {

constexpr int kCanvasWidth = 390;
constexpr int kCanvasHeight = 720;

constexpr int kMiniWidth = 356;
constexpr int kMiniHeight = 124;

constexpr int kStatusBarH = 0;
constexpr int kInAppMiniH = 66;  // 2px progress + 64px body

// Authentic Nokia Lumia / Windows Phone 8 Metro Palette
inline constexpr SDL_Color kBlack        = {0, 0, 0, 255};
inline constexpr SDL_Color kChassisBorder= {35, 39, 46, 255};     // #23272E
inline constexpr SDL_Color kDeskBg       = {12, 14, 18, 255};

inline constexpr SDL_Color kCyan         = {27, 161, 226, 255};   // #1BA1E2
inline constexpr SDL_Color kLime         = {164, 196, 0, 255};    // #A4C400
inline constexpr SDL_Color kMagenta      = {216, 0, 115, 255};    // #D80073
inline constexpr SDL_Color kCobalt       = {0, 80, 239, 255};     // #0050EF
inline constexpr SDL_Color kAmber        = {240, 163, 10, 255};   // #F0A30A
inline constexpr SDL_Color kAmberDark    = {217, 142, 0, 255};    // #D98E00
inline constexpr SDL_Color kEmerald      = {0, 138, 0, 255};      // #008A00
inline constexpr SDL_Color kEmeraldDark  = {0, 110, 0, 255};      // #006E00
inline constexpr SDL_Color kCrimson      = {229, 20, 0, 255};     // #E51400
inline constexpr SDL_Color kSteel        = {100, 118, 135, 255};  // #647687

inline constexpr SDL_Color kSurfaceLyrics= {8, 8, 8, 255};        // #080808
inline constexpr SDL_Color kSurfaceRow   = {22, 22, 22, 255};     // #161616
inline constexpr SDL_Color kSurfaceModal = {24, 24, 24, 255};     // #181818
inline constexpr SDL_Color kSurfaceOmni  = {26, 26, 26, 255};     // #1A1A1A
inline constexpr SDL_Color kSurfaceHover = {34, 34, 34, 255};     // #222222
inline constexpr SDL_Color kOmniArtBg    = {14, 19, 13, 255};     // #0E130D
inline constexpr SDL_Color kBorderMuted  = {68, 68, 68, 255};     // #444444
inline constexpr SDL_Color kMutedGrey    = {102, 102, 102, 255};  // #666666

inline constexpr SDL_Color kWhite        = {255, 255, 255, 255};
inline constexpr SDL_Color kWhite90      = {255, 255, 255, 235};
inline constexpr SDL_Color kWhite85      = {255, 255, 255, 222};
inline constexpr SDL_Color kWhite75      = {255, 255, 255, 204};
inline constexpr SDL_Color kWhite60      = {255, 255, 255, 190};
inline constexpr SDL_Color kWhite55      = {255, 255, 255, 176};
inline constexpr SDL_Color kWhite45      = {255, 255, 255, 158};
inline constexpr SDL_Color kWhite35      = {255, 255, 255, 128};
inline constexpr SDL_Color kWhite25      = {255, 255, 255, 98};
inline constexpr SDL_Color kWhite15      = {255, 255, 255, 68};
inline constexpr SDL_Color kNeutral500   = {140, 140, 140, 255};
inline constexpr SDL_Color kNeutral200   = {232, 232, 232, 255};

inline constexpr SDL_Color kLumiaColors[6] = {
    kCyan,
    kLime,
    kMagenta,
    kCobalt,
    kAmber,
    kEmerald,
};

inline SDL_Color lumiaColor(size_t index) {
    return kLumiaColors[index % 6];
}

inline SDL_Color lumiaColorForId(const std::string& id, size_t fallbackIndex = 0) {
    if (id.empty()) return lumiaColor(fallbackIndex);
    size_t hash = 2166136261u;
    for (unsigned char c : id) {
        hash ^= c;
        hash *= 16777619u;
    }
    return lumiaColor(hash);
}

inline SDL_Color withAlpha(SDL_Color c, uint8_t alpha) {
    return SDL_Color{c.r, c.g, c.b, alpha};
}

inline SDL_Color modulateColor(SDL_Color c, float factor, uint8_t alphaOverride = 255) {
    auto clampU8 = [](int v) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(v, 0, 255));
    };
    return SDL_Color{
        clampU8(static_cast<int>(c.r * factor)),
        clampU8(static_cast<int>(c.g * factor)),
        clampU8(static_cast<int>(c.b * factor)),
        static_cast<uint8_t>((static_cast<int>(c.a) * alphaOverride) / 255),
    };
}

inline std::string toUpperAscii(std::string s) {
    for (char& ch : s) {
        unsigned char uc = static_cast<unsigned char>(ch);
        if (uc < 128) ch = static_cast<char>(std::toupper(uc));
    }
    return s;
}

inline std::string toLowerAscii(std::string s) {
    for (char& ch : s) {
        unsigned char uc = static_cast<unsigned char>(ch);
        if (uc < 128) ch = static_cast<char>(std::tolower(uc));
    }
    return s;
}

}  // namespace resona::ui::metro
