/**
 * @file upload-page.h
 * @brief Persistently mapped CPU-to-GPU uploads reused after a frame slot retires.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_UPLOAD_PAGE_H
#define NXR_RENDER_ADAPTER_D3D12_UPLOAD_PAGE_H

#include "graphics.h"

#include <cstddef>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief A mapped allocation for a slot's linear uploads or a shared immutable mesh range.
 */
struct UploadPage {
    /**
     * @brief Upload heap and its write-only mapping.
     */
    ComPtr<ID3D12Resource> resource_;
    std::byte*             mapped_{};

    /**
     * @brief Allocated size and next free byte within the page.
     */
    std::size_t size_{};
    std::size_t used_{};

    /**
     * @brief Allocate a page and map it once for repeated submissions.
     * @param device Graphics device using this buffer.
     * @param size Byte capacity.
     */
    UploadPage(ID3D12Device* device, std::size_t size);
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
