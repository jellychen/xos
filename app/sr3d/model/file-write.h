/**
 * @file file-write.h
 * @brief Commit a complete, validated sibling file without truncating the previous version.
 */
#ifndef APP_SR3D_MODEL_FILE_WRITE_H
#define APP_SR3D_MODEL_FILE_WRITE_H
#include <filesystem>
#include <chrono>
#include <atomic>

namespace XOS::Sr3d::Detail {
/** @brief Use a private temporary directory on the destination volume. */
template <typename Writer>
bool CommitFile(const std::filesystem::path& path, Writer writer) {
    namespace fs = std::filesystem;
    static std::atomic_uint64_t counter{};
    const auto                  tag = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto                  dir =
        path.parent_path() / (".sr3d-" + std::to_string(tag) + "-" + std::to_string(counter++));
    std::error_code ec;
    if (path.filename().empty() || !fs::create_directory(dir, ec)) {
        return false;
    }
    const auto tmp = dir / path.filename();
    bool       ok  = false;
    try {
        if (writer(tmp) && fs::file_size(tmp) > 0) {
            fs::rename(tmp, path, ec);
            ok = !ec;
        }
    } catch (...) {
        ok = false;
    }
    fs::remove(tmp, ec);
    fs::remove(dir, ec);
    return ok;
}
}
#endif
