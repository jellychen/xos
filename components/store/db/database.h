/**
 * @file database.h
 * @brief Declares a SQLite connection with parameterized access and scoped transactions.
 */

#ifndef NXR_COMPONENTS_STORE_DB_DATABASE_H
#define NXR_COMPONENTS_STORE_DB_DATABASE_H

#include "system-support.h"

#if !defined(XOS_STORE_HAS_SQLITE) || XOS_STORE_HAS_SQLITE

#include "sql-error.h"
#include "statement.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

struct sqlite3;

namespace XOS::Db {

template <class Model, class Field>
struct ColumnMapping;

/**
 * @brief Selects how a file-backed database may be opened.
 */
enum class OpenMode {
    READ_WRITE_CREATE,  ///< Open an existing file or create it.
    READ_WRITE,         ///< Open an existing file for writes.
    READ_ONLY,          ///< Open an existing file for reads.
};

/**
 * @brief Configures a single SQLite connection.
 */
struct OpenOptions {
    /**
     * @brief Access and file-creation policy for an on-disk database.
     */
    OpenMode mode_ = OpenMode::READ_WRITE_CREATE;

    /**
     * @brief Maximum wait in milliseconds when SQLite retries a database lock.
     */
    std::chrono::milliseconds busy_timeout_{5000};

    /**
     * @brief Request write-ahead logging when opening a writable file.
     */
    bool wal_ = false;
};

/**
 * @brief Owns a SQLite connection with foreign-key enforcement enabled.
 * @details Use separate connections for concurrent workers, and serialize operations on the
 *     same connection and its statements, including the full lifetime of a transaction callback.
 */
class Database final {
public:

    /**
     * @brief Construct a closed connection that can be opened later.
     */
    Database() noexcept = default;

    /**
     * @brief Open or create a database at the given filesystem location.
     * @param path Path to the database file. The parent directory must already exist.
     * @param options Access mode and lock wait time.
     * @throws std::invalid_argument If the path or connection options are invalid.
     * @throws SqlError If SQLite cannot open or configure the connection.
     */
    explicit Database(const std::filesystem::path& path, const OpenOptions& options = {});

    /**
     * @brief Disable copying of the connection owner.
     */
    Database(const Database&) = delete;

    /**
     * @brief Disable rebinding a connection with active operations.
     */
    Database& operator=(const Database&) = delete;

    /**
     * @brief Open a private, transient in-memory database.
     * @return An initialized database.
     */
    [[nodiscard]] static Database OpenMemory();

    /**
     * @brief Open a database on a closed connection.
     * @param path Native path to the database file.
     * @param options Access mode and lock wait time.
     */
    void Open(const std::filesystem::path& path, const OpenOptions& options = {});

    /**
     * @brief Report whether this connection is open.
     * @return True while the database is available for operations.
     */
    [[nodiscard]] bool IsOpen() const noexcept;

    /**
     * @brief Close the connection. Closing an already closed connection is harmless.
     * @throws std::logic_error If a live statement or transaction prevents closure.
     * @throws SqlError If SQLite cannot close the native connection.
     */
    void Close();

    /**
     * @brief Atomically initialize or migrate the database to a schema version.
     * @param version Desired positive version stored in SQLite's user_version field.
     * @param migrate Callback receiving the connection and the previous version.
     * @details The callback runs once for a version upgrade under a writer lock. SQLite control
     *     statements that commit, roll back, or manipulate savepoints are rejected in the callback.
     * @throws std::logic_error If a newer schema exists or a transaction is already active.
     */
    void Initialize(int version, const std::function<void(Database&, int)>& migrate);

    /**
     * @brief Map an object to a table on this connection.
     * @tparam Model Object containing the mapped fields.
     * @tparam Key Type of the primary key.
     * @tparam Fields Types of the remaining columns.
     * @param name Table identifier.
     * @param key Primary key mapping.
     * @param columns Other columns in their mapping order.
     * @return A typed table that borrows this database. Include table.h to use it.
     */
    template <class Model, class Key, class... Fields>
    [[nodiscard]] auto MapTable(
        std::string_view          name,
        ColumnMapping<Model, Key> key,
        ColumnMapping<Model, Fields>... columns) &;

