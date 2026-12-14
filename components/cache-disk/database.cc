/**
 * @file database.cc
 * @brief Owns the directory lock, schema migration and crash cleanup.
 */

#include "database.h"

#include <sqlite3.h>

#include <map>
#include <stdexcept>

namespace XOS::CacheDisk::Detail {

/**
 * @brief Shares a database by canonical path within the process.
 * @param directory Writable cache directory.
 * @return Shared connection with the schema installed.
 * @throws std::runtime_error If SQLite cannot obtain the directory or install the schema.
 */
std::shared_ptr<Database> Database::Open(const std::filesystem::path& directory) {
    /*
     * Never purge detached rows while another user still holds an entry.
     * SQLite exclusive locking extends this guarantee across processes.
     */
    static std::mutex                                               registryMutex;
    static std::map<std::filesystem::path, std::weak_ptr<Database>> registry;
    if (directory.empty()) {
        throw std::invalid_argument("Empty cache directory");
    }
    std::filesystem::create_directories(directory);
    const auto      root = std::filesystem::canonical(directory);
    std::lock_guard lock(registryMutex);
    if (auto existing = registry[root].lock()) {
        return existing;
    }
    std::erase_if(registry, [](const auto& pair) { return pair.second.expired(); });

    const auto path  = (root / "cache-v1.sqlite3").u8string();
    auto       state = Connect(reinterpret_cast<const char*>(path.c_str()));
    registry[root]   = state;
    return state;
}

/**
 * @brief Creates a separate in-memory database for each call.
 * @return Shared state for one memory cache.
 */
std::shared_ptr<Database> Database::Memory() {
    return Connect(":memory:");
}

/**
 * @brief Installs the generation registry, index and activity counters.
 * @param path Borrowed UTF-8 SQLite filename.
 * @return Owned connection with the schema initialized.
 * @throws std::runtime_error On open or setup failure.
 */
std::shared_ptr<Database> Database::Connect(const char* path) {
    /*
     * Blob keys are public. Integer keys identify detached generations until
     * the final handle closes. An interrupted process leaves no live pins.
     */
    auto state = std::make_shared<Database>();
    if (sqlite3_open_v2(path, &state->db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) !=
        SQLITE_OK) {
        throw std::runtime_error(sqlite3_errmsg(state->db_));
    }
    sqlite3_busy_timeout(state->db_, 5000);
    if (sqlite3_exec(
            state->db_,
            R"sql(
            PRAGMA foreign_keys=ON;
            PRAGMA temp_store=MEMORY;
            PRAGMA locking_mode=EXCLUSIVE;
            PRAGMA auto_vacuum=FULL;
            BEGIN IMMEDIATE;
            CREATE TABLE IF NOT EXISTS limits_cache(
                singleton INTEGER PRIMARY KEY CHECK(singleton=1),budget INTEGER,used INTEGER);
            INSERT OR IGNORE INTO limits_cache VALUES(1,0,0);
            CREATE TABLE IF NOT EXISTS entries(
                id INTEGER PRIMARY KEY,key BLOB UNIQUE NOT NULL,cost INTEGER NOT NULL,
                a INTEGER DEFAULT 0,b INTEGER DEFAULT 0,c INTEGER DEFAULT 0,
                stamp INTEGER DEFAULT 0,rank INTEGER DEFAULT 0);
            CREATE INDEX IF NOT EXISTS recency ON entries(rank);
            CREATE INDEX IF NOT EXISTS access_time ON entries(stamp);
            CREATE TABLE IF NOT EXISTS chunks(
                owner INTEGER REFERENCES entries(id) ON DELETE CASCADE,
                stream INTEGER,pos INTEGER,data BLOB NOT NULL,hash INTEGER NOT NULL,
                PRIMARY KEY(owner,stream,pos)) WITHOUT ROWID;
            CREATE TRIGGER IF NOT EXISTS charge AFTER INSERT ON entries BEGIN
                UPDATE limits_cache SET used=used+new.cost;
            END;
            CREATE TRIGGER IF NOT EXISTS adjust AFTER UPDATE OF cost ON entries BEGIN
                UPDATE limits_cache SET used=used-old.cost+new.cost;
            END;
            CREATE TRIGGER IF NOT EXISTS release_cost AFTER DELETE ON entries BEGIN
                UPDATE limits_cache SET used=used-old.cost;
            END;
            CREATE TABLE IF NOT EXISTS attributes(
                owner INTEGER PRIMARY KEY REFERENCES entries(id) ON DELETE CASCADE,
                mode INTEGER DEFAULT 0, hint INTEGER DEFAULT 0);
            CREATE TEMP TABLE pins(owner INTEGER PRIMARY KEY);
            CREATE TEMP TRIGGER reclaim AFTER UPDATE OF key ON entries
            WHEN typeof(new.key)='integer' AND NOT EXISTS(SELECT 1 FROM pins WHERE owner=new.id)
            BEGIN
                DELETE FROM entries WHERE id=new.id;
            END;
            DELETE FROM entries WHERE typeof(key)='integer';
            INSERT OR IGNORE INTO attributes(owner,mode)
                SELECT id,CASE WHEN b>0 OR c>0 THEN 1 WHEN cost>length(key)+a THEN 2 ELSE 0 END
                FROM entries;
            CREATE TEMP TABLE activity(evictions INTEGER);
            INSERT INTO activity VALUES(0);
            CREATE TEMP TABLE hints(key BLOB PRIMARY KEY,hint INTEGER) WITHOUT ROWID;
            INSERT INTO hints SELECT key,hint FROM entries JOIN attributes ON id=owner WHERE hint>0;
            CREATE TEMP TRIGGER forget_hint AFTER UPDATE OF key ON entries BEGIN
                DELETE FROM hints WHERE key=old.key;
            END;
            CREATE TEMP TRIGGER update_hint AFTER UPDATE OF hint ON attributes BEGIN
                INSERT OR REPLACE INTO hints SELECT key,new.hint FROM entries
                    WHERE id=new.owner AND typeof(key)='blob';
            END;
            COMMIT;
        )sql",
            nullptr,
            nullptr,
            nullptr) != SQLITE_OK) {
        throw std::runtime_error(sqlite3_errmsg(state->db_));
    }
    return state;
}

/**
 * @brief Closes the exclusive database and releases the file lock.
 */
Database::~Database() {
    sqlite3_close(db_);
}

}
