/**
 * @file table-sql.h
 * @brief Declares SQL assembly helpers used by typed table operations.
 */

#ifndef NXR_COMPONENTS_STORE_DB_TABLE_SQL_H
#define NXR_COMPONENTS_STORE_DB_TABLE_SQL_H

#include "predicate.h"

#include <string>
#include <string_view>

namespace XOS::Db::Detail {

/**
 * @brief Quote a single SQLite identifier as data in the generated SQL.
 * @param name Table, column, or index identifier.
 * @return Double-quoted name with internal quotes escaped.
 */
[[nodiscard]] std::string QuoteIdentifier(std::string_view name);

/**
 * @brief Convert a supported predicate to a fixed SQL operator.
 * @param comparison Operator selected by a typed predicate.
 * @return SQL comparison token with surrounding spaces.
 */
[[nodiscard]] std::string_view ComparisonSql(Comparison comparison);

}  // namespace XOS::Db::Detail

#endif
