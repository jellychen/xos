/**
 * @file database.cc
 * @brief Owns SQLite connections and implements exception-safe transactions.
 */

#include "database.h"
#include "sqlite-connection.h"
#include "sqlite-status.h"
#include "../../../common/functional/scope-exit.h"

#include <algorithm>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <sqlite3.h>

namespace XOS::Db {

namespace {

/**
 * @brief Serializes file opens against removal and observes open connections.
 */
struct FileConnections {
    /**
     * @brief Protects registry operations, including the close-to-unlink window.
     */
    std::mutex mutex_;

    /**
     * @brief Observes a file until its last prepared statement or owner releases it.
     */
    std::vector<std::weak_ptr<Detail::Connection>> open_;
};

/**
 * @brief Retrieve the file registry for this module.
 * @return The registry shared by database instances.
 */
FileConnections& GetFileConnections() {
    static FileConnections files;
    return files;
}

/**
 * @brief Validate a filesystem path and avoid SQLite's special names.
 * @param path Native path to a database file.
 * @return Absolute path to the SQLite file.
 */
std::filesystem::path AbsolutePath(const std::filesystem::path& path) {
    if (path.empty() || path.native().find('\0') != std::filesystem::path::string_type::npos) {
        throw std::invalid_argument(
            "SQLite database path must be nonempty and contain no NUL bytes");
    }
    return std::filesystem::absolute(path);
}

/**
 * @brief Encode an absolute path for SQLite's platform VFS.
 * @param path Validated native path to a database file.
 * @return UTF-8 on Windows and native pathname bytes on POSIX.
 */
std::string FileName(const std::filesystem::path& path) {
#if defined(_WIN32) && !defined(__CYGWIN__)
    const auto utf8 = path.u8string();
    return {reinterpret_cast<const char*>(utf8.data()), utf8.size()};
#else
    return path.native();
#endif
}

/**
 * @brief Translate the public access mode to SQLite flags.
 * @param mode Access mode requested for the connection.
 * @return Flags for sqlite3_open_v2.
 */
int OpenFlags(OpenMode mode) {
    switch (mode) {
    case OpenMode::READ_WRITE_CREATE: return SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE;
    case OpenMode::READ_WRITE:        return SQLITE_OPEN_READWRITE;
    case OpenMode::READ_ONLY:         return SQLITE_OPEN_READONLY;
    }
    throw std::invalid_argument("Invalid SQLite open mode");
}

/**
 * @brief Track whether native SQL compilation encounters direct transaction control.
 * @param context Connection whose statement is being compiled.
 * @param action SQLite authorizer action code.
 * @return SQLITE_OK, leaving execution policy to the owning Statement.
 */
int ObserveSql(
    void* context,
    int   action,
    const char*,
    const char*,
    const char*,
    const char*) noexcept {
    if (action == SQLITE_TRANSACTION || action == SQLITE_SAVEPOINT) {
        static_cast<Detail::Connection*>(context)->prepared_transaction_control_ = true;
    }
    return SQLITE_OK;
}

/**
 * @brief Open and configure a native SQLite handle before exposing it to the caller.
 * @param connection State that will retain the configured handle.
 * @param name Zero-terminated filename or SQLite's private in-memory name.
 * @param options Access mode and busy timeout.
 */
void OpenNative(Detail::Connection& connection, const char* name, const OpenOptions& options) {
    const auto timeout = options.busy_timeout_.count();
    if (timeout < 0 || timeout > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("SQLite busy timeout is outside the supported range");
    }
    if (options.wal_ && options.mode_ == OpenMode::READ_ONLY) {
        throw std::invalid_argument("Changing SQLite journal mode requires write access");
    }

    // An unsuccessful SQLite open can still allocate a handle holding the diagnostic.
    sqlite3*  raw    = nullptr;
    const int status = sqlite3_open_v2(name, &raw, OpenFlags(options.mode_), nullptr);
    std::unique_ptr<sqlite3, int (*)(sqlite3*)> database(raw, sqlite3_close_v2);
    Detail::CheckSqlite(raw, status, "Open database");
    if (options.mode_ != OpenMode::READ_ONLY && sqlite3_db_readonly(raw, "main") == 1) {
        throw SqlError("Open database", SQLITE_READONLY, "SQLite opened the file read-only");
    }
    Detail::CheckSqlite(raw, sqlite3_extended_result_codes(raw, 1), "Enable extended result codes");
    Detail::CheckSqlite(
        raw, sqlite3_busy_timeout(raw, static_cast<int>(timeout)), "Set busy timeout");
    Detail::CheckSqlite(
        raw,
        sqlite3_db_config(raw, SQLITE_DBCONFIG_ENABLE_FKEY, 1, nullptr),
        "Enable foreign keys");
    Detail::CheckSqlite(
        raw,
        sqlite3_db_config(raw, SQLITE_DBCONFIG_DQS_DML, 0, nullptr),
        "Require standard SQL quoting in queries");
    Detail::CheckSqlite(
        raw,
        sqlite3_db_config(raw, SQLITE_DBCONFIG_DQS_DDL, 0, nullptr),
        "Require standard SQL quoting in schema definitions");
    if (options.wal_) {
        bool       enabled  = false;
        const auto readMode = [](void* context, int count, char** values, char**) noexcept {
            *static_cast<bool*>(context) =
                count == 1 && values[0] != nullptr && std::string_view(values[0]) == "wal";
            return 0;
        };
        Detail::CheckSqlite(
            raw,
            sqlite3_exec(raw, "PRAGMA main.journal_mode=WAL", readMode, &enabled, nullptr),
            "Enable SQLite WAL");
        if (!enabled) {
            throw SqlError("Enable SQLite WAL", SQLITE_ERROR, "SQLite did not switch journal mode");
        }
    }
    Detail::CheckSqlite(
        raw,
        sqlite3_exec(raw, "PRAGMA main.synchronous=FULL", nullptr, nullptr, nullptr),
        "Set synchronous mode");
    Detail::CheckSqlite(
        raw,
        sqlite3_set_authorizer(raw, ObserveSql, &connection),
        "Observe SQLite transaction SQL");
    connection.handle_ = std::move(database);
}

/**
 * @brief Open a connection outside the file registry for memory and private removal probes.
 * @param name SQLite database name.
 * @param options Access mode and journal configuration.
 * @return An opened connection.
 */
std::shared_ptr<Detail::Connection> OpenConnection(const char* name, const OpenOptions& options) {
    auto connection = std::make_shared<Detail::Connection>(std::filesystem::path{});
    OpenNative(*connection, name, options);
    return connection;
}

/**
 * @brief Open a file while preventing overlapping removal by this module.
 * @param path Path to the file.
 * @param options Access mode, lock wait, and journal configuration.
 * @return A configured and tracked connection.
 */
std::shared_ptr<Detail::Connection> OpenFile(
    const std::filesystem::path& path,
    const OpenOptions&           options) {
    auto  connection = std::make_shared<Detail::Connection>(AbsolutePath(path));
    auto& files      = GetFileConnections();
    {
        // Publish the path before opening, then release the registry while SQLite waits for locks.
        const std::lock_guard lock(files.mutex_);
        std::erase_if(files.open_, [](const auto& entry) { return entry.expired(); });
        files.open_.push_back(connection);
    }
    OpenNative(*connection, FileName(connection->file_).c_str(), options);
    return connection;
}

/**
 * @brief Run a trusted transaction command from the connection's managed transaction logic.
 * @param database Connection receiving the control command.
 * @param sql Static SQL used to establish, release, or commit an owned transaction.
 * @param operation Context included in an SQLite error.
 */
void ExecuteControl(sqlite3* database, const char* sql, std::string_view operation) {
    Detail::CheckSqlite(
        database, sqlite3_exec(database, sql, nullptr, nullptr, nullptr), operation);
}

/**
 * @brief Rearm the connection after callback or commit failure while preserving that error.
 * @param database Connection that owns the transaction.
 * @param savepoint Whether the work was prepared within an owned savepoint.
 */
void Rollback(sqlite3* database, bool savepoint) noexcept {
    // Some SQLite errors already performed a transaction-wide rollback.
    if (sqlite3_get_autocommit(database) != 0) {
        return;
    }
    if (savepoint &&
        sqlite3_exec(database, "ROLLBACK TO nxr_store_transaction", nullptr, nullptr, nullptr) ==
            SQLITE_OK &&
        sqlite3_exec(database, "RELEASE nxr_store_transaction", nullptr, nullptr, nullptr) ==
            SQLITE_OK) {
        return;
    }

    // If SQLite cannot clean up just this savepoint, try to release transaction-wide locks.
    sqlite3_exec(database, "ROLLBACK", nullptr, nullptr, nullptr);
}

}  // namespace

/**
 * @brief Protect callers from continuing writes after SQLite aborted all managed savepoints.
 */
void Detail::Connection::CheckTransaction() const {
    if (transaction_depth_ != 0 && sqlite3_get_autocommit(handle_.get()) != 0) {
        throw std::logic_error("SQLite rolled back the active transaction");
    }
}

/**
 * @brief Open a file using the requested connection options.
 * @param path Native filesystem path.
 * @param options Access mode and busy timeout.
 */
Database::Database(const std::filesystem::path& path, const OpenOptions& options)
    : Database(OpenFile(path, options)) {
}

/**
 * @brief Store ownership of a configured connection.
 * @param connection Connection ownership to transfer.
 */
Database::Database(std::shared_ptr<Detail::Connection>&& connection) noexcept
    : connection_(std::move(connection)) {
}

/**
 * @brief Open an in-memory SQLite connection using the same defaults as a file-backed one.
 * @return The new private in-memory database.
 */
Database Database::OpenMemory() {
    return Database(OpenConnection(":memory:", {}));
}

/**
 * @brief Open a database before publishing its connection to callers.
 * @param path Native path to the SQLite file.
 * @param options Access mode and busy timeout.
 */
void Database::Open(const std::filesystem::path& path, const OpenOptions& options) {
    if (IsOpen()) {
        throw std::logic_error("Close the SQLite database before opening another file");
    }
    connection_ = OpenFile(path, options);
}

/**
 * @brief Inspect connection ownership.
 * @return True when a native handle is attached.
 */
bool Database::IsOpen() const noexcept {
    return static_cast<bool>(connection_);
}

/**
 * @brief Close the native connection after its transactions and cursors are released.
 */
void Database::Close() {
    if (!IsOpen()) {
        return;
    }
    auto* native = Handle();
    if (connection_.use_count() != 1 || connection_->transaction_depth_ != 0 ||
        sqlite3_get_autocommit(native) == 0) {
        throw std::logic_error("Cannot close SQLite with active statements or a transaction");
    }

    connection_->ClearStatements();
    Detail::CheckSqlite(nullptr, sqlite3_close(native), "Close database");
    static_cast<void>(connection_->handle_.release());
    connection_.reset();
}

/**
 * @brief Upgrade the schema under a writer lock, committing the version with its changes.
 * @param version Positive schema version to reach.
 * @param migrate Callback applying changes from the previous version.
 */
void Database::Initialize(int version, const std::function<void(Database&, int)>& migrate) {
    if (version <= 0 || !migrate) {
        throw std::invalid_argument(
            "SQLite initialization requires a positive version and callback");
    }
    auto* native = Handle();
    if (sqlite3_get_autocommit(native) == 0 || connection_->transaction_depth_ != 0) {
        throw std::logic_error("Initialize SQLite outside an active transaction");
    }

    // Acquire the writer lock before reading the version to avoid racing another initializer.
    ExecuteControl(native, "BEGIN IMMEDIATE", "Begin SQLite schema upgrade");
    ++connection_->transaction_depth_;
    const XOS::Common::ScopeExit leave([this]() noexcept { --connection_->transaction_depth_; });
    try {
        const int previous = QueryOne("PRAGMA main.user_version", [](const Statement& row) {
                                 return row.Get<int>(0);
                             }).value();
        if (previous < 0 || previous > version) {
            throw std::logic_error("SQLite file has an incompatible schema version");
        }
        if (previous < version) {
            migrate(*this, previous);
            Execute("PRAGMA main.user_version=" + std::to_string(version));
        }
        connection_->CheckTransaction();
        ExecuteControl(native, "COMMIT", "Commit SQLite schema upgrade");
    } catch (...) {
        sqlite3_exec(native, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}

/**
 * @brief Checkpoint committed WAL frames and surface incomplete synchronization as an error.
 */
void Database::Flush() const {
    auto* native = Handle();
    if (sqlite3_get_autocommit(native) == 0 || connection_->transaction_depth_ != 0) {
        throw std::logic_error("Commit the SQLite transaction before flushing");
    }

    // Preparing a schema read initializes WAL mode even on a freshly opened connection.
    static_cast<void>(QueryOne(
        "PRAGMA main.schema_version", [](const Statement& row) { return row.Get<int>(0); }));
    Detail::CheckSqlite(nullptr, sqlite3_db_cacheflush(native), "Flush SQLite pager cache");
    Detail::CheckSqlite(
        native,
        sqlite3_wal_checkpoint_v2(native, "main", SQLITE_CHECKPOINT_FULL, nullptr, nullptr),
        "Checkpoint SQLite WAL");
}

/**
 * @brief Verify the file and let SQLite remove its journals before unlinking it.
 * @param path Path to a database under the caller's exclusive control.
 * @return True if a database file was removed.
 */
bool Database::Destroy(const std::filesystem::path& path) {
    const auto            file  = AbsolutePath(path);
    auto&                 files = GetFileConnections();
    const std::lock_guard lock(files.mutex_);
    std::erase_if(files.open_, [](const auto& entry) { return entry.expired(); });
    for (const auto& entry : files.open_) {
        if (const auto open = entry.lock()) {
            std::error_code error;
            if (open->file_ == file || std::filesystem::equivalent(open->file_, file, error)) {
                throw SqlError("Destroy database", SQLITE_BUSY, "Database is open in this process");
            }
        }
    }

    const auto status = std::filesystem::symlink_status(file);
    if (status.type() == std::filesystem::file_type::not_found) {
        return false;
    }
    if (!std::filesystem::is_regular_file(status) || std::filesystem::hard_link_count(file) != 1) {
        throw std::invalid_argument(
            "Destroy requires a regular SQLite file with one directory link");
    }

    // The probe is private to this operation and must not enter the file registry.
    Database   probe(OpenConnection(
        FileName(file).c_str(), OpenOptions{.mode_ = OpenMode::READ_WRITE, .busy_timeout_ = {}}));
    const auto text = [](const Statement& row) { return row.Get<std::string>(0); };
    static_cast<void>(probe.QueryOne("PRAGMA main.locking_mode=EXCLUSIVE", text));
    probe.Execute("BEGIN EXCLUSIVE");
    static_cast<void>(probe.QueryOne(
        "PRAGMA main.schema_version", [](const Statement& row) { return row.Get<int>(0); }));
    probe.Execute("COMMIT");
    if (probe.QueryOne("PRAGMA main.journal_mode=DELETE", text) != "delete") {
        throw SqlError("Destroy database", SQLITE_BUSY, "SQLite could not retire its journal");
    }
    probe.Close();

    for (const auto* suffix : {"-journal", "-wal", "-shm"}) {
        auto sidecar = file;
        sidecar += suffix;
        if (std::filesystem::symlink_status(sidecar).type() !=
            std::filesystem::file_type::not_found) {
            throw SqlError("Destroy database", SQLITE_BUSY, "SQLite journal file still exists");
        }
    }
    return std::filesystem::remove(file);
}

/**
 * @brief Retrieve a native handle that belongs to an open database.
 * @return The handle retained by this object.
 */
sqlite3* Database::Handle() const {
    if (!IsOpen()) {
        throw std::logic_error("SQLite database is closed");
    }
    return connection_->handle_.get();
}

/**
 * @brief Compile SQL on the connection retained by the statement.
 * @param sql One SQL statement.
 * @return The prepared statement.
 */
Statement Database::Prepare(std::string_view sql) const {
    static_cast<void>(Handle());
    return Statement(connection_, sql);
}

/**
 * @brief Check out a cached statement for a reasonably sized ORM query.
 * @param sql Generated statement, which may contain bound parameter markers.
 * @return An exclusive lease on the prepared statement.
 */
Statement Database::PrepareCached(std::string_view sql) const {
    static_cast<void>(Handle());
    // Large predicates may compile sizeable bytecode and seldom justify retaining it.
    constexpr std::size_t kMaximumCachedSqlBytes = 4096;
    return Statement(connection_, sql, sql.size() <= kMaximumCachedSqlBytes);
}

/**
 * @brief Require a result shape before running a query helper.
 * @param sql One SQL query.
 * @return The initialized statement.
 */
Statement Database::PrepareQuery(std::string_view sql) const {
    auto statement = Prepare(sql);
    if (statement.ColumnCount() == 0) {
        throw std::logic_error("SQLite statement has no result columns; use Execute");
    }
    return statement;
}

/**
 * @brief Run a unit of work in a nested or top-level savepoint.
 * @param work Callback that receives the same connection for the duration of the transaction.
 */
void Database::InTransaction(const std::function<void(Database&)>& work) {
    RunTransaction(work, false);
}

/**
 * @brief Run work after reserving the writer if this call starts the transaction.
 * @param work Callback that receives the connection with its managed scope active.
 */
void Database::InWriteTransaction(const std::function<void(Database&)>& work) {
    RunTransaction(work, true);
}

/**
 * @brief Respect nested savepoints while permitting immediate top-level writes.
 * @param work Callback that receives the connection with its managed scope active.
 * @param immediate Whether to reserve the writer before a top-level callback.
 */
void Database::RunTransaction(const std::function<void(Database&)>& work, bool immediate) {
    // SQLite resolves identical savepoint names from the innermost call outward.
    if (!work) {
        throw std::invalid_argument("SQLite transaction requires a callback");
    }
    auto* native = Handle();
    connection_->CheckTransaction();
    // SQLite accepts BEGIN IMMEDIATE on a read-only main database without reserving a writer.
    if (immediate && sqlite3_db_readonly(native, "main") == 1) {
        throw SqlError("Begin SQLite write transaction", SQLITE_READONLY, "Database is read-only");
    }
    const bool savepoint = !immediate || sqlite3_get_autocommit(native) == 0;
    ExecuteControl(
        native,
        savepoint ? "SAVEPOINT nxr_store_transaction" : "BEGIN IMMEDIATE",
        "Begin SQLite transaction");
    ++connection_->transaction_depth_;
    const XOS::Common::ScopeExit leave([this]() noexcept { --connection_->transaction_depth_; });
    try {
        work(*this);
        connection_->CheckTransaction();
        ExecuteControl(
            native,
            savepoint ? "RELEASE nxr_store_transaction" : "COMMIT",
            "Commit SQLite transaction");
    } catch (...) {
        Rollback(native, savepoint);
        throw;
    }
}

/**
 * @brief Bound lookup SQL size and honor the engine's parameter and result-column limits.
 * @param columns Number of mapped fields before adding the request position column.
 * @return Number of keys per query, or one for a single-key fallback.
 */
std::size_t Database::LookupBatchSize(std::size_t columns) const {
    auto* native = Handle();
    if (columns >= static_cast<std::size_t>(sqlite3_limit(native, SQLITE_LIMIT_COLUMN, -1))) {
        return 1;
    }
    constexpr int kMaximumLookupBatch = 256;
    const int     parameters          = sqlite3_limit(native, SQLITE_LIMIT_VARIABLE_NUMBER, -1);
    return static_cast<std::size_t>(std::clamp(parameters, 1, kMaximumLookupBatch));
}

/**
 * @brief Retrieve the last inserted row ID on this connection.
 * @return SQLite's last row ID.
 */
std::int64_t Database::LastInsertRowId() const {
    return sqlite3_last_insert_rowid(Handle());
}

/**
 * @brief Retrieve the last number of rows modified directly.
 * @return SQLite's last 64-bit change count.
 */
std::int64_t Database::Changes() const {
    return sqlite3_changes64(Handle());
}

}  // namespace XOS::Db
