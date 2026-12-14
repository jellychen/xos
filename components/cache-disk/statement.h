/**
 * @file statement.h
 * @brief Scoped SQLite execution for cache transactions.
 */

#ifndef CACHE_DISK_STATEMENT_H
#define CACHE_DISK_STATEMENT_H

#include <sqlite3.h>

#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace XOS::CacheDisk::Detail {

/**
 * @brief Owns one prepared statement until the current operation completes.
 */
class Statement {
public:

    /**
     * @brief Prepares SQL and copies all binary arguments before stepping.
     * @param db Borrowed connection held under the cache mutex.
     * @param sql Null-terminated SQL with numbered parameters.
     * @param args Binary strings or signed integers in parameter order.
     * @throws std::runtime_error On prepare or binding failure.
     */
    template <typename... Args>
    Statement(sqlite3* db, const char* sql, const Args&... args) {
        if (sqlite3_prepare_v2(db, sql, -1, &handle_, nullptr) != SQLITE_OK) {
            throw std::runtime_error(sqlite3_errmsg(db));
        }

        /*
         * A failed constructor cannot rely on the destructor to finalize the statement.
         */
        [[maybe_unused]] int index = 0;
        if (!(... && Bind(++index, args))) {
            sqlite3_finalize(handle_);
            throw std::runtime_error("Cannot bind cache parameters");
        }
    }

    /**
     * @brief Releases the cursor and its snapshots.
     */
    ~Statement() {
        sqlite3_finalize(handle_);
    }

    /**
     * @brief Prevents sharing cursor ownership.
     */
    Statement(const Statement&) = delete;

    /**
     * @brief Prevents replacement of an active cursor.
     */
    Statement& operator=(const Statement&) = delete;

    /**
     * @brief Advances a query or executes a mutation.
     * @return True for a result row and false at completion.
     * @throws std::runtime_error On database errors.
     */
    bool Next() {
        const int result = sqlite3_step(handle_);
        if (result != SQLITE_ROW && result != SQLITE_DONE) {
            throw std::runtime_error(sqlite3_errmsg(sqlite3_db_handle(handle_)));
        }
        return result == SQLITE_ROW;
    }

    /**
     * @brief Reads an integer from the current row.
     * @param column Zero-based result index.
     * @return Signed column value, or zero for SQL NULL.
     */
    [[nodiscard]] std::int64_t Number(int column = 0) const {
        return sqlite3_column_int64(handle_, column);
    }

    /**
     * @brief Borrows bytes until the next step or destruction.
     * @param column Zero-based result index.
     * @return Binary column view.
     * @throws std::runtime_error If the binary value is unavailable.
     */
    [[nodiscard]] std::string_view Bytes(int column) const {
        const auto* data = static_cast<const char*>(sqlite3_column_blob(handle_, column));
        if (!data) {
            throw std::runtime_error("Missing cache bytes");
        }
        return {data, static_cast<std::size_t>(sqlite3_column_bytes(handle_, column))};
    }

private:

    /**
     * @brief Copies a key or chunk without text encoding conversions.
     * @param index One-based parameter index.
     * @param value Nonempty binary data.
     * @return True on successful binding.
     */
    bool Bind(int index, std::string_view value) {
        return sqlite3_bind_blob64(handle_, index, value.data(), value.size(), SQLITE_TRANSIENT) ==
               SQLITE_OK;
    }

    /**
     * @brief Binds an offset, timestamp or counter.
     * @param index One-based parameter index.
     * @param value Signed database value.
     * @return True on successful binding.
     */
    bool Bind(int index, std::int64_t value) {
        return sqlite3_bind_int64(handle_, index, value) == SQLITE_OK;
    }

    /**
     * @brief Sole owned SQLite cursor.
     */
    sqlite3_stmt* handle_ = nullptr;
};

}

#endif