    /**
     * @brief Create all supplied mapped tables atomically as schema version one.
     * @tparam Tables Types produced by MakeTable.
     * @param tables Mappings attached to this connection, in creation order.
     * @throws std::invalid_argument If a table belongs to another database.
     */
    template <class... Tables>
        requires(sizeof...(Tables) > 0)
    void InitializeTables(const Tables&... tables) {
        if (((&tables.database_ != this) || ...)) {
            throw std::invalid_argument(
                "SQLite schema tables must share the initiating connection");
        }
        Initialize(1, [&](Database&, int) { (tables.Create(), ...); });
    }

    /**
     * @brief Run SQLite's pager flush and a full checkpoint of the main database's WAL.
     * @details Connections default to synchronous FULL. Commit pending writes first.
     * @throws SqlError If a lock prevents checkpointing or synchronization fails.
     * @throws std::logic_error If the connection is closed or a transaction is active.
     */
    void Flush() const;

    /**
     * @brief Remove a closed SQLite database file.
     * @param path Native path to an existing database file.
     * @return True when the file was removed, false when it was absent.
     * @pre All callers and processes must have closed the database and must prevent new opens
     *     until this operation returns.
     */
    [[nodiscard]] static bool Destroy(const std::filesystem::path& path);

    /**
     * @brief Prepare a single SQL statement for streaming or reuse.
     * @param sql SQL with optional positional or named parameters.
     * @return The statement, which may outlive the Database object.
     * @throws std::invalid_argument If SQL is empty or contains more than one statement.
     * @throws SqlError If SQLite cannot compile the SQL.
     */
    [[nodiscard]] Statement Prepare(std::string_view sql) const;

    /**
     * @brief Execute one command after binding all positional parameters.
     * @tparam Args Supported binding types.
     * @param sql SQL that returns no result columns.
     * @param args Values bound in parameter index order.
     */
    template <class... Args>
    void Execute(std::string_view sql, const Args&... args) const {
        auto statement = Prepare(sql);
        statement.BindAll(args...);
        statement.Execute();
    }

    /**
     * @brief Visit every row without accumulating a result in memory.
     * @tparam Visitor Callable receiving const Statement&.
     * @tparam Args Supported binding types.
     * @param sql Query with result columns.
     * @param visit Called once for each current row.
     * @param args Values bound in parameter index order.
     */
    template <class Visitor, class... Args>
    void ForEach(std::string_view sql, Visitor&& visit, const Args&... args) const {
        auto statement = PrepareQuery(sql);
        statement.BindAll(args...);
        while (statement.Step()) {
            std::invoke(visit, std::as_const(statement));
        }
    }

    /**
     * @brief Collect the rows of a query into owned C++ values.
     * @tparam Mapper Callable that constructs a result from const Statement&.
     * @tparam Args Supported binding types.
     * @param sql Query with result columns.
     * @param map Function that maps each row to an owned value.
     * @param args Values bound in parameter index order.
     * @return All mapped rows, including an empty vector when none matched.
     */
    template <class Mapper, class... Args>
    [[nodiscard]] auto Query(std::string_view sql, Mapper&& map, const Args&... args) const {
        using Model = std::remove_cvref_t<std::invoke_result_t<Mapper&, const Statement&>>;
        std::vector<Model> rows;
        ForEach(
            sql, [&](const Statement& row) { rows.emplace_back(std::invoke(map, row)); }, args...);
        return rows;
    }

    /**
     * @brief Return a mapped row from a query that may produce at most one row.
     * @tparam Mapper Callable that constructs a result from const Statement&.
     * @tparam Args Supported binding types.
     * @param sql Query with result columns.
     * @param map Function that maps the row to an owned value.
     * @param args Values bound in parameter index order.
     * @return The mapped result or an empty optional if nothing matched.
     * @throws std::logic_error If a second row is returned.
     */
    template <class Mapper, class... Args>
    [[nodiscard]] auto QueryOne(std::string_view sql, Mapper&& map, const Args&... args) const {
        auto statement = PrepareQuery(sql);
        statement.BindAll(args...);
        return ReadOne(statement, std::forward<Mapper>(map));
    }

