/**
 * @file pose-uploads.cc
 * @brief Share slot-owned skin and Morph uploads between separate passes and draw batches.
 */

#include "pose-uploads.h"

#include <cstring>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Drop addresses that belong to the preceding command list.
 */
void PoseUploads::Reset() noexcept {
    recent_ = {};
    ranges_.clear();
}

/**
 * @brief Stage immutable bytes on their first use and share the fenced range on later uses.
 * @param device Device for any additional upload pages.
 * @param slot Active frame slot owning the mapped storage.
 * @param bytes Complete immutable pose array used as the lookup key and upload payload.
 * @return Address of the array on the current command list.
 */
D3D12_GPU_VIRTUAL_ADDRESS
PoseUploads::Stage(ID3D12Device* device, FrameSlot& slot, std::span<const std::byte> bytes) {
    const auto* source = bytes.data();
    if (recent_.first == source) {
        /*
         * Consecutive groups of the same skinned mesh commonly share this exact array.
         */
        return recent_.second;
    }
    if (const auto known = ranges_.find(source); known != ranges_.end()) {
        recent_ = *known;
        return recent_.second;
    }

    /*
     * A scene with one animated mesh needs only the inline entry. Copy the first
     * entry into the table before replacing it when a second array appears.
     */
    if (recent_.first && ranges_.empty()) {
        ranges_.emplace(recent_);
    }
    constexpr std::size_t kPoseAlignment = 16;
    const auto            upload         = slot.Upload(device, bytes.size(), kPoseAlignment);
    std::memcpy(upload.data_, bytes.data(), bytes.size());
    const auto address = upload.Address();
    if (recent_.first) {
        ranges_.emplace(source, address);
    }
    recent_ = {source, address};
    return address;
}

}  // namespace XOS::Nerion::Detail::D3D
