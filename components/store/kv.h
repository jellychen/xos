/**
 * @file kv.h
 * @brief Declares a persistent string store with a localStorage-style interface.
 */

#ifndef NXR_COMPONENTS_STORE_KV_H
#define NXR_COMPONENTS_STORE_KV_H

#include "system-support.h"

#if !defined(XOS_STORE_HAS_LEVELDB) || XOS_STORE_HAS_LEVELDB

#include <cstddef>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace leveldb {

class DB;

}  // namespace leveldb

namespace XOS {

/**
 * @brief Opens a directory-backed store of string keys and values.
 * @details Each database directory can be opened by one instance at a time. Share that instance
 *          across threads and finish outstanding calls before destroying it. Each operation is
 *          synchronous. Keys and values are stored byte for byte, including empty strings.
 * @code
 * XOS::LocalStore store("app-data/preferences");
 * store.SetItem("theme", "dark");
 * const auto theme = store.GetItem("theme").value_or("system");
 * @endcode
 */
class LocalStore final {
public:

    /**
     * @brief Open or create the database and its parent directories.
     * @param dataPath Dedicated database directory, absolute or relative to the working directory.
     * @details A new database can use an empty directory or one containing only files left by
     *     an interrupted first initialization.
     * @throws std::invalid_argument If the path is empty or contains a null byte.
     * @throws std::filesystem::filesystem_error If the directory cannot be prepared.
     * @throws std::runtime_error If the directory is already open in this process, contains
     *     existing files without a database manifest pointer, or cannot be opened by LevelDB.
     */
    explicit LocalStore(const std::filesystem::path& dataPath);

    /**
     * @brief Close the database and release its directory lock.
     */
    ~LocalStore();

    /**
     * @brief Read a value by key.
     * @param key Key bytes borrowed for this call.
     * @return The owned value, or std::nullopt if the key is absent.
     * @throws std::length_error If the key exceeds the encoding limit.
     * @throws std::runtime_error If LevelDB cannot read the value.
     */
    [[nodiscard]] std::optional<std::string> GetItem(std::string_view key) const;

    /**
     * @brief Insert or replace a value and sync the write to disk.
     * @param key Key bytes borrowed for this call.
     * @param value Value bytes borrowed for this call.
     * @throws std::length_error If the combined key and value exceed the encoding limit.
     * @throws std::runtime_error If LevelDB cannot persist the value.
     */
    void SetItem(std::string_view key, std::string_view value);

    /**
     * @brief Remove a key if present and sync the deletion to disk.
     * @param key Key bytes borrowed for this call.
     * @throws std::length_error If the key exceeds the encoding limit.
     * @throws std::runtime_error If LevelDB cannot persist the deletion.
     */
    void RemoveItem(std::string_view key);

    /**
     * @brief Atomically remove all entries and sync the deletions to disk.
     * @throws std::length_error If the entry count exceeds LevelDB's batch limit.
     * @throws std::runtime_error If LevelDB cannot scan or clear the database.
     */
    void Clear();

    /**
     * @brief Count the entries by scanning a consistent view of the database.
     * @return The number of stored keys.
     * @throws std::runtime_error If LevelDB cannot complete the scan.
     */
    [[nodiscard]] std::size_t Length() const;

    /**
     * @brief Scan for a key at a zero-based index in bytewise lexicographic order.
     * @param index Position within the current set of keys.
     * @return The owned key, or std::nullopt if the index is out of range.
     * @throws std::runtime_error If LevelDB cannot complete the scan.
     */
    [[nodiscard]] std::optional<std::string> Key(std::size_t index) const;

private:

    /**
     * @brief Canonical database directory kept registered until after the handle closes.
     */
    std::filesystem::path directory_;

    /**
     * @brief Database handle owning an exclusive lock on its directory.
     */
    std::unique_ptr<leveldb::DB> db_;

    /**
     * @brief Serializes mutations with the full scan and deletion batch in Clear.
     */
    std::mutex write_mutex_;
};

}  // namespace XOS

#endif  // LevelDB API

#endif
