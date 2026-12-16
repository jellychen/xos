/**
 * @file sqlite3-dev.c
 * @brief Access private SQLite storage functions without exporting the SQL API.
 */

/*
 * Keep upstream text unchanged. Static linkage isolates the pager from any system SQLite.
 */
#define SQLITE_API static
#define SQLITE_OMIT_LOAD_EXTENSION
#define SQLITE_OMIT_SHARED_CACHE
#define SQLITE_DEFAULT_MEMSTATUS 0
#define SQLITE_DQS 0
#define SQLITE_OMIT_DEPRECATED
#include "sqlite3.c"
#include "sqlite3-dev.h"

#if SQLITE_VERSION_NUMBER != 3055000
#error Revalidate the Strata B-tree bridge when upgrading SQLite
#endif

/**
 * @brief One cursor and one write scratch buffer per open volume.
 */
struct StrataTree {
    /**
     * @brief Connection owner, borrowed main tree and owned binary key descriptor.
     */
    sqlite3* db;
    Btree*   tree;
    KeyInfo* info;

    /**
     * @brief Embedded cursor open only during a transaction.
     */
    BtCursor cursor;
    int      active;

    /**
     * @brief Reusable serialized record for a synchronous insert.
     */
    u8 scratch[STRATA_RECORD_MAX];
};

/**
 * @brief Release page pins before transaction or vacuum operations.
 * @param store Open connection.
 */
static void EndCursor(StrataTree* store) {
    if (store->active) {
        sqlite3BtreeCloseCursor(&store->cursor);
        store->active = 0;
    }
}

/**
 * @brief Compare the first field only using SQLite binary ordering.
 * @param store Connection with an active cursor.
 * @param key Borrowed key data.
 * @param size Key bytes.
 * @param order Receives the ordering of the located key relative to the probe.
 * @return SQLite result code.
 */
static int Seek(StrataTree* store, const char* key, int size, int* order) {
    /*
     * The key remains alive until the synchronous index probe returns.
     */
    Mem field            = {0};
    field.flags          = MEM_Blob | MEM_Static;
    field.z              = (char*)key;
    field.n              = size;
    UnpackedRecord probe = {0};
    probe.pKeyInfo       = store->info;
    probe.aMem           = &field;
    probe.nField         = 1;
    return sqlite3BtreeIndexMoveto(&store->cursor, &probe, order);
}

/**
 * @brief Find the private SQLite default file system.
 * @return Default VFS or null on initialization failure.
 */
sqlite3_vfs* StrataVfs(void) {
    return sqlite3_vfs_find(0);
}

/**
 * @brief Expose only descriptors with a known private SQLite file layout.
 * @param file Native VFS file owned by the container.
 * @return Non-owning platform file identifier, or minus one if unsupported.
 */
intptr_t StrataNativeHandle(sqlite3_file* file) {
    if (file && file->pMethods) {
#if SQLITE_OS_UNIX
        if (file->pMethods->xRead == unixRead) {
            return ((unixFile*)file)->h;
        }
#elif SQLITE_OS_WIN
        if (file->pMethods->xRead == winRead) {
            return (intptr_t)((winFile*)file)->h;
        }
#endif
    }
    return -1;
}

/**
 * @brief Prepare a persistent native VFS filename with the required sidecar fields.
 * @param path Absolute UTF-8 main filename.
 * @return Owned filename valid until StrataReleaseFilename, or null on exhaustion.
 */
const char* StrataFilename(const char* path) {
    return sqlite3_create_filename(path, "", "", 0, 0);
}

/**
 * @brief Release the VFS name after closing its last native descriptor.
 * @param name Result of StrataFilename or null.
 */
void StrataReleaseFilename(const char* name) {
    sqlite3_free_filename(name);
}

/**
 * @brief Register the striped file adapter without changing the default.
 * @param vfs Process-lifetime wrapper.
 * @return SQLite result code.
 */
int StrataRegister(sqlite3_vfs* vfs) {
    return sqlite3_vfs_register(vfs, 0);
}

