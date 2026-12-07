/**
 * @file kv-env.cc
 * @brief Preserves storage failures when LevelDB opens a data file.
 */

#include "kv-env.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <utility>

#include <leveldb/env.h>

namespace XOS::Detail {

namespace {

/**
 * @brief Preserve the difference between a missing file and a missing key.
 * @param status Result of the underlying filesystem operation.
 * @return The result, with a missing file mapped to an I/O error.
 */
leveldb::Status FileStatus(leveldb::Status status) {
    // DB::Get can propagate a file-level NotFound with the same status code as a lookup miss.
    if (status.IsNotFound()) {
        return leveldb::Status::IOError("Missing local store data file", status.ToString());
    }
    return status;
}

/**
 * @brief Owns a table file and normalizes errors when it is reopened for reading.
 */
struct LocalStoreFile final : leveldb::RandomAccessFile {
    /**
     * @brief Adopt a file opened by the platform's LevelDB environment.
     * @param file Owned platform file to read through this adapter.
     */
    explicit LocalStoreFile(std::unique_ptr<leveldb::RandomAccessFile> file) noexcept
        : file_(std::move(file)) {
    }

    /**
     * @brief Read through the platform handle and normalize any file failure.
     * @param offset Starting byte offset in the file.
     * @param size Maximum number of bytes to read.
     * @param result Receives the platform's view of the bytes read.
     * @param scratch Platform scratch buffer containing at least size bytes.
     * @return The result, with a missing backing file reported as an I/O error.
     */
    leveldb::Status Read(
        std::uint64_t   offset,
        std::size_t     size,
        leveldb::Slice* result,
        char*           scratch) const override {
        // Some LevelDB handles reopen the file on each read instead of retaining a descriptor.
        return FileStatus(file_->Read(offset, size, result, scratch));
    }

private:

    /**
     * @brief The platform file remains alive for all reads made through this adapter.
     */
    std::unique_ptr<leveldb::RandomAccessFile> file_;
};

/**
 * @brief Distinguishes a missing LevelDB data file from a missing key.
 */
class LocalStoreEnv final : public leveldb::EnvWrapper {
public:

    /**
     * @brief Use the platform's default LevelDB filesystem and scheduling services.
     */
    LocalStoreEnv() : EnvWrapper(leveldb::Env::Default()) {
    }

    /**
     * @brief Open a table file while preserving file failures as I/O errors.
     * @param filename Path supplied by LevelDB.
     * @param file Receives an owned file handle on success or null on failure.
     * @return The open result, with a missing file reported as an I/O error.
     */
    leveldb::Status NewRandomAccessFile(
        const std::string&          filename,
        leveldb::RandomAccessFile** file) override {
        // Keep the output empty on failure and adopt the platform handle before wrapping it.
        *file                          = nullptr;
        leveldb::RandomAccessFile* raw = nullptr;
        auto status                    = FileStatus(target()->NewRandomAccessFile(filename, &raw));
        std::unique_ptr<leveldb::RandomAccessFile> opened(raw);
        if (!status.ok()) {
            return status;
        }

        // Return a storage error if the adapter cannot be allocated inside LevelDB's callback.
        *file = new (std::nothrow) LocalStoreFile(std::move(opened));
        if (*file == nullptr) {
            return leveldb::Status::IOError("Could not allocate local store data file handle");
        }
        return status;
    }
};

}  // namespace

/**
 * @brief Encode a path using the conventions of the platform's LevelDB filesystem adapter.
 * @param path A native filesystem path.
 * @return UTF-8 on Windows and native path bytes on POSIX.
 */
std::string StorePathName(const std::filesystem::path& path) {
#if defined(_WIN32) && !defined(__CYGWIN__)
    // The patched Windows environment transcodes UTF-8 to UTF-16 at the Win32 boundary.
    const auto name = path.u8string();
    return {reinterpret_cast<const char*>(name.data()), name.size()};
#else
    return path.native();
#endif
}

/**
 * @brief Share one adapter between database handles and their background workers.
 * @return A borrowed LevelDB environment constructed before the first store opens its database.
 */
leveldb::Env& GetLocalStoreEnv() {
    // Construction occurs on the first open, before any of its worker threads use the adapter.
    static LocalStoreEnv env;
    return env;
}

}  // namespace XOS::Detail
