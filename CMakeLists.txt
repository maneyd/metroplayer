cmake_minimum_required(VERSION 3.20)
project(metroplayer LANGUAGES C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sysroot/usr/lib/x86_64-linux-gnu")
    set(SYSROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sysroot/usr")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../player/third_party/sysroot/usr/lib/x86_64-linux-gnu")
    set(SYSROOT "${CMAKE_CURRENT_SOURCE_DIR}/../player/third_party/sysroot/usr")
endif()

if(SYSROOT)
    set(CMAKE_BUILD_RPATH "${SYSROOT}/lib/x86_64-linux-gnu")
    set(CMAKE_INSTALL_RPATH "${CMAKE_BUILD_RPATH}")
    include_directories("${SYSROOT}/include" "${SYSROOT}/include/x86_64-linux-gnu")
    link_directories("${SYSROOT}/lib/x86_64-linux-gnu")
    set(ENV{PKG_CONFIG_PATH} "${SYSROOT}/lib/x86_64-linux-gnu/pkgconfig:$ENV{PKG_CONFIG_PATH}")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)
pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
pkg_check_modules(PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)
pkg_check_modules(FONTCONFIG REQUIRED IMPORTED_TARGET fontconfig)

set(CORE_SOURCES
    src/ui/art_decode.cpp
    src/domain/models.cpp
    src/storage/paths.cpp
    src/storage/json_store.cpp
    src/storage/library_store.cpp
    src/local/scanner.cpp
    src/local/lyrics.cpp
    src/network/http.cpp
    src/youtube/visitor.cpp
    src/youtube/innertube.cpp
    src/youtube/extractor.cpp
    src/search/search_service.cpp
    src/audio/audio_engine.cpp
    src/player/player_controller.cpp
    src/i18n/i18n.cpp
)

add_library(player_core STATIC ${CORE_SOURCES})
target_include_directories(player_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/microui"
)
target_compile_options(player_core PRIVATE -Wall -Wextra)
if(SYSROOT)
    target_link_directories(player_core PUBLIC "${SYSROOT}/lib/x86_64-linux-gnu")
endif()
target_link_libraries(player_core PUBLIC
    curl
    z
    avformat
    avcodec
    avutil
    swresample
    pulse-simple
    pulse
    tag
    pthread
)
target_link_options(player_core INTERFACE "LINKER:--allow-shlib-undefined")

add_executable(metroplayer src/app/main.cpp)
target_link_libraries(metroplayer PRIVATE player_core)

add_executable(metroplayer_ui
    src/ui/main.cpp
    src/ui/album_art.cpp
    src/ui/window_position.cpp
    src/ui/metro_font.cpp
    src/ui/metro_draw.cpp
    src/ui/metro_svg.cpp
    src/ui/metro_screens.cpp
    src/tray/SystemTray.cpp
)
target_include_directories(metroplayer_ui PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/microui"
)
target_compile_options(metroplayer_ui PRIVATE -Wall -Wextra)
target_compile_definitions(metroplayer_ui PRIVATE
    METRO_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
)
target_link_libraries(metroplayer_ui PRIVATE
    player_core
    PkgConfig::SDL2
    PkgConfig::X11
    PkgConfig::GTK3
    PkgConfig::PANGOCAIRO
    PkgConfig::FONTCONFIG
)
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
     DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/assets")
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons"
     DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/assets")
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/assets/i18n"
     DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/assets")

add_executable(metroplayer_tests tests/unit_tests.cpp)
target_link_libraries(metroplayer_tests PRIVATE player_core)
enable_testing()
add_test(NAME unit_tests COMMAND metroplayer_tests)

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/desktop/omnitrix-player.desktop"
    "${CMAKE_CURRENT_BINARY_DIR}/omnitrix-player.desktop"
    COPYONLY
)
set(OMNITRIX_DESKTOP_FILE "${CMAKE_CURRENT_BINARY_DIR}/omnitrix-player.desktop")
install(PROGRAMS "$<TARGET_FILE:metroplayer_ui>" DESTINATION bin RENAME metroplayer)
install(FILES assets/omnitrix-player.svg DESTINATION share/icons/hicolor/scalable/apps)
foreach(_icon_size 16 24 32 48 64 128 256 512)
    install(FILES "assets/icons/app/omnitrix-player-${_icon_size}.png"
            DESTINATION "share/icons/hicolor/${_icon_size}x${_icon_size}/apps"
            RENAME omnitrix-player.png)
endforeach()
install(DIRECTORY assets/fonts DESTINATION share/metroplayer)
install(DIRECTORY assets/icons DESTINATION share/metroplayer)
install(DIRECTORY assets/i18n DESTINATION share/metroplayer)
install(CODE "
set(_omnitrix_prefix \"\${CMAKE_INSTALL_PREFIX}\")
file(READ \"${OMNITRIX_DESKTOP_FILE}\" _omnitrix_desktop)
string(REPLACE \"__OMNITRIX_EXEC__\" \"\${_omnitrix_prefix}/bin/metroplayer\" _omnitrix_desktop \"\${_omnitrix_desktop}\")
file(MAKE_DIRECTORY \"\$ENV{DESTDIR}\${_omnitrix_prefix}/share/applications\")
file(WRITE \"\$ENV{DESTDIR}\${_omnitrix_prefix}/share/applications/omnitrix-player.desktop\" \"\${_omnitrix_desktop}\")
")