/**
 * @brief Release the cursor before closing or rolling back the connection.
 * @param store Nullable owner consumed by this call.
 */
void StrataClose(StrataTree* store) {
    if (store) {
        EndCursor(store);
        sqlite3KeyInfoUnref(store->info);
        sqlite3_close_v2(store->db);
        sqlite3_free(store);
    }
}

/**
 * @brief Acquire a transaction and reuse a single embedded cursor.
 * @param store Exclusive connection.
 * @param write Nonzero requests the writer lock.
 * @return SQLite result code.
 */
int StrataBegin(StrataTree* store, int write) {
    EndCursor(store);
    int rc = sqlite3BtreeBeginTrans(store->tree, write ? 2 : 0, 0);
    if (rc != SQLITE_OK) {
        return rc;
    }
    sqlite3BtreeCursorZero(&store->cursor);
    rc = sqlite3BtreeCursor(store->tree, 3, write ? BTREE_WRCSR : 0, store->info, &store->cursor);
    store->active = rc == SQLITE_OK;
    return rc;
}

/**
 * @brief Open one non-nested statement savepoint on the active writer.
 * @param store Exclusive writer with no open savepoints.
 * @return SQLite status.
 */
int StrataMark(StrataTree* store) {
    return sqlite3BtreeBeginStmt(store->tree, 1);
}

/**
 * @brief Release or undo the marked operation without ending preceding mutations.
 * @param store Exclusive writer with exactly one statement savepoint.
 * @param keep Nonzero to keep the current operation.
 * @return SQLite status. A failed rollback renders the writer unusable.
 */
int StrataUnmark(StrataTree* store, int keep) {
    int rc = SQLITE_OK;
    if (!keep) {
        EndCursor(store);
        rc = sqlite3BtreeSavepoint(store->tree, SAVEPOINT_ROLLBACK, 0);
    }
    if (rc == SQLITE_OK) {
        rc = sqlite3BtreeSavepoint(store->tree, SAVEPOINT_RELEASE, 0);
    }
    if (!keep && rc == SQLITE_OK) {
        rc = StrataBegin(store, 1);
    }
    return rc;
}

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
    sqlite3_file** file) {
    StrataTree* store = *result = sqlite3_malloc64(sizeof(StrataTree));
    if (!store) {
        return SQLITE_NOMEM;
    }
    memset(store, 0, sizeof(*store));
    int rc = sqlite3_open_v2(
        path,
        &store->db,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX | SQLITE_OPEN_PRIVATECACHE,
        vfs);
    if (rc) {
        return rc;
    }

    /*
     * Set durability before recovery. The journal and file data share the same native sync.
     */
    Btree* tree = store->tree = store->db->aDb[0].pBt;
    Pager* pager              = sqlite3BtreePager(tree);
    *file                     = sqlite3PagerFile(pager);
    sqlite3PagerLockingMode(pager, PAGER_LOCKINGMODE_EXCLUSIVE);
    sqlite3BtreeSetCacheSize(tree, -32768);
    sqlite3BtreeSecureDelete(tree, 1);
    rc = sqlite3BtreeSetPagerFlags(
        tree, PAGER_SYNCHRONOUS_EXTRA | PAGER_FULLFSYNC | PAGER_CACHESPILL);
    if (rc || pager->noSync || !pager->fullSync || !pager->extraSync ||
        pager->syncFlags != SQLITE_SYNC_FULL ||
        sqlite3PagerGetJournalMode(pager) != PAGER_JOURNALMODE_DELETE) {
        return rc ? rc : SQLITE_ERROR;
    }
    sqlite3PagerJournalSizeLimit(pager, 0);
    rc = sqlite3BtreeSetPageSize(tree, 8192, 0, 0);
    if (rc && rc != SQLITE_READONLY) {
        return rc;
    }
    rc = sqlite3BtreeBeginTrans(tree, 0, 0);
    if (rc) {
        return rc;
    }
    *fresh = sqlite3BtreeLastPage(tree) == 0;

    /*
     * Recover a prior on-disk journal with full durability first. Change modes only
     * while the pager is clean, before any page of this session becomes writable.
     */
    if (unsafeNoSync) {
#ifndef STRATA_UNSAFE_BENCH
        return SQLITE_MISUSE;
#else
        if (!sqlite3PagerOkToChangeJournalMode(pager) ||
            sqlite3PagerSetJournalMode(pager, PAGER_JOURNALMODE_MEMORY) !=
                PAGER_JOURNALMODE_MEMORY) {
            return SQLITE_BUSY;
        }
        rc = sqlite3BtreeSetPagerFlags(tree, PAGER_SYNCHRONOUS_OFF | PAGER_CACHESPILL);
        if (rc != SQLITE_OK || !pager->noSync ||
            sqlite3PagerGetJournalMode(pager) != PAGER_JOURNALMODE_MEMORY) {
            return rc == SQLITE_OK ? SQLITE_ERROR : rc;
        }
#endif
    }

    /*
     * Incremental vacuum uses page two as a pointer map. Reject all other layouts.
     */
    if (*fresh) {
        rc = sqlite3BtreeSetAutoVacuum(tree, BTREE_AUTOVACUUM_INCR);
        if (rc) {
            return rc;
        }
    }
    rc = sqlite3BtreeBeginTrans(tree, 2, 0);
    if (rc) {
        return rc;
    }
    if (*fresh) {
        Pgno root = 0;
        rc        = sqlite3BtreeCreateTable(tree, &root, BTREE_BLOBKEY);
        if (rc) {
            return rc;
        }
        if (root != 3) {
            return SQLITE_CORRUPT;
        }
        rc = sqlite3BtreeUpdateMeta(tree, BTREE_APPLICATION_ID, 1398035009);
        if (!rc) {
            rc = sqlite3BtreeUpdateMeta(tree, BTREE_USER_VERSION, 2);
        }
        if (rc) {
            return rc;
        }
    } else {
        u32 app = 0, version = 0;
        sqlite3BtreeGetMeta(tree, BTREE_APPLICATION_ID, &app);
        sqlite3BtreeGetMeta(tree, BTREE_USER_VERSION, &version);
        if (app != 1398035009 || version != 2 || sqlite3BtreeGetPageSize(tree) != 8192 ||
            sqlite3BtreeGetAutoVacuum(tree) != BTREE_AUTOVACUUM_INCR) {
            return SQLITE_NOTADB;
        }
    }
    store->info = sqlite3KeyInfoAlloc(store->db, 1, 1);
    if (!store->info) {
        return SQLITE_NOMEM;
    }
    return StrataBegin(store, 1);
}

