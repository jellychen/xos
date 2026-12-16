/**
 * @file receipt-io.h
 * @brief Process-local I/O observation for the two disposable receipt writers.
 */

#ifndef STRATA_BENCHMARK_RECEIPT_IO_H
#define STRATA_BENCHMARK_RECEIPT_IO_H

#include "../../components/strata/fs/database/sqlite/sqlite3.h"

extern "C" {

/**
 * @brief Observe the writer's private VFS before any file or worker starts.
 * @param vfs Native SQLite-compatible VFS supplied by the tested engine.
 */
void ReceiptInstall(sqlite3_vfs* vfs);

/**
 * @brief Count only the operation following the two committed reference versions.
 */
void ReceiptArm();

/**
 * @brief Report all observed boundary counts after an uninterrupted operation.
 */
void ReceiptReport();
}

#endif
