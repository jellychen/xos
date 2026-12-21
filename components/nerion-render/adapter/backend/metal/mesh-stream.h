/**
 * @file mesh-stream.h
 * @brief Shared Metal storage for mesh placements and deformation in one submission slot.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_MESH_STREAM_H
#define NXR_RENDER_ADAPTER_METAL_MESH_STREAM_H

#include "../../raster-instance.h"
#include "../../../core/mesh-instance-stats.h"

#import <Metal/Metal.h>

#include <cstddef>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Reuse vertex upload pages after their command buffer has finished.
 * @details Use one stream per in-flight slot. Reset only when no queued command can read it.
 */
class MetalMeshStream final {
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
     * @brief Mesh vertex input layout selected for one native instance command.
     */
    enum class Layout {
        /**
         * @brief Independent matrices with no active vertex deformation.
         */
        RIGID,
        /**
         * @brief Independent matrices and offsets into the bound Morph table.
         */
        MORPH,
        /**
         * @brief Placement origins and tint with matrices supplied as draw constants.
         */
        SHARED_BASIS,
        /**
         * @brief Shared bases with a separate pose range encoded in each placement.
         */
        SHARED_BASIS_MORPH
    };

    /**
     * @brief Reclaim pages after the slot is no longer in flight.
     */
    void Reset() noexcept;

    /**
     * @brief Bind one immutable palette or large morph-weight record to a vertex stage.
     * @param device Metal device used to allocate a shared page if required.
     * @param encoder Render encoder that retains the bound page through GPU completion.
     * @param bytes Complete pose data. Its address and length must stay stable until Reset().
     * @param binding Vertex buffer index consumed by the shader.
     */
    void BindPose(
        id<MTLDevice>               device,
        id<MTLRenderCommandEncoder> encoder,
        std::span<const std::byte>  bytes,
        NSUInteger                  binding);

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
     * @return Vertex layout and whether the caller needs shared constants or geometry deltas.
     */
    [[nodiscard]] Layout Bind(
        id<MTLDevice>               device,
        id<MTLRenderCommandEncoder> encoder,
        std::span<const Draw>       draws,
        bool                        reuseSample,
        MeshInstanceStats&          stats);

private:

    /**
     * @brief Reserve disjoint vertex bytes without relocating ranges already used by an encoder.
     * @param device Metal device used to grow the page pool.
     * @param bytes Required data size before aligning the next binding offset.
     * @param minimumPageSize Page allocation floor for the requesting upload path, in bytes.
     * @return Page index and byte offset for the new range.
     */
    [[nodiscard]] std::pair<std::size_t, std::size_t>
    Reserve(id<MTLDevice> device, std::size_t bytes, std::size_t minimumPageSize);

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

        /**
         * @brief Whether these resident slots store only origins and tint.
         */
        bool shared_basis_{};
    };

    /**
     * @brief Backing pages retained for this submission slot across completed frames.
     */
    std::vector<id<MTLBuffer>> pages_;

    /**
     * @brief Page index and byte offset for each immutable pose array in this submission.
     */
    std::unordered_map<const std::byte*, std::pair<std::size_t, std::size_t>> poses_;

    /**
     * @brief Current page index and the start of its next free aligned region.
     */
    std::size_t page_{};
    std::size_t offset_{};

    /**
     * @brief Previous page ranges addressed in batch order, and the next entry being encoded.
     */
    std::vector<Range> ranges_;
    std::size_t        batch_{};

    /**
     * @brief Indices of rigid mapped ranges borrowed by later samples in the current submission.
     */
    std::unordered_map<const Draw*, std::size_t> sampled_ranges_;
};

}  // namespace XOS::Nerion::Detail
#endif
