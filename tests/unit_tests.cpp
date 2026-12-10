#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <unistd.h>

#include <nlohmann/json.hpp>

#include "domain/models.hpp"
#include "i18n/i18n.hpp"
#include "local/lyrics.hpp"
#include "local/scanner.hpp"
#include "player/player_controller.hpp"
#include "storage/library_store.hpp"
#include "ui/art_decode.hpp"
#include "ui/text_edit.hpp"
#include "youtube/innertube.hpp"

namespace {

int failures = 0;

void check(bool condition, const std::string& name) {
    if (condition) {
        std::cout << "PASS " << name << '\n';
    } else {
        std::cout << "FAIL " << name << '\n';
        ++failures;
    }
}

nlohmann::json searchFixture() {
    return nlohmann::json::parse(R"({
      "contents": {
        "itemSectionRenderer": {
          "contents": [{
            "musicShelfRenderer": {
              "contents": [{
                "musicResponsiveListItemRenderer": {
                  "flexColumns": [
                    {"musicResponsiveListItemFlexColumnRenderer": {"text": {"runs": [{
                      "text": "Test Song",
                      "navigationEndpoint": {"watchEndpoint": {"videoId": "abcdefghijk"}}
                    }]}}},
                    {"musicResponsiveListItemFlexColumnRenderer": {"text": {"runs": [
                      {"text": "Test Artist"}, {"text": " • "}, {"text": "3:21"}
                    ]}}}
                  ],
                  "thumbnail": {"musicThumbnailRenderer": {"thumbnail": {"thumbnails": [
                    {"url": "small.jpg"}, {"url": "large.jpg"}
                  ]}}}
                }
              }]
            }
          }]
        }
      }
    })");
}

nlohmann::json radioFixture() {
    return nlohmann::json::parse(R"({
      "contents": {
        "watchNextTabbedResultsRenderer": {
          "tabs": [{
            "tabRenderer": {
              "content": {
                "musicQueueRenderer": {
                  "content": {
                    "playlistPanelRenderer": {
                      "contents": [
                        {"playlistPanelVideoRenderer": {
                          "videoId": "abcdefghijk",
                          "title": {"runs": [{"text": "Seed Song"}]},
                          "longBylineText": {"runs": [
                            {"text": "Seed Artist"}, {"text": " • "}, {"text": "2024"}
                          ]},
                          "lengthText": {"runs": [{"text": "3:10"}]},
                          "thumbnail": {"thumbnails": [{"url": "cover.jpg"}]}
                        }},
                        {"playlistPanelVideoRenderer": {
                          "videoId": "lmnopqrstuv",
                          "title": {"runs": [{"text": "Similar Song"}]},
                          "longBylineText": {"runs": [
                            {"text": "Similar Artist"}, {"text": " • "}, {"text": "Album"}
                          ]},
                          "lengthText": {"runs": [{"text": "4:05"}]}
                        }}
                      ]
                    }
                  }
                }
              }
            }
          }]
        }
      }
    })");
}

nlohmann::json playlistBrowseFixture() {
    return nlohmann::json::parse(R"({
      "contents": {
        "twoColumnBrowseResultsRenderer": {
          "tabs": [{
            "tabRenderer": {
              "content": {
                "sectionListRenderer": {
                  "contents": [{
                    "musicResponsiveHeaderRenderer": {
                      "title": {"runs": [{"text": "Night Drive Synthwave"}]}
                    }
                  }]
                }
              }
            }
          }],
          "secondaryContents": {
            "sectionListRenderer": {
              "contents": [{
                "musicPlaylistShelfRenderer": {
                  "contents": [{
                    "musicResponsiveListItemRenderer": {
                      "flexColumns": [
                        {"musicResponsiveListItemFlexColumnRenderer": {"text": {"runs": [{
                          "text": "Nightcall",
                          "navigationEndpoint": {"watchEndpoint": {"videoId": "MV_3Dpw-BRY"}}
                        }]}}},
                        {"musicResponsiveListItemFlexColumnRenderer": {"text": {"runs": [
                          {"text": "Kavinsky"}, {"text": " • "}, {"text": "4:18"}
                        ]}}}
                      ],
                      "thumbnail": {"musicThumbnailRenderer": {"thumbnail": {"thumbnails": [
                        {"url": "https://img.example/nightcall.jpg"}
                      ]}}}
                    }
                  }]
                }
              }]
            }
          }
        }
      }
    })");
}

