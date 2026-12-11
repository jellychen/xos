/**
 * @file upload-page.cc
 * @brief Allocate native upload pages in the queue's CPU-visible memory.
 */

#include "upload-page.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Keep the page mapped until the last ComPtr retires.
 * @param device Owning native device.
 * @param size Page capacity in bytes.
 */
UploadPage::UploadPage(ID3D12Device* device, std::size_t size)
    : resource_(Allocate(
          device,
          BufferDescription(size),
          D3D12_HEAP_TYPE_UPLOAD,
          D3D12_RESOURCE_STATE_GENERIC_READ)),
      size_(size) {
    const D3D12_RANGE noRead{0, 0};
    void*             data{};
    Check(resource_->Map(0, &noRead, &data), "map frame upload page");
    mapped_ = static_cast<std::byte*>(data);
}

}  // namespace XOS::Nerion::Detail::D3D
