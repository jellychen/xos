/**
 * @file sqlite-connection.h
 * @brief Shares native connection lifetime and transaction state with statements.
 */

#ifndef NXR_COMPONENTS_STORE_DB_SQLITE_CONNECTION_H
#define NXR_COMPONENTS_STORE_DB_SQLITE_CONNECTION_H

#include <array>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <string_view>

struct sqlite3;
struct sqlite3_stmt;

namespace XOS::Db::Detail {

/**
 * @brief Internal state shared by a database and all of its statements.
 */
struct Connection {
    /**
     * @brief Reserve connection state before a native handle is opened.
     * @param file Owned absolute path, or an empty path for an untracked connection.
     */
    explicit Connection(std::filesystem::path&& file) noexcept;

    /**
     * @brief Owns the native SQLite connection.
     */
    std::unique_ptr<sqlite3, int (*)(sqlite3*)> handle_;

    /**
     * @brief Absolute database path for file connections, empty for memory databases.
     */
    std::filesystem::path file_;

    /**
     * @brief Number of currently active InTransaction callbacks.
     */
    std::size_t transaction_depth_ = 0;

    /**
     * @brief Set by SQLite's authorizer when the current compilation observes transaction SQL.
     */
    bool prepared_transaction_control_ = false;

    /**
     * @brief Idle ORM statements, from least to most recently returned.
     */
    std::array<sqlite3_stmt*, 16> idle_statements_{};

    /**
     * @brief Number of occupied slots at the beginning of the statement cache.
     */
    std::size_t idle_count_ = 0;

    /**
     * @brief Finalize idle statements before releasing the SQLite connection.
     */
    ~Connection();

    /**
     * @brief Transfer a matching idle statement to a new owner.
     * @param sql Generated SQL for an ORM operation.
     * @return A statement to adopt, or null if it must be compiled.
     */
    [[nodiscard]] sqlite3_stmt* TakeStatement(std::string_view sql) noexcept;

    /**
     * @brief Adopt a reset statement, evicting the oldest entry if needed.
     * @param statement A prepared statement with cleared bindings.
     */
    void StoreStatement(sqlite3_stmt* statement) noexcept;

    /**
     * @brief Finalize all idle statements before closing the native handle.
     */
    void ClearStatements() noexcept;

    /**
     * @brief Reject execution if SQLite has implicitly aborted a managed transaction.
     * @throws std::logic_error If a managed scope lost its SQLite transaction.
     */
    void CheckTransaction() const;
};

}  // namespace XOS::Db::Detail

#endif
