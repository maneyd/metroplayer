#pragma once

#include <SDL.h>

#include <memory>
#include <string>
#include <vector>

namespace resona::ui::metro {

// Pango/Cairo backed text renderer: handles arbitrary Unicode scripts, shaping,
// bidi/RTL and fontconfig fallback. Text runs are cached as SDL textures.
class MetroFont {
public:
    MetroFont();
    ~MetroFont();
    MetroFont(const MetroFont&) = delete;
    MetroFont& operator=(const MetroFont&) = delete;

    bool load(SDL_Renderer* renderer, const std::string& family, float pixelSize,
              int weight = 400, bool italic = false);
    void destroy();

    int width(const std::string& text) const;
    int height() const;
    int opticalCenterY(int boxY, int boxH, bool uppercase = false) const;
    std::string fit(const std::string& text, int maxW) const;
    std::vector<std::string> wrap(const std::string& text, int maxW, int maxLines) const;
    void draw(SDL_Renderer* renderer, const std::string& text, int x, int y, SDL_Color color) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct MetroFonts {
    MetroFont header46;   // Open Sans Light 38px ('start')
    MetroFont header42;   // Open Sans Light 34px ('feed')
    MetroFont header40;   // Open Sans Light 32px ('search', 'playlists', 'favourites', 'history', 'local')
    MetroFont header34;   // Open Sans Light 28px (playlist detail)
    MetroFont title30;    // Open Sans Light 26px (now playing title)
    MetroFont tab28;      // Open Sans Light 24px (search tabs)
    MetroFont blade24;    // Open Sans Light 21px (context blade, queue title)
    MetroFont lyricActive24;   // Open Sans Semibold 22px (active lyric)
    MetroFont lyricInactive20; // Open Sans Light 18px (inactive lyric)
    MetroFont hero21;     // Open Sans Semibold 20px (now playing hero tile, playlist 4x2)
    MetroFont tile19;     // Open Sans Semibold 19px (4x2 song tile)
    MetroFont body17;     // Open Sans Regular 16px (now playing artist, search input)
    MetroFont bold15;     // Open Sans Semibold 15px (in-app miniplayer title)
    MetroFont semi14;     // Open Sans Semibold 14px (2x2 song title, omnitrix mini title)
    MetroFont reg14;      // Open Sans Regular 14px (tile bottom labels, toolbar)
    MetroFont light13;    // Open Sans Regular 13px (subtitles, artists)
    MetroFont semi11;     // Open Sans Semibold 12px (1x1 title, UP NEXT)
    MetroFont bold9;      // Open Sans Bold 10px (badges: QUICK PICK, LOCAL, YT, DISCOVER)

    bool load(SDL_Renderer* renderer);
    void destroy();
};

}  // namespace resona::ui::metro
