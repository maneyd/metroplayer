#include "storage/json_store.hpp"

#include <atomic>
#include <fstream>
#include <unistd.h>
#include <utility>

namespace resona {

JsonFile::JsonFile(std::filesystem::path path) : path_(std::move(path)) {}

nlohmann::json JsonFile::load(nlohmann::json fallback) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (loaded_) return cache_;
    std::ifstream input(path_);
    if (input.good()) {
        try {
            input >> cache_;
            loaded_ = true;
            return cache_;
        } catch (const nlohmann::json::exception&) {
        }
    }
    cache_ = std::move(fallback);
    loaded_ = true;
    return cache_;
}

void JsonFile::save(const nlohmann::json& value) const {
    std::lock_guard<std::mutex> lock(mutex_);
    cache_ = value;
    loaded_ = true;
    std::filesystem::create_directories(path_.parent_path());
    static std::atomic<uint64_t> counter{0};
    const auto temp = path_.string() + ".tmp." + std::to_string(getpid()) + "." +
                      std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
    std::ofstream output(temp, std::ios::trunc);
    output << value.dump(2) << '\n';
    output.close();
    std::filesystem::rename(temp, path_);
}

}  // namespace resona
