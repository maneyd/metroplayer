#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "domain/models.hpp"
#include "storage/library_store.hpp"
#include "storage/paths.hpp"

namespace resona {

class LocalScanner {
public:
    LocalScanner(LibraryStore& store, Paths paths);

    std::vector<Track> scan(const std::vector<std::filesystem::path>& roots);
    std::vector<Track> cached() const;

private:
    LibraryStore& store_;
    Paths paths_;
};

}  // namespace resona
