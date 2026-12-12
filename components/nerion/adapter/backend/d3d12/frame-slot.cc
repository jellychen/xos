/**
 * @file frame-slot.cc
 * @brief Recycle per-frame native lifetimes and allocate staging slices from mapped pages.
 */

#include "frame-slot.h"

#include <algorithm>
#include <bit>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Reusable allocation unit and maximum idle staging pages per frame slot.
 */
constexpr std::size_t kPageBytes     = 512 * 1024;
constexpr std::size_t kRetainedPages = 8;

}  // namespace

/**
 * @brief Allocate a linear slice or reserve a dedicated upload for a large transfer.
 * @param device Native device whose queue issues the transfer.
 * @param size Bytes written by the caller.
 * @param alignment Power-of-two GPU alignment.
 * @return CPU address and matching GPU buffer range.
 */
UploadSlice FrameSlot::Upload(ID3D12Device* device, std::size_t size, std::size_t alignment) {
    if (size > kPageBytes || !std::has_single_bit(alignment) || alignment > kPageBytes) {
        UploadPage dedicated(device, size);
        references_.emplace_back(dedicated.resource_);
        return {dedicated.resource_.Get(), 0, dedicated.mapped_};
    }
    for (;;) {
        /*
         * Pages already referenced by this recording remain alive even when a later batch grows
         * the pool. Retiring the slot resets the cursors and trims pages past the cache budget.
         */
        if (upload_page_ == uploads_.size()) {
            uploads_.emplace_back(device, kPageBytes);
        }
        auto&      page   = uploads_[upload_page_];
        const auto offset = (page.used_ + alignment - 1) & ~(alignment - 1);
        if (offset + size <= page.size_) {
            page.used_ = offset + size;
            return {page.resource_.Get(), offset, page.mapped_ + offset};
        }
        ++upload_page_;
    }
}

/**
 * @brief Retire one completed frame's transient state before it records again.
 */
void FrameSlot::Recycle() {
    completion_             = 0;
    timing_pending_         = false;
    has_readback_timestamp_ = false;
    references_.clear();
    instance_uploads_.clear();
    if (uploads_.size() > kRetainedPages) {
        uploads_.erase(uploads_.begin() + kRetainedPages, uploads_.end());
    }
    upload_page_ = 0;
    for (auto& page : uploads_) {
        page.used_ = 0;
    }

    /*
     * A backing owner can run application cleanup. Publish the idle slot first.
     */
    host_lease_.reset();
}

}  // namespace XOS::Nerion::Detail::D3D