    /**
     * @brief Commit on callback success and roll back on exceptions, including commit failure.
     * @param work Callback that runs on this connection.
     * @details Nested calls use savepoints. Direct transaction and savepoint commands are rejected
     *     in the callback. A SQLite error that aborts the whole transaction can invalidate outer
     *     savepoints as well. After that, this connection rejects additional SQL until the
     *     managed transaction scopes unwind.
     */
    void InTransaction(const std::function<void(Database&)>& work);

    /**
     * @brief Acquire the SQLite writer before invoking a read-then-write callback.
     * @param work Callback that runs on this connection.
     * @details Nested calls use a savepoint and inherit the outer transaction's locking mode.
     * @throws SqlError If the database is read-only, the writer remains busy, or commit fails.
     */
    void InWriteTransaction(const std::function<void(Database&)>& work);

    /**
     * @brief Read the connection's last row ID assigned by a successful INSERT.
     * @return The last inserted row ID for rowid tables, or zero before any insert.
     */
    [[nodiscard]] std::int64_t LastInsertRowId() const;

    /**
     * @brief Read the direct change count from the connection's last INSERT, UPDATE, or DELETE.
     * @return The number of rows directly affected by that command.
     */
    [[nodiscard]] std::int64_t Changes() const;

private:

    template <class Model, class Key, class... Fields>
    friend class Table;

    /**
     * @brief Adopt an already configured connection.
     * @param connection Connection ownership to transfer.
     */
    explicit Database(std::shared_ptr<Detail::Connection>&& connection) noexcept;

    /**
     * @brief Validate and retrieve the connection's native handle.
     * @return The handle retained by this object.
     */
    [[nodiscard]] sqlite3* Handle() const;

    /**
     * @brief Prepare a statement and require result columns.
     * @param sql Query to compile.
     * @return The prepared statement.
     */
    [[nodiscard]] Statement PrepareQuery(std::string_view sql) const;

    /**
     * @brief Prepare or reuse a statement generated by the ORM.
     * @param sql Generated SQL without user-provided SQL fragments.
     * @return A statement checked out exclusively to the caller.
     */
    [[nodiscard]] Statement PrepareCached(std::string_view sql) const;

    /**
     * @brief Determine the number of keys that can be looked up in one SQL statement.
     * @param columns Number of fields in the mapped record.
     * @return Batch capacity, or one if the lookup must use a single-key query.
     */
    [[nodiscard]] std::size_t LookupBatchSize(std::size_t columns) const;

    /**
     * @brief Run managed transaction work with the requested outer lock mode.
     * @param work Callback that runs within the managed scope.
     * @param immediate Whether to acquire the SQLite writer before a top-level callback.
     */
    void RunTransaction(const std::function<void(Database&)>& work, bool immediate);

    /**
     * @brief Decode at most one result row without accepting ambiguous matches.
     * @tparam Mapper Type that decodes the row.
     * @param statement Prepared and bound statement.
     * @param map Row decoder.
     * @return The decoded value, or an empty optional when no row matched.
     * @throws std::logic_error If a second row is returned.
     */
    template <class Mapper>
    [[nodiscard]] static auto ReadOne(Statement& statement, Mapper&& map) {
        using Model = std::remove_cvref_t<std::invoke_result_t<Mapper&, const Statement&>>;
        if (!statement.Step()) {
            return std::optional<Model>{};
        }

        std::optional<Model> row(std::in_place, std::invoke(map, std::as_const(statement)));
        if (statement.Step()) {
            throw std::logic_error("SQLite query returned more than one row");
        }
        return row;
    }

    /**
     * @brief Shared with prepared statements so an outstanding cursor can finish safely.
     */
    std::shared_ptr<Detail::Connection> connection_;
};

}  // namespace XOS::Db

#endif  // SQLite API

#endif