/**
 * @brief Release pinned pages before finalizing a transaction.
 * @param store Exclusive connection.
 * @param commit Zero rolls back all uncommitted metadata.
 * @return SQLite result code.
 */
int StrataEnd(StrataTree* store, int commit) {
    EndCursor(store);
    return commit ? sqlite3BtreeCommit(store->tree)
                  : sqlite3BtreeRollback(store->tree, SQLITE_OK, 0);
}

/**
 * @brief Return unused pages within the current transaction.
 * @param store Exclusive writer.
 * @param pages Maximum pages, zero requests all free pages.
 * @return SQLite result code.
 */
int StrataVacuum(StrataTree* store, long long pages) {
    EndCursor(store);
    do {
        int rc = sqlite3BtreeIncrVacuum(store->tree);
        if (rc == SQLITE_DONE) {
            return SQLITE_OK;
        }
        if (rc) {
            return rc;
        }
    } while (!pages || --pages > 0);
    return SQLITE_OK;
}

/**
 * @brief Read the freelist count under the active transaction.
 * @param store Exclusive connection.
 * @return Number of reusable 8192-byte metadata pages.
 */
unsigned StrataFree(StrataTree* store) {
    u32 pages = 0;
    sqlite3BtreeGetMeta(store->tree, BTREE_FREE_PAGE_COUNT, &pages);
    return pages;
}

