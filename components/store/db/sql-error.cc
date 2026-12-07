/**
 * @file sql-error.cc
 * @brief Preserves SQLite result codes and diagnostic messages.
 */

#include "sql-error.h"
#include "sqlite-status.h"

#include <sqlite3.h>

namespace XOS::Db {

namespace {

/**
 * @brief Extract the category bits shared by primary and extended codes.
 * @param result SQLite result code.
 * @return Primary result code.
 */
constexpr int PrimaryCode(int result) noexcept {
    return result & 0xff;
}

}  // namespace

/**
 * @brief Store the operation and the diagnostic returned by SQLite.
 * @param operation Name of the failed operation.
 * @param extendedCode Full SQLite result code.
 * @param message Diagnostic supplied by SQLite.
 */
SqlError::SqlError(std::string_view operation, int extendedCode, std::string_view message)
    : std::runtime_error(std::string(operation) + ": " + std::string(message)),
      extended_code_(extendedCode),
      operation_(operation) {
}

/**
 * @brief Retrieve the primary SQLite result code.
 * @return The category of the failure.
 */
int SqlError::Code() const noexcept {
    return PrimaryCode(extended_code_);
}

/**
 * @brief Retrieve the full SQLite result code.
 * @return The category and any subtype.
 */
int SqlError::ExtendedCode() const noexcept {
    return extended_code_;
}

/**
 * @brief Retrieve the operation that produced the error.
 * @return A name owned by this exception.
 */
const std::string& SqlError::Operation() const noexcept {
    return operation_;
}

namespace Detail {

/**
 * @brief Copy the error information while the connection still holds it.
 * @param database Connection that produced the result, if allocated.
 * @param result The result of the SQLite call.
 * @param operation Description of the failed operation.
 * @throws SqlError If SQLite reported a failure.
 */
void CheckSqlite(sqlite3* database, int result, std::string_view operation) {
    if (result == SQLITE_OK) {
        return;
    }

    // Some APIs return an error without updating the connection's last-error slot.
    if (database != nullptr) {
        const int extended = sqlite3_extended_errcode(database);
        if (PrimaryCode(result) == PrimaryCode(extended)) {
            throw SqlError(operation, extended, sqlite3_errmsg(database));
        }
    }
    throw SqlError(operation, result, sqlite3_errstr(result));
}

}  // namespace Detail
}  // namespace XOS::Db
