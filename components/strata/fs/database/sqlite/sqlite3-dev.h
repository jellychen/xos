/**
 * @file sqlite3-dev.h
 * @brief Version-pinned C boundary for the private SQLite B-tree and pager.
 */

#ifndef STRATA_FS_DATABASE_SQLITE_SQLITE3_DEV_H
#define STRATA_FS_DATABASE_SQLITE_SQLITE3_DEV_H

#include "../storage.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Connection state, private to the SQLite translation unit.
 */
typedef struct StrataTree StrataTree;

/**
 * @brief Prepare a persistent native VFS filename with the required sidecar fields.
 * @param path Absolute UTF-8 main filename.
 * @return Owned filename valid until StrataReleaseFilename, or null on exhaustion.
 */
const char* StrataFilename(const char* path);

/**
 * @brief Release the VFS name after closing its last native descriptor.
 * @param name Result of StrataFilename or null.
 */
void StrataReleaseFilename(const char* name);

/**
 * @brief Register the striped file adapter without changing the default.
 * @param vfs Process-lifetime wrapper.
 * @return SQLite result code.
 */
int StrataRegister(sqlite3_vfs* vfs);

/**
 * @brief Release the cursor before closing or rolling back the connection.
 * @param store Nullable owner consumed by this call.
 */
void StrataClose(StrataTree* store);

/**
 * @brief Acquire a transaction and reuse a single embedded cursor.
 * @param store Exclusive connection.
 * @param write Nonzero requests the writer lock.
 * @return SQLite result code.
 */
int StrataBegin(StrataTree* store, int write);

/**
 * @brief Open one non-nested statement savepoint on the active writer.
 * @param store Exclusive writer with no open savepoints.
 * @return SQLite status.
 */
int StrataMark(StrataTree* store);

/**
 * @brief Release or undo the marked operation without ending preceding mutations.
 * @param store Exclusive writer with exactly one statement savepoint.
 * @param keep Nonzero to keep the current operation.
 * @return SQLite status. A failed rollback renders the writer unusable.
 */
int StrataUnmark(StrataTree* store, int keep);

/**
 * @brief Open the main pager and reserve root page three for binary metadata.
 * @param result Receives ownership even on partial initialization.
 * @param path UTF-8 volume path.
 * @param vfs Registered container adapter.
 * @param unsafeNoSync Nonzero selects an in-memory journal without commit synchronization.
 * @param fresh Receives one only for an empty store.
 * @param file Receives the borrowed main file.
 * @return SQLite result code.
 */
int StrataOpen(
    StrataTree**   result,
    const char*    path,
    const char*    vfs,
    int            unsafeNoSync,
    int*           fresh,
    sqlite3_file** file);

/**
 * @brief Release pinned pages before finalizing a transaction.
 * @param store Exclusive connection.
 * @param commit Zero rolls back all uncommitted metadata.
 * @return SQLite result code.
 */
int StrataEnd(StrataTree* store, int commit);

/**
 * @brief Return unused pages within the current transaction.
 * @param store Exclusive writer.
 * @param pages Maximum pages, zero requests all free pages.
 * @return SQLite result code.
 */
int StrataVacuum(StrataTree* store, long long pages);

/**
 * @brief Read the freelist count under the active transaction.
 * @param store Exclusive connection.
 * @return Number of reusable 8192-byte metadata pages.
 */
unsigned StrataFree(StrataTree* store);

/**
 * @brief Read the exact, preceding or following key and its binary value.
 * @param store Exclusive connection.
 * @param key Serialized nonempty key.
 * @param size Key size in bytes.
 * @param direction Zero matches exactly, +/-1 inclusive, +/-2 exclusive, 3 advances a valid cursor.
 * @param row Receives a copied row on success.
 * @return SQLite status or SQLITE_DONE when no match exists.
 */
int StrataRead(StrataTree* store, const char* key, int size, int direction, StrataRecord* row);

/**
 * @brief Encode a two-BLOB SQLite index record with only the first field compared.
 * @param store Exclusive writer.
 * @param key Ordered key bytes.
 * @param size Key byte count.
 * @param value Value bytes, nullable when empty.
 * @param length Value byte count.
 * @return SQLite result code.
 */
int StrataPut(StrataTree* store, const char* key, int size, const char* value, int length);

/**
 * @brief Remove one exact key, tolerating a missing entry.
 * @param store Exclusive writer.
 * @param key Serialized key.
 * @param size Key size in bytes.
 * @return SQLite result code.
 */
int StrataDelete(StrataTree* store, const char* key, int size);

#ifdef __cplusplus
}
#endif

#endif
