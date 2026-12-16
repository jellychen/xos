/**
 * @file arena.h
 * @brief Best-fit content allocator. Never reuse a pre-transaction extent before commit.
 */

#ifndef STRATA_FS_ARENA_H
#define STRATA_FS_ARENA_H

#include "engine.h"

namespace XOS::Strata::Detail {

/**
 * @brief Drain adjacent payloads before a disjoint extent or a metadata commit.
 * @param engine Current exclusive writer.
 */
void FlushContent(Engine& engine);

/**
 * @brief Reserve one contiguous range known free before this WAL group began.
 * @param engine Locked writer about to drain a full multi-file buffer.
 * @param budget Maximum unsealed payload in bytes.
 */
void ReserveSpill(Engine& engine, Number budget);

/**
 * @brief Claim a fitting extent or grow the stream and write its immutable payload.
 * @param engine Locked storage state borrowed for this operation.
 * @param bytes Borrowed page bytes.
 * @param pinned Input belongs to the current immutable write run until FlushContent.
 * @return Byte offset in the content stream.
 */
Number Allocate(Engine& engine, ByteView bytes, bool pinned = false);

/**
 * @brief Read a bounds-checked extent into owned storage.
 * @param engine Locked storage state borrowed for this operation.
 * @param offset Nonnegative stream offset in bytes.
 * @param length Length in bytes.
 * @return Owned bytes from the requested extent.
 */
Bytes Fetch(Engine& engine, Number offset, Number length);

/**
 * @brief Merge retired extents into free ranges after the final mutation of a transaction.
 * @param engine Locked storage state borrowed for this operation.
 */
void Recycle(Engine& engine);

/**
 * @brief Probe for additional space to scan without reading the entire payload index.
 * @param engine Locked volume.
 * @return False for a complete or empty scan.
 */
bool PackPending(Engine& engine);

/**
 * @brief Run one bounded relocation transaction or one read-only search slice.
 * @param engine Locked storage state borrowed for this operation.
 */
void Pack(Engine& engine);
}

#endif
