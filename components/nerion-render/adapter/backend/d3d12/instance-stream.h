/**
 * @file instance-stream.h
 * @brief Stage, retain and bind compatible D3D12 mesh instance batches.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_INSTANCE_STREAM_H
#define NXR_RENDER_ADAPTER_D3D12_INSTANCE_STREAM_H

#include "../../draw.h"
#include "../../../core/mesh-instance-stats.h"
#include "frame-slot.h"
#include "instance-binding.h"
#include "instance-buffer.h"

#include <span>
#include <unordered_map>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Reuse packed placements across frames and camera samples without stalling the queue.
 */
class InstanceStream final {
public:

    /**
     * @brief Limit one command to a bounded packed draw and pose upload.
     */
    static constexpr std::size_t batch_capacity_ = 65'536;
    static constexpr std::size_t morph_capacity_ = 65'536;

    /**
     * @brief Forget previous packet addresses before recording a new frame.
     */
    void BeginFrame();

    /**
     * @brief Select and stage the first compatible batch in a camera draw phase.
     * @param device Device owning the mapped placement buffers.
     * @param slot Slot that keeps all returned addresses valid until its fence.
     * @param candidates Nonempty remainder of the current draw phase in native order.
     * @param reuseSample Whether later subpixel passes may address these same packets.
     * @param stats Placement bytes written to GPU storage or reused.
     * @return Selected count and its GPU inputs, with no allocations for an individual draw.
     */
    [[nodiscard]] InstanceBinding Stage(
        ID3D12Device*         device,
        FrameSlot&            slot,
        std::span<const Draw> candidates,
        bool                  reuseSample,
        MeshInstanceStats&    stats);

private:

    /**
     * @brief Publish changes from the CPU mirror without rewriting in-flight storage.
     * @param device Device owning the native upload memory.
     * @param slot Slot that takes a read lease until submission retirement.
     * @param entry Owner of the complete packed bytes and corresponding GPU backing.
     * @param basisBytes Dirty byte count at the beginning of the shared basis, or zero.
     * @param records Dirty contiguous interval within the data following the optional basis.
     * @param stats Counters for GPU writes and bytes kept resident.
     * @return GPU address to bind as a native vertex-stage root SRV.
     */
    [[nodiscard]] D3D12_GPU_VIRTUAL_ADDRESS Publish(
        ID3D12Device*              device,
        FrameSlot&                 slot,
        InstanceBuffer&            entry,
        std::size_t                basisBytes,
        std::span<const std::byte> records,
        MeshInstanceStats&         stats);

    /**
     * @brief Retained native buffers indexed by the order of cacheable batches in one recording.
     */
    std::vector<InstanceBuffer> retained_;
    std::size_t                 retained_count_{};

    /**
     * @brief Scratch for packing and an address cache valid only within the active frame plan.
     */
    std::vector<std::byte>                           placements_;
    std::vector<glm::uvec4>                          morph_;
    std::unordered_map<const Draw*, InstanceBinding> sampled_;
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
