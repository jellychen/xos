/**
 * @file database.h
 * @brief Connection and live handle ownership shared by one cache directory.
 */

#ifndef CACHE_DISK_DATABASE_H
#define CACHE_DISK_DATABASE_H

#include "stats.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <unordered_map>

struct sqlite3;

namespace XOS::CacheDisk {

class Entry;

namespace Detail {

/**
 * @brief Serializes SQLite and handle registration for a physical database.
 */
struct Database {
    /**
     * @brief Reuses an open directory or takes exclusive ownership of its database.
     * @param directory Local directory, created on demand.
     * @return Shared state retained by caches and entries.
     * @throws std::runtime_error If the database cannot be initialized.
     */
    static std::shared_ptr<Database> Open(const std::filesystem::path& directory);

    /**
     * @brief Releases the connection after the last operation and entry.
     */
    ~Database();

    /**
     * @brief Opens a private in-memory database using the disk schema.
     * @return New isolated database.
     */
    static std::shared_ptr<Database> Memory();

private:

    /**
     * @brief Creates a connection and initializes its storage and temporary tables.
     * @param path UTF-8 SQLite path or the private memory name.
     * @return Initialized connection.
     * @throws std::runtime_error On lock failure or schema errors.
     */
    static std::shared_ptr<Database> Connect(const char* path);

public:

    /**
     * @brief Protects the connection and handle registry, including final release.
     */
    std::mutex mutex_;

    /**
     * @brief Operation counters under the connection lock.
     */
    Stats activity_;

    /**
     * @brief Owned SQLite connection, null until opened.
     */
    sqlite3* db_ = nullptr;

    /**
     * @brief At most one live entry object per physical row.
     */
    std::unordered_map<std::int64_t, std::weak_ptr<Entry>> handles_;
};

}
}

#endif
