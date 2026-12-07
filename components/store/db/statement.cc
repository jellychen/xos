/**
 * @file statement.cc
 * @brief Implements prepared statements, reusable bindings, and checked row reads.
 */

#include "statement.h"
#include "sqlite-connection.h"
#include "sqlite-status.h"

#include <algorithm>
#include <utility>

#include <sqlite3.h>

namespace XOS::Db {

namespace {

/**
 * @brief Finalize a statement through its RAII deleter.
 * @param statement Prepared statement no longer in use.
 */
void Finalize(sqlite3_stmt* statement) {
    sqlite3_finalize(statement);
}

/**
 * @brief Validate the uncompiled tail without executing a second SQL statement.
 * @param tail SQL after the first compiled statement.
 * @return True for a tail containing only whitespace, separators, and comments.
 */
bool IsSqlTail(std::string_view tail) {
    while (true) {
        const auto token = tail.find_first_not_of(" \t\n\r\f;");
        if (token == std::string_view::npos) {
            return true;
        }
        tail.remove_prefix(token);

        if (tail.starts_with("--")) {
            const auto newline = tail.find('\n');
            if (newline == std::string_view::npos) {
                return true;
            }
            tail.remove_prefix(newline + 1);
        } else if (tail.starts_with("/*")) {
            const auto end = tail.find("*/", 2);
            if (end == std::string_view::npos) {
                return true;
            }
            tail.remove_prefix(end + 2);
        } else {
            return false;
        }
    }
}

}  // namespace

/**
 * @brief Allocate connection state without opening the database file.
 * @param file Absolute path to retain while opening and after success.
 */
Detail::Connection::Connection(std::filesystem::path&& file) noexcept
    : handle_(nullptr, sqlite3_close_v2), file_(std::move(file)) {
}

/**
 * @brief Clean up idle statements while the native connection is still alive.
 */
Detail::Connection::~Connection() {
    ClearStatements();
}

/**
 * @brief Check out a matching statement so nested queries cannot reuse an active cursor.
 * @param sql Generated SQL to match exactly.
 * @return The native statement to adopt, or null on a miss.
 */
sqlite3_stmt* Detail::Connection::TakeStatement(std::string_view sql) noexcept {
    for (std::size_t slot = idle_count_; slot != 0; --slot) {
        auto* statement = idle_statements_[slot - 1];
        if (sql == sqlite3_sql(statement)) {
            auto next = idle_statements_.begin() + slot;
            std::move(next, idle_statements_.begin() + idle_count_, next - 1);
            idle_statements_[--idle_count_] = nullptr;
            return statement;
        }
    }
    return nullptr;
}

/**
 * @brief Keep a clean statement available for another execution without allocating storage.
 * @param statement Prepared statement owned by the cache after this call.
 */
void Detail::Connection::StoreStatement(sqlite3_stmt* statement) noexcept {
    if (idle_count_ == idle_statements_.size()) {
        Finalize(idle_statements_.front());
        std::move(idle_statements_.begin() + 1, idle_statements_.end(), idle_statements_.begin());
        --idle_count_;
    }
    idle_statements_[idle_count_++] = statement;
}

/**
 * @brief Release all prepared statements that are still in the cache.
 */
void Detail::Connection::ClearStatements() noexcept {
    while (idle_count_ != 0) {
        Finalize(std::exchange(idle_statements_[--idle_count_], nullptr));
    }
}

/**
 * @brief Compile one non-empty SQL statement and retain its connection.
 * @param connection Connection to compile against.
 * @param sql Borrowed SQL text.
 * @param cacheable Whether to reuse native statements for this ORM operation.
 */
Statement::Statement(
    const std::shared_ptr<Detail::Connection>& connection,
    std::string_view                           sql,
    bool                                       cacheable)
    : connection_(connection), statement_(nullptr, Finalize), cacheable_(cacheable) {
    connection_->CheckTransaction();
    if (cacheable_) {
        statement_.reset(connection_->TakeStatement(sql));
        if (statement_) {
            return;
        }
    }
    if (sql.empty() || sql.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("SQLite SQL must be nonempty and contain no NUL bytes");
    }
    if (sql.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw std::length_error("SQLite SQL text exceeds the prepare length limit");
    }

    // Adopt the handle before inspecting the tail so every exit finalizes it.
    connection_->prepared_transaction_control_ = false;
    sqlite3_stmt* compiled                     = nullptr;
    const char*   tail                         = nullptr;
    const int     status                       = sqlite3_prepare_v3(
        connection_->handle_.get(),
        sql.data(),
        static_cast<int>(sql.size()),
        cacheable_ ? SQLITE_PREPARE_PERSISTENT : 0U,
        &compiled,
        &tail);
    statement_.reset(compiled);
    Detail::CheckSqlite(connection_->handle_.get(), status, "Prepare SQL");
    if (compiled == nullptr ||
        !IsSqlTail(sql.substr(static_cast<std::size_t>(tail - sql.data())))) {
        throw std::invalid_argument("Expected exactly one SQLite statement");
    }
    transaction_control_ =
        connection_->prepared_transaction_control_ && sqlite3_stmt_isexplain(compiled) == 0;
}

/**
 * @brief Return a successfully reset statement with no bindings or retained cursor.
 */
Statement::~Statement() {
    auto* statement = statement_.get();
    if (cacheable_ && !transaction_control_ && statement != nullptr && state_ != State::FAILED &&
        sqlite3_reset(statement) == SQLITE_OK && sqlite3_clear_bindings(statement) == SQLITE_OK) {
        connection_->StoreStatement(statement_.release());
    }
}

/**
 * @brief Rewind between executions after the preceding result has completed.
 */
void Statement::RewindForRebind() {
    auto* statement = Handle();
    Detail::CheckSqlite(connection_->handle_.get(), sqlite3_reset(statement), "Reset batch SQL");
    state_ = State::READY;
}

/**
 * @brief Bind SQL NULL using SQLite's null parameter type.
 * @param index One-based parameter index.
 */
void Statement::Bind(int index, std::nullptr_t) {
    Detail::CheckSqlite(
        connection_->handle_.get(), sqlite3_bind_null(BindingHandle(), index), "Bind NULL");
}

/**
 * @brief Bind an already checked signed integer.
 * @param index One-based parameter index.
 * @param value Integer value.
 */
void Statement::BindInteger(int index, std::int64_t value) {
    Detail::CheckSqlite(
        connection_->handle_.get(),
        sqlite3_bind_int64(BindingHandle(), index, value),
        "Bind INTEGER");
}

/**
 * @brief Bind a floating-point value.
 * @param index One-based parameter index.
 * @param value Numeric value.
 */
void Statement::Bind(int index, double value) {
    Detail::CheckSqlite(
        connection_->handle_.get(),
        sqlite3_bind_double(BindingHandle(), index, value),
        "Bind REAL");
}

/**
 * @brief Copy explicitly sized UTF-8 text into a parameter.
 * @param index One-based parameter index.
 * @param value Text bytes, which may contain embedded NULs.
 */
void Statement::Bind(int index, std::string_view value) {
    // A default-constructed view has a null pointer even though it represents empty text.
    const char* data = value.empty() ? "" : value.data();
    Detail::CheckSqlite(
        connection_->handle_.get(),
        sqlite3_bind_text64(
            BindingHandle(), index, data, value.size(), SQLITE_TRANSIENT, SQLITE_UTF8),
        "Bind TEXT");
}

/**
 * @brief Bind a C string while treating a null pointer as SQL NULL.
 * @param index One-based parameter index.
 * @param value A zero-terminated string or null.
 */
void Statement::Bind(int index, const char* value) {
    if (value == nullptr) {
        Bind(index, nullptr);
    } else {
        Bind(index, std::string_view(value));
    }
}

/**
 * @brief Copy a binary value, including zero-length values.
 * @param index One-based parameter index.
 * @param value Borrowed binary data.
 */
void Statement::Bind(int index, std::span<const std::byte> value) {
    auto*     statement = BindingHandle();
    const int status =
        value.empty()
            ? sqlite3_bind_zeroblob(statement, index, 0)
            : sqlite3_bind_blob64(statement, index, value.data(), value.size(), SQLITE_TRANSIENT);
    Detail::CheckSqlite(connection_->handle_.get(), status, "Bind BLOB");
}

/**
 * @brief Resolve the parameter name without advancing execution.
 * @param name Name including its SQL prefix.
 * @return The one-based binding index.
 */
int Statement::ParameterIndex(std::string_view name) const {
    if (name.empty() || name.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Invalid SQLite parameter name");
    }
    const int index = sqlite3_bind_parameter_index(Handle(), std::string(name).c_str());
    if (index == 0) {
        throw std::invalid_argument("Unknown SQLite parameter name");
    }
    return index;
}

/**
 * @brief Inspect how many slots the statement allocates for parameters.
 * @return The highest parameter index.
 */
int Statement::ParameterCount() const {
    return sqlite3_bind_parameter_count(Handle());
}

/**
 * @brief Run a command through completion without leaving a row unread.
 */
void Statement::Execute() {
    auto* statement = BindingHandle();
    // Check before stepping so misuse of a RETURNING statement cannot apply a write.
    if (sqlite3_column_count(statement) != 0) {
        throw std::logic_error("SQLite statement returns rows; use Query or Step");
    }
    static_cast<void>(Step());
}

/**
 * @brief Advance one result row without letting SQLite automatically start a second execution.
 * @return True with a current row, false after completion.
 */
bool Statement::Step() {
    auto* statement = Handle();
    if (state_ == State::DONE) {
        return false;
    }
    if (state_ == State::FAILED) {
        throw std::logic_error("Reset the failed SQLite statement before stepping again");
    }

    connection_->CheckTransaction();
    // Classification travels with the statement, including SQL prepared before this scope began.
    if (transaction_control_ && connection_->transaction_depth_ != 0) {
        throw std::logic_error("SQLite transaction control belongs to the active managed scope");
    }
    const int status = sqlite3_step(statement);
    switch (status) {
    case SQLITE_ROW:  state_ = State::ROW; return true;
    case SQLITE_DONE: state_ = State::DONE; return false;
    default:
        state_ = State::FAILED;
        Detail::CheckSqlite(connection_->handle_.get(), status, "Step SQL");
        return false;
    }
}

/**
 * @brief Reset execution and bindings for another explicit use.
 */
void Statement::Reset() {
    auto*      statement       = Handle();
    const bool wasFailed       = state_ == State::FAILED;
    const int  executionStatus = sqlite3_reset(statement);
    const int  bindingStatus   = sqlite3_clear_bindings(statement);
    state_                     = State::READY;

    // SQLite reset repeats errors already raised by Step, but may report a new completion error.
    if (!wasFailed) {
        Detail::CheckSqlite(connection_->handle_.get(), executionStatus, "Reset SQL");
    }
    Detail::CheckSqlite(connection_->handle_.get(), bindingStatus, "Clear bindings");
}

/**
 * @brief Inspect the compiled statement for its result shape.
 * @return The number of result columns.
 */
int Statement::ColumnCount() const {
    return sqlite3_column_count(Handle());
}

/**
 * @brief Inspect the current column for SQL NULL.
 * @param column Zero-based result column.
 * @return True for a NULL value.
 */
bool Statement::IsNull(int column) const {
    return ColumnType(column) == SQLITE_NULL;
}

/**
 * @brief Check that bindings are still accepted for this execution.
 * @return The prepared statement handle.
 */
sqlite3_stmt* Statement::BindingHandle() const {
    if (state_ != State::READY) {
        throw std::logic_error("Reset the SQLite statement before reuse");
    }
    return Handle();
}

/**
 * @brief Prevent a call through a previously moved handle.
 * @return The prepared statement handle.
 */
sqlite3_stmt* Statement::Handle() const {
    if (!statement_) {
        throw std::logic_error("SQLite statement has been moved");
    }
    return statement_.get();
}

/**
 * @brief Verify row availability and the requested column index before reading SQLite.
 * @param column Zero-based result column.
 * @return The current SQLite storage type.
 */
int Statement::ColumnType(int column) const {
    if (state_ != State::ROW) {
        throw std::logic_error("SQLite statement has no current row");
    }
    if (column < 0 || column >= ColumnCount()) {
        throw std::out_of_range("SQLite result column index is out of range");
    }
    return sqlite3_column_type(Handle(), column);
}

/**
 * @brief Read a SQL INTEGER without applying SQLite's implicit text conversions.
 * @param column Zero-based result column.
 * @return The signed value.
 */
std::int64_t Statement::ReadInteger(int column) const {
    if (ColumnType(column) != SQLITE_INTEGER) {
        throw std::domain_error("SQLite result column is not an INTEGER");
    }
    return sqlite3_column_int64(Handle(), column);
}

/**
 * @brief Read a SQL numeric value.
 * @param column Zero-based result column.
 * @return The numeric value as double.
 */
double Statement::ReadReal(int column) const {
    const int type = ColumnType(column);
    if (type != SQLITE_FLOAT && type != SQLITE_INTEGER) {
        throw std::domain_error("SQLite result column is not numeric");
    }
    return sqlite3_column_double(Handle(), column);
}

/**
 * @brief Copy the current SQL TEXT value before the row is advanced.
 * @param column Zero-based result column.
 * @return UTF-8 bytes, including any embedded NULs.
 */
std::string Statement::ReadText(int column) const {
    if (ColumnType(column) != SQLITE_TEXT) {
        throw std::domain_error("SQLite result column is not TEXT");
    }
    auto*       statement = Handle();
    const auto* text      = sqlite3_column_text(statement, column);
    if (text == nullptr) {
        Detail::CheckSqlite(connection_->handle_.get(), SQLITE_NOMEM, "Read TEXT");
    }
    return {
        reinterpret_cast<const char*>(text),
        static_cast<std::size_t>(sqlite3_column_bytes(statement, column))};
}

/**
 * @brief Copy the current SQL BLOB without exposing SQLite's row buffer.
 * @param column Zero-based result column.
 * @return The owned binary bytes.
 */
Blob Statement::ReadBlob(int column) const {
    if (ColumnType(column) != SQLITE_BLOB) {
        throw std::domain_error("SQLite result column is not a BLOB");
    }
    auto*       statement = Handle();
    const auto* data      = static_cast<const std::byte*>(sqlite3_column_blob(statement, column));
    const int   size      = sqlite3_column_bytes(statement, column);
    if (size == 0) {
        return {};
    }
    return Blob(data, data + size);
}

}  // namespace XOS::Db
