/**
 * @file pages.h
 * @brief Sparse immutable pages with lossless compression and verified sharing.
 */

#ifndef STRATA_FS_PAGES_H
#define STRATA_FS_PAGES_H

#include "engine.h"

#include <span>

namespace XOS::Strata::Detail {

/**
 * @brief Maximum number of checked overwrite records on one immutable base page.
 */
inline constexpr Number kDeltaLimit = 8;

/**
 * @brief Subrange of an ordinary descriptor read that can bypass full-page materialization.
 */
struct PageRange {
    /**
     * @brief In-page byte offset and exact destination, clipped to the file size by Transfer.
     */
    std::size_t              start_ = 0;
    std::span<unsigned char> output_;

    /**
     * @brief True only after all requested bytes have been checked and copied.
     */
    bool served_ = false;

    /**
     * @brief A verified partial read can use the shared payload index on the next access.
     */
    bool indexed_ = false;

    /**
     * @brief A miss has to reconstruct a sizable compressed or shared page.
     */
    bool expensive_ = false;
};

/**
 * @brief Load one independent ordinary page, excluding deltas, composites and ciphertext.
 * @param engine Locked transaction or reader.
 * @param id Candidate or referenced payload.
 * @param required True for an existing edge, false for a stale index hint.
 * @return Fingerprint-verified bytes or an empty result on miss or error.
 */
[[nodiscard]] Bytes ReadDirectPage(Engine& engine, Number id, bool required);

/**
 * @brief Read and validate an ordinary stored page or delta chain without consulting file caches.
 * @param engine Locked volume.
 * @param id Payload identifier.
 * @param entry Ordinary payload record. May be replaced by its base during replay.
 * @return True on a successful decode and checksum comparison.
 */
bool VerifyPayload(Engine& engine, Number id, Row& entry);

/**
 * @brief Read a sparse page and verify its payload when present.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param version Exact revision owning the page links, resolved before this call.
 * @param page Zero-based logical page number.
 * @param id Public key identifier, empty for an ordinary page.
 * @param slices Optional destination for a validated prefix's intermediate hashes.
 * @param encoded Optional owner for the stored bytes of a verified independent frame.
 * @param location Optional physical location of an independently verified full page.
 * @param range Optional ordinary read. A served range must never enter the full-page LRU.
 * @return Decoded prefix, empty for a hole, a directly served range or failure.
 */
Bytes Load(
    Engine&            engine,
    const std::string& path,
    Number             version,
    Number             page,
    const std::string& id,
    SliceRecord*       slices   = nullptr,
    Bytes*             encoded  = nullptr,
    PageLocation*      location = nullptr,
    PageRange*         range    = nullptr);

/**
 * @brief Read the covering slices and verify the rolling hash before exposing their bytes.
 * @param engine Locked reader with the same file revision and transaction epoch.
 * @param entry Previously verified raw or independently framed prefix.
 * @param start In-page byte position.
 * @param count Requested byte count within the page.
 * @param output Destination left untouched on an I/O or checksum error.
 * @return True on success. A false result sets a sticky database error.
 */
bool ReadSlices(
    Engine&            engine,
    const SliceRecord& entry,
    std::size_t        start,
    std::size_t        count,
    unsigned char*     output);

/**
 * @brief Verify adjacent ordinary pages in parallel after observing sequential reads.
 * @param engine Locked reader with an even write epoch.
 * @param path Current visible file.
 * @param version Exact file revision.
 * @param page First logical page to fetch.
 * @param index Current revision's bounded checkpoint table and read-ahead buffer.
 * @return Verified page start or null when the caller must service only its own request.
 */
const unsigned char*
LoadGroup(Engine& engine, View path, Number version, Number page, SliceIndex& index);

/**
 * @brief Publish adjacent ordinary pages in order using the existing per-page representation.
 * @param engine Current writer.
 * @param path Canonical file name.
 * @param page First logical page.
 * @param bytes Exactly kPageGroup complete ordinary pages in logical order.
 * @param pinned True only for a deferred file whose source stays fixed through FlushContent.
 * @return False without side effects if any page requires trailing zero trimming.
 */
bool StoreGroup(Engine& engine, const std::string& path, Number page, ByteView bytes, bool pinned);

/**
 * @brief Retain a small ordinary overwrite as a checked delta on an existing page.
 * @param engine Current writer with inherited block links.
 * @param path Absolute path of the ordinary file.
 * @param page Logical page number.
 * @param start Byte offset inside the page.
 * @param bytes Nonempty replacement bytes contained in the same page.
 * @param remaining Upper bound on edits still to append, including this one.
 * @return True if handled or failed, false when the caller must materialize a full page.
 */
bool StoreDelta(
    Engine&            engine,
    const std::string& path,
    Number             page,
    Number             start,
    ByteView           bytes,
    Number             remaining = 1);

/**
 * @brief Store a complete ordinary file after publishing a revision without links.
 * @param engine Exclusive writer.
 * @param path Canonical live path.
 * @param bytes Verified final contents of the only page.
 * @param fingerprint Fingerprint of the complete logical image.
 * @param frame Optional encoded source of the same image.
 * @return Direct payload address when it covers the complete file, otherwise an empty hint.
 */
[[nodiscard]] PageLocation
StoreReplacement(Engine& engine, View path, ByteView bytes, Number fingerprint, ByteView frame);

/**
 * @brief Copy only the touched segment and leaf maps before replacing a page.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param page Zero-based logical page number.
 * @param bytes Borrowed page bytes. Trailing zeroes are omitted on disk.
 * @param id Public key identifier, empty for an ordinary page.
 * @param truncate Drop later pages within this segment.
 */
void Store(
    Engine&            engine,
    const std::string& path,
    Number             page,
    ByteView           bytes,
    const std::string& id,
    bool               truncate = false);

/**
 * @brief Truncate shared maps safely and preserve sparse zero extension.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param size New logical byte length.
 * @param allowWal Permit a recoverable WAL append for non-synchronous descriptions.
 */
void Resize(Engine& engine, const std::string& path, Number size, bool allowWal = false);
}

#endif
