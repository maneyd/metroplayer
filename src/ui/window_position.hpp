#pragma once

struct SDL_Window;

namespace resona::ui {

void initX11Threads();
bool pointerInPanelStrip(SDL_Window* window);

}  // namespace resona::ui
