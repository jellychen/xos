/**
 * @file pose-uploads.h
 * @brief Reuse immutable deformation data in all passes of one D3D12 recording.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_POSE_UPLOADS_H
#define NXR_RENDER_ADAPTER_D3D12_POSE_UPLOADS_H

#include "frame-slot.h"
#include "../../../../../common/container/swiss-table.h"

#include <span>
#include <utility>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Map immutable pose arrays to addresses in the active frame slot.
 * @details Keep one cache per array type and reset it before switching command lists.
 */
class PoseUploads final {
public:

    /**
     * @brief Forget borrowed addresses before the encoder begins another submission.
     */
    void Reset() noexcept;

    /**
     * @brief Upload a full joint palette or influence array once for this recording.
     * @param device Device that owns the slot's upload heaps.
     * @param slot Active list whose fence protects the written bytes.
     * @param bytes Complete, nonempty array whose address and contents remain stable
     * throughout recording. Multiple snapshots can borrow the same array.
     * @return GPU address valid until the slot's fence retires.
     */
    [[nodiscard]] D3D12_GPU_VIRTUAL_ADDRESS
    Stage(ID3D12Device* device, FrameSlot& slot, std::span<const std::byte> bytes);

private:

    /**
     * @brief Most recent array and address, serving adjacent draws without a hash lookup.
     */
    std::pair<const std::byte*, D3D12_GPU_VIRTUAL_ADDRESS> recent_{};

    /**
     * @brief All staged arrays after a recording encounters its second distinct array.
     */
    Common::FlatHashMap<const std::byte*, D3D12_GPU_VIRTUAL_ADDRESS> ranges_;
};

}  // namespace XOS::Nerion::Detail::D3D

#endif
