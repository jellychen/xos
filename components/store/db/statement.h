/**
 * @file statement.h
 * @brief Declares reusable prepared statements and typed SQLite row mapping.
 */

#ifndef NXR_COMPONENTS_STORE_DB_STATEMENT_H
#define NXR_COMPONENTS_STORE_DB_STATEMENT_H

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

struct sqlite3_stmt;

namespace XOS::Db {

class Database;

namespace Detail {
struct Connection;
}

/**
 * @brief An owned SQLite BLOB with its original bytes.
 */
using Blob = std::vector<std::byte>;

/**
 * @brief Owns one prepared statement and the connection it uses.
 * @details Result columns are zero-based and binding parameters are one-based. Use a single
 *     thread at a time for a connection and its statements, including complete transactions.
 */
class Statement final {
public:

    /**
     * @brief Transfer ownership of the prepared statement.
     * @param other Source statement, which may be destroyed after the move.
     */
    Statement(Statement&& other) noexcept = default;

    /**
     * @brief Finalize the statement or return it to the connection's idle cache.
     */
    ~Statement();

    /**
     * @brief Assign by moving a different statement.
     */
    Statement& operator=(Statement&&) = delete;

    /**
     * @brief Bind a SQL NULL.
     * @param index One-based parameter index.
     */
    void Bind(int index, std::nullptr_t);

    /**
     * @brief Bind a SQL INTEGER without truncation.
     * @tparam T Integral input type.
     * @param index One-based parameter index.
     * @param value Value to copy.
     * @throws std::out_of_range If the value cannot fit in a signed 64-bit integer.
     */
    template <std::integral T>
    void Bind(int index, T value) {
        if constexpr (std::numeric_limits<T>::digits > std::numeric_limits<std::int64_t>::digits) {
            if (value > static_cast<T>(std::numeric_limits<std::int64_t>::max())) {
                throw std::out_of_range("SQLite INTEGER exceeds the signed 64-bit range");
            }
        }
        BindInteger(index, static_cast<std::int64_t>(value));
    }

    /**
     * @brief Bind a SQL REAL.
     * @param index One-based parameter index.
     * @param value Value to copy. SQLite treats NaN as NULL.
     */
    void Bind(int index, double value);

    /**
     * @brief Copy text by length, including embedded zero bytes.
     * @param index One-based parameter index.
     * @param value UTF-8 text to copy before returning.
     */
    void Bind(int index, std::string_view value);

    /**
     * @brief Copy zero-terminated text or bind NULL for a null pointer.
     * @param index One-based parameter index.
     * @param value Borrowed text pointer, or null.
     */
    void Bind(int index, const char* value);

    /**
     * @brief Copy binary data, preserving an empty BLOB as a distinct value.
     * @param index One-based parameter index.
     * @param value Data to copy before returning.
     */
    void Bind(int index, std::span<const std::byte> value);

    /**
     * @brief Bind an optional value, using SQL NULL when it is disengaged.
     * @tparam T A supported binding type.
     * @param index One-based parameter index.
     * @param value Optional value to copy.
     */
    template <class T>
    void Bind(int index, const std::optional<T>& value) {
        if (value) {
            Bind(index, *value);
        } else {
            Bind(index, nullptr);
        }
    }

    /**
     * @brief Bind a named parameter such as :name or @name.
     * @tparam T A supported binding type.
     * @param name Parameter name including its SQL prefix.
     * @param value Value to copy.
     * @throws std::invalid_argument If the name is missing from the statement.
     */
    template <class T>
    void Bind(std::string_view name, const T& value) {
        Bind(ParameterIndex(name), value);
    }

    /**
     * @brief Bind every positional parameter in index order.
     * @tparam Args Supported binding types.
     * @param args Values to copy.
     * @throws std::invalid_argument If the argument count differs from the parameter count.
     */
    template <class... Args>
    void BindAll(const Args&... args) {
        if (sizeof...(Args) != static_cast<std::size_t>(ParameterCount())) {
            throw std::invalid_argument("Wrong number of SQLite parameters");
        }
        static_cast<void>(BindingHandle());
        [[maybe_unused]] int index = 0;
        try {
            ((void)Bind(++index, args), ...);
        } catch (...) {
            // Require a reset after a partially bound parameter set.
            state_ = State::FAILED;
            throw;
        }
    }

    /**
     * @brief Run a statement that produces no result columns.
     * @throws SqlError If SQLite cannot execute the statement.
     * @throws std::logic_error If the statement has result columns or has already been stepped.
     */
    void Execute();

    /**
     * @brief Advance to the next row or finish the statement.
     * @return True if the current row is readable, false once the statement has finished.
     * @throws SqlError If execution fails. Reset before reusing the statement.
     */
    [[nodiscard]] bool Step();

    /**
     * @brief Rewind a statement and clear its parameter bindings.
     * @throws SqlError If completing an unfinished statement reports a new failure.
     */
    void Reset();

    /**
     * @brief Inspect the largest parameter index used by SQLite.
     * @return Number of slots required for positional binding.
     */
    [[nodiscard]] int ParameterCount() const;

    /**
     * @brief Retrieve the number of result columns.
     * @return Column count, even before the first call to Step.
     */
    [[nodiscard]] int ColumnCount() const;

    /**
     * @brief Test whether a column in the current row has a SQL NULL.
     * @param column Zero-based result column.
     * @return True for NULL.
     */
    [[nodiscard]] bool IsNull(int column) const;

