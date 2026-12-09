#pragma once

#include <functional>
#include <memory>

namespace resona::tray {

enum class Action { OpenMiniPlayer, ToggleWindow, PlayPause, NextTrack, PrevTrack, Quit };

class SystemTray {
public:
    explicit SystemTray(std::function<void(Action)> onAction);
    ~SystemTray();

    void stop();

    SystemTray(const SystemTray&) = delete;
    SystemTray& operator=(const SystemTray&) = delete;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace resona::tray
