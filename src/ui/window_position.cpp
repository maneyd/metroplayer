#include "ui/window_position.hpp"

#include <SDL.h>
#include <SDL_syswm.h>
#include <X11/Xlib.h>

namespace resona::ui {

void initX11Threads() {
    XInitThreads();
}

bool pointerInPanelStrip(SDL_Window* window) {
    SDL_SysWMinfo wmInfo;
    SDL_VERSION(&wmInfo.version);
    if (!SDL_GetWindowWMInfo(window, &wmInfo) || wmInfo.subsystem != SDL_SYSWM_X11) return false;

    Display* display = wmInfo.info.x11.display;
    Window rootReturned = None;
    Window childReturned = None;
    int px = 0;
    int py = 0;
    int wx = 0;
    int wy = 0;
    unsigned int mask = 0;
    if (!XQueryPointer(display, DefaultRootWindow(display), &rootReturned, &childReturned,
                       &px, &py, &wx, &wy, &mask)) {
        return false;
    }

    const int displayIndex = SDL_GetWindowDisplayIndex(window);
    SDL_Rect full{};
    SDL_Rect usable{};
    if (displayIndex < 0 || SDL_GetDisplayBounds(displayIndex, &full) != 0 ||
        SDL_GetDisplayUsableBounds(displayIndex, &usable) != 0) {
        return false;
    }
    const bool withinFull = px >= full.x && px < full.x + full.w &&
                            py >= full.y && py < full.y + full.h;
    const bool withinUsable = px >= usable.x && px < usable.x + usable.w &&
                              py >= usable.y && py < usable.y + usable.h;
    return withinFull && !withinUsable;
}

}  // namespace resona::ui
