/**
 * @file table-sql.cc
 * @brief Generates structural SQL tokens independently of bound input values.
 */

#include "table-sql.h"

#include <stdexcept>

namespace XOS::Db::Detail {

/**
 * @brief Escape an SQLite identifier for use in generated SQL.
 * @param name Unquoted table, column, or index name.
 * @return One quoted identifier.
 */
std::string QuoteIdentifier(std::string_view name) {
    if (name.empty() || name.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("SQLite identifier must be nonempty and contain no NUL bytes");
    }

    std::string quoted("\"");
    for (char byte : name) {
        if (byte == '"') {
            quoted += '"';
        }
        quoted += byte;
    }
    quoted += '"';
    return quoted;
}

/**
 * @brief Select a fixed SQL operator.
 * @param comparison Comparison variant to translate.
 * @return SQL token appropriate for a bound right-hand operand.
 */
std::string_view ComparisonSql(Comparison comparison) {
    switch (comparison) {
    case Comparison::EQUAL:         return " IS ";
    case Comparison::NOT_EQUAL:     return " IS NOT ";
    case Comparison::LESS:          return " < ";
    case Comparison::LESS_EQUAL:    return " <= ";
    case Comparison::GREATER:       return " > ";
    case Comparison::GREATER_EQUAL: return " >= ";
    case Comparison::LIKE:          return " LIKE ";
    }
    throw std::invalid_argument("Invalid SQLite comparison");
}

}  // namespace XOS::Db::Detail