    /**
     * @brief Read an owned typed value from the current row.
     * @tparam T Integral type, double, string, Blob, or optional of one of those types.
     * @param column Zero-based result column.
     * @return A copy of the value, or an empty optional for NULL.
     * @throws std::logic_error If there is no current row.
     * @throws std::out_of_range If the column or an integer conversion is out of range.
     * @throws std::domain_error If the SQLite storage type does not match.
     */
    template <class T>
    [[nodiscard]] T Get(int column) const {
        if constexpr (std::integral<T>) {
            const auto value = ReadInteger(column);
            if constexpr (std::is_unsigned_v<T>) {
                if (value < 0 ||
                    static_cast<std::uint64_t>(value) > std::numeric_limits<T>::max()) {
                    throw std::out_of_range("SQLite INTEGER does not fit the requested type");
                }
            } else if (
                value < std::numeric_limits<T>::min() || value > std::numeric_limits<T>::max()) {
                throw std::out_of_range("SQLite INTEGER does not fit the requested type");
            }
            return static_cast<T>(value);
        } else if constexpr (std::same_as<T, double>) {
            return ReadReal(column);
        } else if constexpr (std::same_as<T, std::string>) {
            return ReadText(column);
        } else if constexpr (std::same_as<T, Blob>) {
            return ReadBlob(column);
        } else {
            return ReadOptional(column, static_cast<T*>(nullptr));
        }
    }

private:

    friend class Database;

    template <class Model, class Key, class... Fields>
    friend class Table;

    /**
     * @brief Tracks whether bindings and current-row reads are valid.
     */
    enum class State {
        READY,   ///< Prepared or reset, with no execution in progress.
        ROW,     ///< SQLite has produced a row that can be read.
        DONE,    ///< SQLite reached completion.
        FAILED,  ///< Execution failed and must be reset before another use.
    };

    /**
     * @brief Compile a single statement on a retained connection.
     * @param connection Connection that will own the compilation.
     * @param sql SQL text to compile.
     * @param cacheable Whether this ORM statement can be reused by the connection.
     */
    Statement(
        const std::shared_ptr<Detail::Connection>& connection,
        std::string_view                           sql,
        bool                                       cacheable = false);

    /**
     * @brief Rewind a completed batch statement whose next execution replaces every binding.
     * @throws SqlError If the previous execution did not finish successfully.
     */
    void RewindForRebind();

    /**
     * @brief Resolve an SQL parameter name to its binding slot.
     * @param name SQL name including its prefix.
     * @return One-based index.
     */
    [[nodiscard]] int ParameterIndex(std::string_view name) const;

    /**
     * @brief Bind an integer after checking the C++ input range.
     * @param index One-based parameter index.
     * @param value Signed 64-bit integer value.
     */
    void BindInteger(int index, std::int64_t value);

    /**
     * @brief Validate the lifecycle before passing the handle to SQLite's bind functions.
     * @return The owned statement handle.
     */
    [[nodiscard]] sqlite3_stmt* BindingHandle() const;

    /**
     * @brief Validate that this object still owns its statement.
     * @return The owned statement handle.
     */
    [[nodiscard]] sqlite3_stmt* Handle() const;

    /**
     * @brief Inspect the storage type of a current-row column.
     * @param column Zero-based result column.
     * @return SQLite storage type code.
     */
    [[nodiscard]] int ColumnType(int column) const;

    /**
     * @brief Read an integer of the original SQL type.
     * @param column Zero-based result column.
     * @return The signed 64-bit value.
     */
    [[nodiscard]] std::int64_t ReadInteger(int column) const;

    /**
     * @brief Read a SQL REAL or convert an INTEGER to double.
     * @param column Zero-based result column.
     * @return Numeric value.
     */
    [[nodiscard]] double ReadReal(int column) const;

    /**
     * @brief Copy the original SQL text.
     * @param column Zero-based result column.
     * @return Owned UTF-8 text.
     */
    [[nodiscard]] std::string ReadText(int column) const;

    /**
     * @brief Copy the original SQL binary value.
     * @param column Zero-based result column.
     * @return Owned bytes.
     */
    [[nodiscard]] Blob ReadBlob(int column) const;

    /**
     * @brief Adapt a nullable column to an optional value.
     * @tparam T Underlying result type.
     * @param column Zero-based result column.
     * @param type Type tag for the requested optional.
     * @return A copy of the column value if it is present.
     */
    template <class T>
    [[nodiscard]] std::optional<T> ReadOptional(int column, std::optional<T>* type) const {
        static_cast<void>(type);
        if (IsNull(column)) {
            return std::nullopt;
        }
        return Get<T>(column);
    }

    /**
     * @brief Keeps the connection alive until after statement finalization.
     */
    std::shared_ptr<Detail::Connection> connection_;

    /**
     * @brief Finalizes the prepared statement when released.
     */
    std::unique_ptr<sqlite3_stmt, void (*)(sqlite3_stmt*)> statement_;

    /**
     * @brief Current SQLite execution state.
     */
    State state_ = State::READY;

    /**
     * @brief Whether a healthy native statement can outlive this wrapper.
     */
    bool cacheable_;

    /**
     * @brief Whether this statement directly controls transactions or savepoints.
     */
    bool transaction_control_ = false;
};

/**
 * @brief Map the selected columns in order to C++ data members.
 * @tparam Model Default-constructible type that owns its fields.
 * @tparam Fields Types supported by Statement::Get.
 * @param members Members in SQL result column order.
 * @return A callable for Database::Query, QueryOne, or ForEach.
 */
template <class Model, class... Fields>
[[nodiscard]] auto MapRow(Fields Model::*... members) {
    return [=](const Statement& row) {
        if (static_cast<std::size_t>(row.ColumnCount()) != sizeof...(Fields)) {
            throw std::invalid_argument("SQLite row mapping does not match the result columns");
        }
        Model model{};
        int   column = 0;
        ((model.*members = row.Get<Fields>(column++)), ...);
        return model;
    };
}

}  // namespace XOS::Db

#endif
