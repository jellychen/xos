/**
 * @file links.h
 * @brief Ownership and sparse mappings for immutable segment trees.
 */

#ifndef STRATA_FS_LINKS_H
#define STRATA_FS_LINKS_H

#include "engine.h"

#include <array>

namespace XOS::Strata::Detail {

/**
 * @brief Number of payload identifiers in each persisted layout leaf.
 */
inline constexpr Number kFanout = 16;

/**
 * @brief Mapping resolved under the same writer lock as the next delta installation.
 */
struct DeltaMap {
    /**
     * @brief Physical segment, leaf and base payload before this delta.
     */
    Number segment_ = 0, leaf_ = 0, base_ = 0;

    /**
     * @brief Independent copy of the immutable leaf before metadata allocations.
     */
    std::array<char, 8 * (kFanout + 2)> bytes_;
};

/**
 * @brief Allocate a unique node identity within the transaction.
 * @param engine Current writer.
 * @return Positive identifier, zero on overflow.
 */
Number NewId(Engine& engine);

/**
 * @brief Replace an edge and recursively release only the final owner.
 * @param engine Locked writer.
 * @param key Parent edge key.
 * @param type Target node type.
 * @param target New node identifier or zero to detach.
 */
void Link(Engine& engine, View key, Table type, Number target);

/**
 * @brief Share all retained slots on publication without copying their bytes.
 * @param engine Locked writer.
 * @param path Destination path.
 * @param from Source path.
 * @param version Selected source revision.
 * @param last Highest slot retained after truncation.
 * @param move Transfer private source links and release any truncated suffix.
 * @param split Leave the boundary segment in the retired revision until GC.
 */
void ShareBlocks(
    Engine& engine,
    View    path,
    View    from,
    Number  version,
    Number  last,
    bool    move  = false,
    bool    split = false);

/**
 * @brief Release every segment reachable from a removed revision.
 * @param engine Locked writer.
 * @param path Canonical path.
 * @param version Revision being retired.
 */
void DropBlocks(Engine& engine, View path, Number version);

/**
 * @brief Record ownership of retired segment links in the current transaction.
 * @param engine Locked writer.
 * @param path Previously visible path.
 * @param version Retired revision which must no longer be reachable at commit.
 */
void QueueBlocks(Engine& engine, View path, Number version);

/**
 * @brief Check whether a previous shrink left references to retire.
 * @param engine Attached volume under its lock.
 * @return True when a durable discard record is present.
 */
bool HasDiscarded(Engine& engine);

/**
 * @brief Unlink a bounded number of segments from unreachable revisions.
 * @param engine Locked writer.
 * @param limit Segment budget, charging one unit for each empty marker.
 */
void CollectDiscarded(Engine& engine, Number limit);

/**
 * @brief Look up an immutable payload using a two-level sparse page map.
 * @param engine Locked volume.
 * @param path Canonical name.
 * @param version Exact file revision.
 * @param page Logical page number.
 * @return Payload identifier, zero for holes or failure.
 */
Number ResolvePage(Engine& engine, View path, Number version, Number page);

/**
 * @brief Resolve a consecutive group in a single leaf without following unrelated maps.
 * @param engine Locked volume.
 * @param path Canonical name.
 * @param version Exact file revision.
 * @param page First requested page.
 * @param ids Destination for adjacent payload identities.
 * @param delta Optional mapping of the first requested page, valid for an immediate delta.
 * @return True when a single allocated leaf covers the entire request.
 */
bool ResolvePages(
    Engine&           engine,
    View              path,
    Number            version,
    Number            page,
    std::span<Number> ids,
    DeltaMap*         delta = nullptr);

/**
 * @brief Compare visible bytes by walking only allocated mappings and differing leaves.
 * @param engine Locked volume.
 * @param path Canonical live file name.
 * @param saved Prior file revision with matching size and protection.
 * @param live Current file revision.
 * @param renamed Alternate path for the current file after a move, or empty for the same path.
 * @return True if the two sparse files have the same visible bytes and no read failed.
 */
bool SameContent(
    Engine&            engine,
    const std::string& path,
    const Version&     saved,
    const Version&     live,
    const std::string& renamed = {});

/**
 * @brief Install the first edge of a new single-page revision with no inherited links.
 * @param engine Locked writer with a fresh revision.
 * @param path Canonical live path.
 * @param payload Interned page. A zero page needs no link.
 */
void MapReplacement(Engine& engine, View path, Number payload);

/**
 * @brief Copy only a changed segment and leaf, reusing nodes born in this revision.
 * @param engine Locked writer.
 * @param path Canonical name.
 * @param page Page being replaced.
 * @param payload New data identifier or zero for a hole.
 * @param truncate Drop every later page in the same segment.
 * @param delta Prior mapping when the replacement is a delta with a precharged leaf edge.
 */
void MapPage(
    Engine&         engine,
    View            path,
    Number          page,
    Number          payload,
    bool            truncate,
    const DeltaMap* delta = nullptr);

}

#endif
