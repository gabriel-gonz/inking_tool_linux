#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace mint_ink {

// Tracks the last successfully observed on-disk version of a presentation.
// Call observe only after both filesystem metadata queries succeed.
class DocumentFingerprint {
public:
    [[nodiscard]] bool observe(const std::string& path,
                               std::uintmax_t size,
                               std::filesystem::file_time_type modified) {
        const bool changed = !initialized_ || path_ != path ||
            size_ != size || modified_ != modified;
        path_ = path;
        size_ = size;
        modified_ = modified;
        initialized_ = true;
        return changed;
    }

private:
    std::string path_;
    std::uintmax_t size_{0};
    std::filesystem::file_time_type modified_{};
    bool initialized_{false};
};

}  // namespace mint_ink
