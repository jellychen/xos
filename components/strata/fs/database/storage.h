/**
 * @file storage.h
 * @brief Shared binary row and host callback ABI for both volume formats.
 * @details LOG-only builds use SQLite's public VFS declarations and status constants
 * without compiling or linking its implementation.
 */

#ifndef STRATA_FS_DATABASE_STORAGE_H
#define STRATA_FS_DATABASE_STORAGE_H

#ifndef SQLITE_VERSION
#include "sqlite/sqlite3.h"
#endif

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Upper bound for two paths plus fixed fields and a SQLite record header.
 */
#define STRATA_RECORD_MAX 9216

/**
 * @brief Copied binary record with bounded extra bytes for varint decoding.
 */
typedef struct StrataRecord {
    /**
     * @brief Header length, key length and value length in bytes.
     */
    unsigned start, key_size, value_size;

    /**
     * @brief Binary record plus padding for two maximal varints.
     */
    char data[STRATA_RECORD_MAX + 18];
} StrataRecord;

/**
 * @brief Find the host adapter for this build.
 * @return Default VFS or null on initialization failure.
 */
sqlite3_vfs* StrataVfs(void);

/**
 * @brief Borrow the native file for an optional read-only mapping.
 * @param file Native SQLite file, never the striped wrapper.
 * @return Borrowed descriptor or handle until close, or minus one for an unknown VFS.
 */
intptr_t StrataNativeHandle(sqlite3_file* file);

#ifdef __cplusplus
}
#endif

#endif
