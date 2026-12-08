/**
 * @file mesh-instance-stream.h
 * @brief Shared-memory pages for a Metal submission's mesh instance data.
 */

#ifndef NXR_ADAPTER_METAL_MESH_INSTANCE_STREAM_H
#define NXR_ADAPTER_METAL_MESH_INSTANCE_STREAM_H

#include "../../raster-instance.h"
#include "../../../core/mesh-instance-stats.h"

#import <Metal/Metal.h>

#include <unordered_map>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Reuse instance pages after their command buffer has finished.
 * @details Use one stream per in-flight slot. Reset only when no queued command can read it.
 */
class MetalMeshInstanceStream final {
public:

    /**
     * @brief Bound the size of one placement allocation while keeping large grids in one draw.
     */
    static constexpr std::size_t batch_capacity_ = 16'384;

    /**
     * @brief Keep each batch's influence table within the inline binding limit.
     */
    static constexpr std::size_t morph_capacity_ = 256;

    /**
     * @brief Reclaim pages after the slot is no longer in flight.
     */
    void Reset() noexcept;

    /**
     * @brief Recover a compatible rigid batch already encoded for an earlier sample.
     * @param candidates Remaining draws in this render range.
     * @return Reusable count, or zero when the current range needs fresh batch planning.
     */
    [[nodiscard]] std::size_t SampledCount(std::span<const Draw> candidates) const noexcept;

    /**
     * @brief Bind the packed placement and influence records for one command.
     * @param device Metal device used to grow the page pool if required.
     * @param encoder Render encoder receiving the vertex bindings.
     * @param draws Consecutive compatible placements within both batch limits.
     * @param reuseSample Whether this immutable draw range is repeated within this submission.
     * @param stats Submission counters updated with written and retained instance bytes.
     * @return True when the caller must bind the geometry's Morph delta stream.
     */
    [[nodiscard]] bool Bind(
        id<MTLDevice>               device,
        id<MTLRenderCommandEncoder> encoder,
        std::span<const Draw>       draws,
        bool                        reuseSample,
        MeshInstanceStats&          stats);

private:

    /**
     * @brief Record boundaries written in one page during the most recent use of this slot.
     */
    struct Range {
        /**
         * @brief Index of the shared buffer page.
         */
        std::size_t page_{};

        /**
         * @brief Byte offset to the first complete record.
         */
        std::size_t offset_{};

        /**
         * @brief Number of complete native records in this range.
         */
        std::size_t count_{};
    };

    /**
     * @brief Backing pages retained for this submission slot across completed frames.
     */
    std::vector<id<MTLBuffer>> pages_;

    /**
     * @brief Current page index and the start of its next free aligned region.
     */
    std::size_t page_{};
    std::size_t offset_{};

    /**
     * @brief Previous page ranges addressed in batch order, and the next entry being encoded.
     */
    std::vector<Range> ranges_;
    std::size_t batch_{};

    /**
     * @brief Indices of rigid mapped ranges borrowed by later samples in the current submission.
     */
    std::unordered_map<const Draw*, std::size_t> sampled_ranges_;
};

}  // namespace XOS::Nerion::Detail
#endif
