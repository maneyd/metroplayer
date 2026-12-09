#include "local/scanner.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <set>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tbytevector.h>
#include <taglib/tvariant.h>
#include <taglib/audioproperties.h>

namespace resona {

namespace {

const std::set<std::string> kExtensions = {".mp3", ".m4a", ".mp4", ".aac", ".flac", ".ogg", ".opus", ".wav", ".wma", ".aiff"};

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

int64_t modifiedAt(const std::filesystem::path& path) {
    const auto time = std::filesystem::last_write_time(path).time_since_epoch().count();
    return static_cast<int64_t>(time);
}

void saveCover(const TagLib::FileRef& file, const std::filesystem::path& destination) {
    if (std::filesystem::exists(destination)) return;
    for (const auto& picture : file.complexProperties("PICTURE")) {
        bool ok = false;
        const auto data = picture.value("data").toByteVector(&ok);
        if (!ok || data.isEmpty()) continue;
        std::error_code ec;
        std::filesystem::create_directories(destination.parent_path(), ec);
        static std::atomic<uint64_t> counter{0};
        const auto temporary = destination.string() + ".tmp." + std::to_string(getpid()) + "." +
                               std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output.good()) return;
        output.write(data.data(), static_cast<std::streamsize>(data.size()));
        output.close();
        std::filesystem::rename(temporary, destination, ec);
        return;
    }
}

Track readTags(const std::filesystem::path& path, const Paths& paths) {
    TagLib::FileRef file(path.c_str());
    Track track;
    track.source = TrackSource::Local;
    track.location = path.string();
    track.id = trackIdForPath(track.location);
    track.title = path.stem().string();
    track.artist = "Unknown Artist";
    const auto status = std::filesystem::status(path);
    track.fileSize = static_cast<int64_t>(std::filesystem::file_size(path));
    track.modifiedAt = modifiedAt(path);
    (void)status;

    if (!file.isNull() && file.tag()) {
        const auto title = file.tag()->title().toCString(true);
        const auto artist = file.tag()->artist().toCString(true);
        const auto album = file.tag()->album().toCString(true);
        if (title != nullptr && *title != '\0') track.title = title;
        if (artist != nullptr && *artist != '\0') track.artist = artist;
        if (album != nullptr && *album != '\0') track.album = album;
        if (file.audioProperties()) track.durationMs = static_cast<int64_t>(file.audioProperties()->lengthInMilliseconds());
        saveCover(file, paths.artPath(track.id));
    }
    track.durationText = prettyDuration(track.durationMs);
    return track;
}

}  // namespace

LocalScanner::LocalScanner(LibraryStore& store, Paths paths) : store_(store), paths_(std::move(paths)) {}

std::vector<Track> LocalScanner::scan(const std::vector<std::filesystem::path>& roots) {
    auto cached = store_.localTracks();
    std::vector<Track> result;
    std::vector<Track> updated;

    for (const auto& root : roots) {
        std::error_code ec;
        if (!std::filesystem::exists(root, ec)) continue;
        if (std::filesystem::is_regular_file(root, ec)) {
            if (kExtensions.count(lower(root.extension().string())) == 0) continue;
            updated.push_back(readTags(root, paths_));
            continue;
        }
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            if (kExtensions.count(lower(entry.path().extension().string())) == 0) continue;
            updated.push_back(readTags(entry.path(), paths_));
        }
    }

    std::sort(updated.begin(), updated.end(), [](const Track& a, const Track& b) {
        return a.location < b.location;
    });
    updated.erase(std::unique(updated.begin(), updated.end(), [](const Track& a, const Track& b) {
        return a.location == b.location;
    }), updated.end());

    std::set<std::string> seen;
    std::unordered_map<std::string, size_t> cachedByLocation;
    for (size_t i = 0; i < cached.size(); ++i) cachedByLocation.emplace(cached[i].location, i);
    for (const auto& track : updated) {
        seen.insert(track.location);
        const auto it = cachedByLocation.find(track.location);
        if (it == cachedByLocation.end()) {
            result.push_back(track);
            continue;
        }
        const auto& old = cached[it->second];
        result.push_back(old.fileSize == track.fileSize && old.modifiedAt == track.modifiedAt ? old : track);
    }
    for (const auto& old : cached) {
        if (seen.count(old.location) == 0 && std::filesystem::exists(old.location)) result.push_back(old);
    }

    std::sort(result.begin(), result.end(), [](const Track& a, const Track& b) {
        return a.title < b.title;
    });
    store_.saveLocalTracks(result);
    store_.remember(result);
    return result;
}

std::vector<Track> LocalScanner::cached() const {
    return store_.localTracks();
}

}  // namespace resona