/**
 * @brief Read the exact, preceding or following key and its binary value.
 * @param store Exclusive connection.
 * @param key Serialized nonempty key.
 * @param size Key size in bytes.
 * @param direction Zero matches exactly, +/-1 inclusive, +/-2 exclusive, 3 advances a valid cursor.
 * @param row Receives a copied row on success.
 * @return SQLite status or SQLITE_DONE when no match exists.
 */
int StrataRead(StrataTree* store, const char* key, int size, int direction, StrataRecord* row) {
    int order = 0;
    int rc    = direction == 3 ? SQLITE_OK : Seek(store, key, size, &order);
    if (rc) {
        return rc;
    }
    if (!direction && order) {
        return SQLITE_DONE;
    }
    BtCursor* cursor = &store->cursor;
    if (sqlite3BtreeEof(cursor)) {
        return SQLITE_DONE;
    }
    if (direction == 3 || (direction > 0 && (order < 0 || (!order && direction == 2)))) {
        rc = sqlite3BtreeNext(cursor, 0);
    } else if (direction < 0 && (order > 0 || (!order && direction == -2))) {
        rc = sqlite3BtreePrevious(cursor, 0);
    }
    if (rc) {
        return rc;
    }

    /*
     * Validate both BLOB serial types and the total record size before exposing either slice.
     */
    u32 total = sqlite3BtreePayloadSize(cursor);
    if (total < 4 || total > STRATA_RECORD_MAX) {
        return SQLITE_CORRUPT;
    }
    rc = sqlite3BtreePayload(cursor, 0, total, row->data);
    if (rc) {
        return rc;
    }

    /*
     * The getVarint32 macro handles one-byte serial types before the internal slow path.
     */
    u8* data = (u8*)row->data;
    if (data[0] < 3 || data[0] > total || data[0] > 11) {
        return SQLITE_CORRUPT;
    }
    memset(data + total, 0, 18);
    u32      k = 0, v = 0;
    unsigned pos = 1 + getVarint32(data + 1, k);
    pos += getVarint32(data + pos, v);
    if (pos != data[0] || k < 14 || v < 12 || ((k | v) & 1) ||
        pos + (u64)(k - 12) / 2 + (v - 12) / 2 != total) {
        return SQLITE_CORRUPT;
    }
    row->start      = pos;
    row->key_size   = (k - 12) / 2;
    row->value_size = (v - 12) / 2;
    return SQLITE_OK;
}

/**
 * @brief Encode a two-BLOB SQLite index record with only the first field compared.
 * @param store Exclusive writer.
 * @param key Ordered key bytes.
 * @param size Key byte count.
 * @param value Value bytes, nullable when empty.
 * @param length Value byte count.
 * @return SQLite result code.
 */
int StrataPut(StrataTree* store, const char* key, int size, const char* value, int length) {
    if (size <= 0 || length < 0 || (u64)size + length + 12 > STRATA_RECORD_MAX) {
        return SQLITE_TOOBIG;
    }
    u8* data = store->scratch;
    int pos  = 1 + sqlite3PutVarint(data + 1, 12 + size * 2);
    pos += sqlite3PutVarint(data + pos, 12 + length * 2);
    data[0] = (u8)pos;
    memcpy(data + pos, key, size);
    if (length) {
        memcpy(data + pos + size, value, length);
    }

    /*
     * Pass the unpacked primary key to avoid a second seek or comparing value bytes.
     */
    Mem field            = {0};
    field.flags          = MEM_Blob | MEM_Static;
    field.z              = (char*)key;
    field.n              = size;
    BtreePayload payload = {0};
    payload.pKey         = data;
    payload.nKey         = pos + size + length;
    payload.nMem         = 1;
    payload.aMem         = &field;
    return sqlite3BtreeInsert(&store->cursor, &payload, 0, 0);
}

/**
 * @brief Remove one exact key, tolerating a missing entry.
 * @param store Exclusive writer.
 * @param key Serialized key.
 * @param size Key size in bytes.
 * @return SQLite result code.
 */
int StrataDelete(StrataTree* store, const char* key, int size) {
    int order = 0;
    int rc    = Seek(store, key, size, &order);
    if (rc || order) {
        return rc;
    }
    return sqlite3BtreeDelete(&store->cursor, 0);
}
