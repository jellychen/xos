/**
 * @file transaction.h
 * @brief Serializes cache operations across threads and SQLite connections.
 */

#ifndef CACHE_DISK_TRANSACTION_H
#define CACHE_DISK_TRANSACTION_H

#include "statement.h"

#include <mutex>

namespace XOS::CacheDisk::Detail {

/**
 * @brief Acquires the writer reservation before inspecting any mutable entry.
 */
class Transaction {
public:

    /**
     * @brief Starts an atomic cache operation.
     * @param mutex Connection lock held until destruction.
     * @param db Borrowed SQLite connection.
     * @throws std::runtime_error If the writer reservation fails.
     */
    Transaction(std::mutex& mutex, sqlite3* db) : lock_(mutex), db_(db) {
        Statement(db_, "BEGIN IMMEDIATE").Next();
    }

    /**
     * @brief Discards unfinished changes on errors and early exits.
     */
    ~Transaction() {
        if (!sqlite3_get_autocommit(db_)) {
            sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
        }
    }

    /**
     * @brief Publishes data, accounting and eviction together.
     * @throws std::runtime_error If SQLite cannot commit.
     */
    void Commit() {
        Statement(db_, "COMMIT").Next();
    }

private:

    /**
     * @brief Guards all statements on this connection.
     */
    std::lock_guard<std::mutex> lock_;

    /**
     * @brief Connection owned by the enclosing cache.
     */
    sqlite3* db_;
};

}

#endif
