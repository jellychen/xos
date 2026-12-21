/**
 * @file frame-slot.h
 * @brief Own all native references needed by one outstanding direct-queue submission.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_FRAME_SLOT_H
#define NXR_RENDER_ADAPTER_D3D12_FRAME_SLOT_H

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
     * @brief Record first-use copies independently so they precede all drawing in the submission.
     * @details Both lists share one fence. Cached frames leave this allocator and list idle.
     */
    ComPtr<ID3D12CommandAllocator>    upload_allocator_;
    ComPtr<ID3D12GraphicsCommandList> upload_list_;
    bool                              uploading_{};

    /**
     * @brief Borrow the stream's optional timing heap to include cold uploads in frame duration.
     */
    ID3D12QueryHeap* upload_timestamps_{};
    UINT             upload_query_{};

    /**
     * @brief Shader-visible heap, cached handle bases and entry capacity for this slot.
     * @details The bases change together with the heap, after its previous submission retires.
     */
    ComPtr<ID3D12DescriptorHeap> images_;
    D3D12_CPU_DESCRIPTOR_HANDLE  image_cpu_{};
    D3D12_GPU_DESCRIPTOR_HANDLE  image_gpu_{};
    UINT                         image_capacity_{};

    /**
     * @brief Fence value protecting a submitted slot, or zero before submission and after
     * retirement.
     */
    UINT64 completion_{};

    /**
     * @brief A completed timestamp pair has not yet been read by the CPU.
     */
    bool timing_pending_{};

    /**
     * @brief Rendering and pixel transfer have separate end timestamps in this capture.
     */
    bool has_readback_timestamp_{};

    /**
     * @brief Keep allocations, descriptor heaps and evicted pipelines alive through execution.
     */
    std::vector<ComPtr<IUnknown>> references_;

    /**
     * @brief Hold read leases on reusable mesh streams until this submission retires.
     */
    std::vector<std::shared_ptr<UploadPage>> instance_uploads_;

    /**
     * @brief Reuse small staging pages. Retire unusually large pages with the frame.
     */
    std::vector<UploadPage> uploads_;
    std::size_t             upload_page_{};

    /**
     * @brief Start the graphics recording on this retired slot.
     * @param device Direct queue's device.
     */
    void Begin(ID3D12Device* device);

    /**
     * @brief Lazily open the list for new resources without dependencies on this frame's draws.
     * @param device Direct queue's device.
     * @return Recording for immutable copies and their transitions to read-only use.
     */
    ID3D12GraphicsCommandList* AssetUploads(ID3D12Device* device);

    /**
     * @brief Allocate bytes of aligned staging storage for this command list.
     * @param device Graphics device consuming the bytes.
     * @param size Nonzero size in bytes.
     * @param alignment Power-of-two native alignment.
     * @return Borrow whose contents are protected until the frame slot retires.
     */
    UploadSlice Upload(ID3D12Device* device, std::size_t size, std::size_t alignment);

    /**
     * @brief Release transient references after queue completion or an unsubmitted cancellation.
     */
    void Recycle();

    /**
     * @brief Optional host lease held until all commands touching an imported texture finish.
     */
    std::shared_ptr<const void> host_lease_;
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
