# metroplayer

Metro/Omnitrix-inspired desktop music player (YouTube InnerTube + local library).

Includes:
- `metroplayer_ui` — SDL2/GTK GUI player
- `metroplayer` — CLI player

## Dependencies (Ubuntu/Debian)

```sh
sudo apt install build-essential cmake pkg-config \
  libsdl2-dev libgtk-3-dev libx11-dev \
  libavformat-dev libavcodec-dev libavutil-dev libswresample-dev \
  libpulse-dev libtag1-dev libcurl4-openssl-dev \
  libpango1.0-dev libcairo2-dev libfontconfig1-dev
```

> `third_party/microui/` (stb headers) is vendored and used by the build.

## Build (from scratch)

```sh
git clone git@github.com:maneyd/metroplayer.git
cd metroplayer
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

## Run

```sh
# GUI
./build/metroplayer_ui

# CLI (scan/search/play from terminal)
./build/metroplayer
```

The GUI reads assets from `build/assets` (CMake copies `assets/` there during configure/build).

## Install (optional)

```sh
sudo cmake --install build
```

Installs the binary as `metroplayer` and desktop/icon/assets under the chosen prefix.

## Data locations

Player data is stored under XDG dirs:
- config: `~/.config/resona-player/`
- data: `~/.local/share/resona-player/`
- cache: `~/.cache/resona-player/`
