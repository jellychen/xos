/**
 * @file sqlite-status.h
 * @brief Translates SQLite failures into project database exceptions.
 */

#ifndef NXR_COMPONENTS_STORE_DB_SQLITE_STATUS_H
#define NXR_COMPONENTS_STORE_DB_SQLITE_STATUS_H

#include <string_view>

struct sqlite3;

namespace XOS::Db::Detail {

/**
 * @brief Raise an exception for an unsuccessful SQLite call.
 * @param database Connection that produced the result, or null if SQLite did not allocate one.
 * @param result SQLite result code.
 * @param operation Description of the failed operation.
 * @throws SqlError If the result is not SQLITE_OK.
 */
void CheckSqlite(sqlite3* database, int result, std::string_view operation);

}  // namespace XOS::Db::Detail

#endif
