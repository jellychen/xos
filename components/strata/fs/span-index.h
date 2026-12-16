/**
 * @file span-index.h
 * @brief Bounded candidate index for unaligned duplicate content in packed volumes.
 */

#ifndef STRATA_FS_SPAN_INDEX_H
#define STRATA_FS_SPAN_INDEX_H

#include "database/record.h"

#include <array>

namespace XOS::Strata::Detail {

class Engine;

/**
 * @brief A verified slice of a direct ordinary page. Source and target offsets are in bytes.
 */
struct SharedSpan {
    /**
     * @brief Older payload id, source offset, destination offset and exact matching byte count.
     */
    Number id_ = 0, source_ = 0, target_ = 0, length_ = 0;
};

/**
 * @brief Keep candidate hints separate from authoritative, reference-counted metadata.
 * @details Stale hints can only cost a miss. Parents can never point to other composite pages.
 */
class SpanIndex {
public:

    /**
     * @brief High bits count up to two source edges. A plain page is at most 16 MiB.
     */
    static constexpr Number unit_ = 1LL << 25;
    using Spans                   = std::array<SharedSpan, 2>;

    /**
     * @brief Start without an allocated table.
     */
    SpanIndex() = default;

    /**
     * @brief Release the optional session-local index.
     */
    ~SpanIndex();

    SpanIndex(const SpanIndex&)            = delete;
    SpanIndex& operator=(const SpanIndex&) = delete;

    /**
     * @brief Return the original positive page size, preserving delta and ciphertext tags.
     * @param tag Raw length field from the payload row.
     * @return Logical byte count or the original nonpositive marker.
     */
    [[nodiscard]] static constexpr Number Length(Number tag) noexcept {
        return tag > 0 ? tag % unit_ : tag;
    }

    /**
     * @brief Compare candidates, retain verified source edges and emit unmatched bytes.
     * @param engine Locked transaction owning the new payload.
     * @param id Fresh, monotonically increasing payload id.
     * @param bytes Original uncompressed page.
     * @param encoded On success receives literal bytes, otherwise remains unchanged.
     * @return Number of direct spans recorded in metadata, zero for a standalone page.
     */
    [[nodiscard]] Number Encode(Engine& engine, Number id, ByteView bytes, Bytes& encoded);

    /**
     * @brief Rebuild a composite page from direct sources and literals.
     * @param engine Locked reader.
     * @param row Parent payload record.
     * @param bytes Unmatched data on input, complete page on success.
     * @return True after checking all bounds and direct source fingerprints.
     */
    [[nodiscard]] static bool Decode(Engine& engine, const Row& row, Bytes& bytes);

private:

    /**
     * @brief Direct-mapped 8 MiB lookup table. Each pair stores an id and a signature with offset.
     */
    using Slot                       = std::array<std::uint64_t, 2>;
    static constexpr unsigned slots_ = 1U << 19;
    Slot*                     table_ = nullptr;
};

}

#endif
