/**
 * @file upload-slice.h
 * @brief Borrow a byte range within a mapped frame upload page.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_UPLOAD_SLICE_H
#define NXR_RENDER_ADAPTER_D3D12_UPLOAD_SLICE_H

#include "graphics.h"

#include <cstddef>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief CPU write address and GPU binding for a slot-protected upload.
 */
struct UploadSlice {
    /**
     * @brief Borrowed resource and byte offset inside the allocation.
     */
    ID3D12Resource* resource_;
    std::size_t     offset_;

    /**
     * @brief CPU mapping at the first byte of this slice.
     */
    std::byte* data_;

    /**
     * @brief Retrieve the base GPU address of this slice for vertex or constant consumption.
     * @return Native address valid until the frame slot retires.
     */
    [[nodiscard]] D3D12_GPU_VIRTUAL_ADDRESS Address() const noexcept {
        return resource_->GetGPUVirtualAddress() + offset_;
    }
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
