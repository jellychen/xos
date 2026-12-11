/**
 * @file frame-slot.h
 * @brief Own all native references needed by one outstanding direct-queue submission.
 */

#ifndef NXR_ADAPTER_D3D12_FRAME_SLOT_H
#define NXR_ADAPTER_D3D12_FRAME_SLOT_H

#include "upload-page.h"
#include "upload-slice.h"

#include <memory>
#include <vector>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Recycle the allocator, descriptor tables and references after the slot's fence completes.
 */
struct FrameSlot {
    /**
     * @brief Private recording storage and its reusable command list.
     */
    ComPtr<ID3D12CommandAllocator>    allocator_;
    ComPtr<ID3D12GraphicsCommandList> list_;

    /**
     * @brief Shader-visible descriptors may be overwritten only after this slot retires.
     */
    ComPtr<ID3D12DescriptorHeap> images_;
    UINT                         image_capacity_{};

    /**
     * @brief Last direct-queue fence value using this slot, or zero for a fresh allocator.
     */
    UINT64 completion_{};

    /**
     * @brief A completed timestamp pair has not yet been read by the CPU.
     */
    bool timing_pending_{};

    /**
     * @brief Keep allocations, descriptor heaps and evicted pipelines alive through execution.
     */
    std::vector<ComPtr<IUnknown>> references_;

    /**
     * @brief Reuse small staging pages. Retire unusually large pages with the frame.
     */
    std::vector<UploadPage> uploads_;
    std::size_t             upload_page_{};

    /**
     * @brief Allocate bytes of aligned staging storage for this command list.
     * @param device Graphics device consuming the bytes.
     * @param size Nonzero size in bytes.
     * @param alignment Power-of-two native alignment.
     * @return Borrow whose contents are protected until the frame slot retires.
     */
    UploadSlice Upload(ID3D12Device* device, std::size_t size, std::size_t alignment);

    /**
     * @brief Retire CPU staging and native references after the fence completes.
     */
    void Recycle();

    /**
     * @brief Optional host lease held until all commands touching an imported texture finish.
     */
    std::shared_ptr<const void> host_lease_;
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
