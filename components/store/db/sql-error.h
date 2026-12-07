/**
 * @file sql-error.h
 * @brief Exposes SQLite failures with operation context and numeric result codes.
 */

#ifndef NXR_COMPONENTS_STORE_DB_SQL_ERROR_H
#define NXR_COMPONENTS_STORE_DB_SQL_ERROR_H

#include <stdexcept>
#include <string>
#include <string_view>

namespace XOS::Db {

/**
 * @brief Reports a failure returned by SQLite.
 */
class SqlError final : public std::runtime_error {
public:

    /**
     * @brief Record the operation, SQLite result code, and diagnostic.
     * @param operation Operation that failed.
     * @param extendedCode SQLite extended result code.
     * @param message Diagnostic supplied by SQLite.
     */
    SqlError(std::string_view operation, int extendedCode, std::string_view message);

    /**
     * @brief Retrieve the primary result code.
     * @return The SQLite code category, such as busy or constraint failure.
     */
    [[nodiscard]] int Code() const noexcept;

    /**
     * @brief Retrieve the extended result code.
     * @return The full SQLite result code.
     */
    [[nodiscard]] int ExtendedCode() const noexcept;

    /**
     * @brief Identify the failed operation.
     * @return A name owned by this exception.
     */
    [[nodiscard]] const std::string& Operation() const noexcept;

private:

    /**
     * @brief Full SQLite result code, including any subtype.
     */
    int extended_code_;

    /**
     * @brief Operation context copied before the database handle can change.
     */
    std::string operation_;
};

}  // namespace XOS::Db

#endif
