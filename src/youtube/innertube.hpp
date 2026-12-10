#pragma once

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

#include "domain/models.hpp"
#include "network/http.hpp"
#include "youtube/visitor.hpp"

namespace resona {

std::string upscaleThumbnailUrl(const std::string& url);

std::vector<Track> extractFilteredSongs(const nlohmann::json& root);
std::vector<Track> extractRadioTracks(const nlohmann::json& root);
std::optional<std::string> extractSearchContinuation(const nlohmann::json& body);

std::vector<Track> extractPlaylistSongs(const nlohmann::json& body);
std::optional<std::string> extractPlaylistTitle(const nlohmann::json& body);
std::optional<std::string> extractPlaylistId(const std::string& input);
std::optional<std::string> extractVideoId(const std::string& input);
bool isRadioPlaylistId(const std::string& playlistId);

std::optional<std::string> extractLyricsBrowseId(const nlohmann::json& nextBody);
std::optional<std::string> extractLyricsText(const nlohmann::json& browseBody);
std::vector<LyricsLine> parseLrc(const std::string& lrcText);

class InnerTube {
public:
    InnerTube(Http& http, Visitor& visitor);

    std::vector<Track> searchSongs(const std::string& query);
    std::vector<Track> searchVideos(const std::string& query);
    std::vector<Track> searchAll(const std::string& query);

    SongSearchPage searchSongsPage(const std::string& query);
    SongSearchPage loadMoreSongResults(const std::string& continuation);
    std::vector<ArtistSummary> searchArtists(const std::string& query);
    std::vector<Track> songRadio(const std::string& videoId);

    nlohmann::json browse(const std::string& browseId);
    ImportedPlaylist importPlaylist(const std::string& url);
    Track resolveVideo(const std::string& videoId);

    std::optional<std::string> fetchPlainLyrics(const std::string& videoId);
    CachedLyrics fetchLyrics(const std::string& videoId, const std::string& title, const std::string& artist);

private:
    nlohmann::json searchRequest(const std::string& query, const std::string& params);
    nlohmann::json continuationRequest(const std::string& continuation);
    nlohmann::json nextRequest(const std::string& videoId, const std::string& playlistId);
    nlohmann::json playerRequest(const std::string& videoId);

    Http& http_;
    Visitor& visitor_;
};

}  // namespace resona