nlohmann::json nextLyricsFixture() {
    return nlohmann::json::parse(R"({
      "contents": {
        "singleColumnMusicWatchNextResultsRenderer": {
          "tabbedRenderer": {
            "watchNextTabbedResultsRenderer": {
              "tabs": [
                {"tabRenderer": {"title": "Up next"}},
                {"tabRenderer": {
                  "title": "Lyrics",
                  "endpoint": {"browseEndpoint": {"browseId": "MPLYt_12345"}}
                }}
              ]
            }
          }
        }
      }
    })");
}

nlohmann::json browseLyricsFixture() {
    return nlohmann::json::parse(R"({
      "contents": {
        "sectionListRenderer": {
          "contents": [{
            "musicDescriptionShelfRenderer": {
              "description": {
                "runs": [
                  {"text": "Engines humming\n"},
                  {"text": "Under sodium lights"}
                ]
              }
            }
          }]
        }
      }
    })");
}

}  // namespace

int main() {
    using namespace resona;
    using namespace resona::ui::metro;

    check(parseDurationMs("3:21") == 201000, "parseDurationMs m:ss");
    check(parseDurationMs("1:02:03") == 3723000, "parseDurationMs h:mm:ss");
    check(parseDurationMs("bad") == 0, "parseDurationMs invalid");
    check(prettyDuration(201000) == "3:21", "prettyDuration");
    check(urlEncode("M83 & Kavinsky") == "M83%20%26%20Kavinsky", "urlEncode");

    const std::vector<unsigned char> png = {
        137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82,
        0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0, 31, 21, 196, 137,
        0, 0, 0, 13, 73, 68, 65, 84, 120, 156, 99, 248, 207, 192,
        240, 31, 0, 5, 0, 1, 255, 137, 153, 61, 29,
        0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130,
    };
    const auto decoded = ui::decodeImage(png);
    check(decoded.width == 1 && decoded.height == 1 && decoded.rgba.size() == 4, "art image decode");

    const auto tracks = extractFilteredSongs(searchFixture());
    check(tracks.size() == 1, "extractFilteredSongs count");
    if (!tracks.empty()) {
        check(tracks[0].videoId == "abcdefghijk", "extractFilteredSongs video id");
        check(tracks[0].title == "Test Song", "extractFilteredSongs title");
        check(tracks[0].artist == "Test Artist", "extractFilteredSongs artist");
        check(tracks[0].durationMs == 201000, "extractFilteredSongs duration");
        check(tracks[0].location == "large.jpg" && tracks[0].thumbnailUrl == "large.jpg",
              "extractFilteredSongs thumbnail");
    }

    const auto radio = extractRadioTracks(radioFixture());
    check(radio.size() == 2, "extractRadioTracks count");
    if (radio.size() == 2) {
        check(radio[0].videoId == "abcdefghijk" && radio[0].title == "Seed Song", "extractRadioTracks first");
        check(radio[1].videoId == "lmnopqrstuv" && radio[1].artist == "Similar Artist", "extractRadioTracks second");
        check(radio[1].durationMs == 245000 && radio[0].location == "cover.jpg", "extractRadioTracks metadata");
    }

    // Playlist import extractors (ported from Resona)
    check(extractPlaylistId("https://youtube.com/playlist?list=PL_OUTRUN_84") == "PL_OUTRUN_84",
          "extractPlaylistId from youtube.com playlist URL");
    check(extractPlaylistId("https://music.youtube.com/watch?v=abc123&list=RDCLAK5uy_test123") == "RDCLAK5uy_test123",
          "extractPlaylistId from watch URL");
    check(extractPlaylistId("https://youtube.com/playlist?list=RDq8LgR2I5Jj0&playnext=1&si=PsWsqDF6qtOY3T6y") ==
              "RDq8LgR2I5Jj0",
          "extractPlaylistId from reported mix URL");
    check(isRadioPlaylistId("RDq8LgR2I5Jj0") && !isRadioPlaylistId("PL_OUTRUN_84"),
          "isRadioPlaylistId distinguishes mixes");
    check(extractPlaylistId("PL_BARE_ID_123456") == "PL_BARE_ID_123456", "extractPlaylistId bare id");
    check(!extractPlaylistId("bad").has_value(), "extractPlaylistId rejects invalid short input");

    // Single-song video ID extraction
    check(extractVideoId("https://www.youtube.com/watch?v=dQw4w9WgXcQ") == "dQw4w9WgXcQ",
          "extractVideoId watch URL");
    check(extractVideoId("https://music.youtube.com/watch?v=dQw4w9WgXcQ&list=RDAMVMdQw4w9WgXcQ") == "dQw4w9WgXcQ",
          "extractVideoId music watch with list");
    check(extractVideoId("https://youtu.be/dQw4w9WgXcQ?si=abc123") == "dQw4w9WgXcQ", "extractVideoId youtu.be");
    check(extractVideoId("https://www.youtube.com/shorts/dQw4w9WgXcQ") == "dQw4w9WgXcQ", "extractVideoId shorts");
    check(extractVideoId("https://www.youtube.com/live/dQw4w9WgXcQ?feature=share") == "dQw4w9WgXcQ",
          "extractVideoId live");
    check(extractVideoId("yt:dQw4w9WgXcQ") == "dQw4w9WgXcQ", "extractVideoId yt reference");
    check(extractVideoId("dQw4w9WgXcQ") == "dQw4w9WgXcQ", "extractVideoId bare id");
    check(!extractVideoId("https://youtube.com/playlist?list=PL_OUTRUN_84").has_value(),
          "extractVideoId rejects playlist URL");
    check(!extractVideoId("just some search words").has_value(), "extractVideoId rejects plain text");
    check(!extractVideoId("").has_value(), "extractVideoId rejects empty");

    // Text editing ops
    {
        std::string text = "hello world";
        TextEdit edit;
        setEnd(edit, text);
        check(edit.caret == text.size() && edit.anchor == text.size(), "textedit setEnd");
        moveWordLeft(text, edit, false);
        check(text.substr(edit.caret) == "world", "textedit wordLeft");
        check(insertText(text, edit, "there"), "textedit insert returns change");
        check(text == "hello thereworld", "textedit insert at caret");
        check(backspace(text, edit) && text == "hello therworld", "textedit backspace");
        selectAll(text, edit);
        check(selectedText(text, edit) == text, "textedit selectAll + selectedText");
        check(insertText(text, edit, "new"), "textedit replace selection");
        check(text == "new" && edit.caret == 3 && !hasSelection(edit), "textedit replace result");
        check(deleteWordLeft(text, edit) && text.empty(), "textedit deleteWordLeft to empty");
        check(!backspace(text, edit), "textedit backspace on empty is no-op");
    }
    {
        // UTF-8: e-acute (2 bytes) and emoji (4 bytes) move/erase as single codepoints
        std::string text = "caf\xC3\xA9 \xF0\x9F\x8E\xB5x";  // café 🎵x
        TextEdit edit;
        setEnd(edit, text);
        check(backspace(text, edit) && text == "caf\xC3\xA9 \xF0\x9F\x8E\xB5", "textedit utf8 backspace ascii");
        check(backspace(text, edit) && text == "caf\xC3\xA9 ", "textedit utf8 backspace emoji");
        check(backspace(text, edit) && text == "caf\xC3\xA9", "textedit utf8 backspace space");
        check(backspace(text, edit) && text == "caf", "textedit utf8 backspace accented char");
    }
    {
        // URL word stops: punctuation classes break words
        std::string text = "https://example.com/song.mp3";
        TextEdit edit;
        setEnd(edit, text);
        check(deleteWordLeft(text, edit) && text == "https://example.com/song.", "textedit url deleteWordLeft ext");
        check(deleteWordLeft(text, edit) && text == "https://example.com/song", "textedit url deleteWordLeft dot");
        check(deleteWordLeft(text, edit) && text == "https://example.com/", "textedit url deleteWordLeft stem");
        TextEdit fromStart;
        fromStart.caret = fromStart.anchor = 0;
        moveWordRight(text, fromStart, false);
        check(text.substr(0, fromStart.caret) == "https", "textedit url wordRight");
        moveRight(text, fromStart, true);
        check(hasSelection(fromStart), "textedit shift+right extends selection");
        moveLeft(text, fromStart, false);
        check(!hasSelection(fromStart) && fromStart.caret == 5, "textedit left collapses selection to begin");
    }

    const auto plSongs = extractPlaylistSongs(playlistBrowseFixture());
    check(plSongs.size() == 1 && plSongs[0].title == "Nightcall" && plSongs[0].videoId == "MV_3Dpw-BRY",
          "extractPlaylistSongs parses playlist tracks");
    check(extractPlaylistTitle(playlistBrowseFixture()) == "Night Drive Synthwave",
          "extractPlaylistTitle parses header title");

    // Lyrics extractors & LRC parser (ported from Resona)
    check(extractLyricsBrowseId(nextLyricsFixture()) == "MPLYt_12345", "extractLyricsBrowseId");
    check(extractLyricsText(browseLyricsFixture()) == "Engines humming\nUnder sodium lights", "extractLyricsText");
    const auto lrc = parseLrc("[00:05.50]First line\n[01:12.00]Second line\n[bad]ignore\n[02:00]   \n");
    check(lrc.size() == 2 && lrc[0].timestampMs == 5500 && lrc[0].text == "First line", "parseLrc line 1");
    check(lrc.size() == 2 && lrc[1].timestampMs == 72000 && lrc[1].text == "Second line", "parseLrc line 2");

    // Persistence tests
    const auto root = std::filesystem::temp_directory_path() / ("metroplayer-tests-" + std::to_string(getpid()));
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    setenv("XDG_CONFIG_HOME", (root / "config").c_str(), 1);
    setenv("XDG_DATA_HOME", (root / "data").c_str(), 1);
    setenv("XDG_CACHE_HOME", (root / "cache").c_str(), 1);

    Paths paths;
    LibraryStore store(paths);
    Track track;
    track.source = TrackSource::YouTube;
    track.id = trackIdForVideo("abcdefghijk");
    track.videoId = "abcdefghijk";
    track.title = "Persisted Song";
    track.artist = "Persisted Artist";
    track.durationMs = 123000;
    track.thumbnailUrl = "https://img.example/thumb.jpg";

    store.remember(track);
    check(store.track(track.id).has_value() && store.track(track.id)->thumbnailUrl == "https://img.example/thumb.jpg",
          "catalog persistence with thumbnailUrl");
    store.setLiked(track.id, true);
    check(store.isLiked(track.id), "liked persistence");
    store.recordPlay(track);
    check(store.history().size() == 1, "history persistence");

    Track nextTrack;
    nextTrack.source = TrackSource::YouTube;
    nextTrack.id = trackIdForVideo("lmnopqrstuv");
    nextTrack.videoId = "lmnopqrstuv";
    nextTrack.title = "Latest Song";
    store.recordPlay(nextTrack);
    check(store.history().size() == 2 && store.history()[0].trackId == nextTrack.id, "history most recent first");
    store.recordPlay(track);
    check(store.history()[0].trackId == track.id && store.history()[0].count == 2, "history replay moves to top");
    check(store.playCounts()[track.id] == 2, "playCounts map");
    store.removePlayHistory(track.id);
    check(store.history().size() == 1 && store.history()[0].trackId == nextTrack.id, "history row removal");
    store.clearPlayHistory();
    check(store.history().empty(), "history clear all");

    const auto playlist = store.createPlaylist("Road Trip", {track.id});
    store.addToPlaylist(playlist.id, nextTrack.id);
    check(store.playlists().size() == 1 && store.playlists()[0].trackIds.size() == 2, "playlist persistence");
    store.removeFromPlaylist(playlist.id, track.id);
    check(store.playlists()[0].trackIds.size() == 1 && store.playlists()[0].trackIds[0] == nextTrack.id,
          "playlist track removal");
    store.deletePlaylist(playlist.id);
    check(store.playlists().empty(), "playlist deletion");

    store.recordSearch("ambient");
    check(store.searchHistory().size() == 1, "search history persistence");

    store.cacheLyrics(track.id, "Plain text", lrc);
    const auto cachedLyrics = store.cachedLyrics(track.id);
    check(cachedLyrics.has_value() && cachedLyrics->plain == "Plain text" && cachedLyrics->synced.size() == 2,
          "lyrics cache persistence");

    const auto music = root / "music";
    std::filesystem::create_directories(music / "nested");
    std::ofstream(music / "nested" / "sample.mp3") << "not-an-mp3";
    LocalScanner scanner(store, paths);
    const auto local = scanner.scan({music});
    check(local.size() == 1, "local scanner count");
    if (!local.empty()) {
        check(local[0].title == "sample", "local scanner title fallback");
        check(local[0].source == TrackSource::Local, "local scanner source");
    }

    // Queue management tests on PlayerController (without audio hardware playback side effects)
    {
        PlayerController ctrl(paths);
        Track tA;
        tA.id = "local:a";
        tA.title = "Alpha";
        tA.location = (music / "nested" / "sample.mp3").string();
        Track tB;
        tB.id = "local:b";
        tB.title = "Beta";
        tB.location = tA.location;
        Track tC;
        tC.id = "local:c";
        tC.title = "Gamma";
        tC.location = tA.location;

        ctrl.enqueue(tA);
        ctrl.enqueue(tB);
        ctrl.playNext(tC);
        auto snap = ctrl.status();
        check(snap.queue.size() == 3 && snap.queue[1].id == "local:c", "playNext inserts after index 0");
        ctrl.moveQueueItem(1, 2);
        snap = ctrl.status();
        check(snap.queue[1].id == "local:b" && snap.queue[2].id == "local:c", "moveQueueItem swaps items");
        ctrl.setScheduledStartEpochMs(1234567890);
        ctrl.setScheduledStartEpochMs(0);
        ctrl.stop();
    }

    {
        JsonFile jf(root / "atomic_test.json");
        jf.save({{"ok", true}, {"count", 2}});
        const auto loaded = jf.load();
        check(loaded.value("ok", false) && loaded.value("count", 0) == 2, "json_store save and load roundtrip");
    }

    {
        const auto audio = root / "local-lyrics.mp3";
        const auto lrcPath = root / "local-lyrics.lrc";
        {
            std::ofstream out(audio);
            out << "not really audio";
        }
        {
            std::ofstream out(lrcPath);
            out << "[00:01.00]hello\n[00:03.50]world\n";
        }
        const auto local = loadLocalLyrics(audio.string());
        check(local.has_value() && local->synced.size() == 2 &&
                  local->synced[1].timestampMs == 3500 && local->synced[1].text == "world",
              "loadLocalLyrics reads sidecar lrc");
    }

    {
        check(transliterateToLatin("नमस्ते दुनिया") == "namaste duniya",
              "transliterate devanagari to hinglish");
        check(transliterateToLatin("привет мир") == "privet mir",
              "transliterate cyrillic to latin");
        check(transliterateToLatin("سلام") == "salam", "transliterate arabic to latin");
        check(transliterateToLatin("hello world") == "hello world",
              "latin text passes through unchanged");
        check(transliterateToLatin("") == "", "empty text transliterates to empty");
    }

    {
        i18n::setLanguage("hi");
        check(i18n::tr("start") != "start", "i18n hindi lookup");
        i18n::setLanguage("zz");
        check(i18n::tr("start") == "start", "i18n missing language falls back to english");
        i18n::setLanguage("en");
    }

    for (const auto& lang : i18n::languages()) {
        i18n::setLanguage(lang.code);
        check(i18n::tr("settings") != "" && (lang.code == "en" || i18n::tr("settings") != "settings"),
              "i18n catalog loads " + lang.code);
    }
    i18n::setLanguage("en");

    std::filesystem::remove_all(root, ec);
    return failures == 0 ? 0 : 1;
}
