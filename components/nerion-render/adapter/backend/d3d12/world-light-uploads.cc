/**
 * @file world-light-uploads.cc
 * @brief Publish world lighting once per unique record set and retain active GPU readers.
 */

#include "world-light-uploads.h"
#include "frame-slot.h"
#include "../../../postprocess/pass/emissive-lighting.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace XOS::Nerion::Detail::D3D {
namespace {

/**
 * @brief Copy immutable world records into read-only device-local storage.
 * @param device Owning graphics device.
 * @param slot Active command list and its fence-protected staging allocator.
 * @param records Nonempty shader records, beginning with a float4 count header.
 * @return Owned buffer transitioned to PIXEL_SHADER_RESOURCE within the list.
 */
[[nodiscard]] ComPtr<ID3D12Resource>
UploadWorldLighting(ID3D12Device* device, FrameSlot& slot, std::span<const glm::vec4> records) {
    /*
     * The shader's raw buffer reads use a 32-bit byte offset.
     */
    const auto bytes = records.size_bytes();
    if (bytes > std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("D3D12 world-light records exceed native byte addressing");
    }
    const auto upload = slot.Upload(device, bytes, sizeof(glm::vec4));
    std::memcpy(upload.data_, records.data(), bytes);
    auto buffer = Allocate(
        device, BufferDescription(bytes), D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
    auto* const list = slot.list_.Get();
    list->CopyBufferRegion(buffer.Get(), 0, upload.resource_, upload.offset_, bytes);
    Transition(
        list,
        buffer.Get(),
        D3D12_RESOURCE_STATE_COPY_DEST,
        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    return buffer;
}

}  // namespace

/**
 * @brief Lease one immutable GPU record buffer for the calling trace.
 * @param device Owning D3D12 device.
 * @param slot Recording slot responsible for keeping the buffer alive.
 * @param lighting Published inputs, possibly shared by diffuse and specular passes.
 * @return Shader-readable GPU resource protected until the slot completes.
 */
ID3D12Resource* WorldLightUploads::Stage(
    ID3D12Device*                                  device,
    FrameSlot&                                     slot,
    const std::shared_ptr<const EmissiveLighting>& lighting) {
    /*
     * The shaders still read a valid header when no world emitters were requested.
     */
    if (!lighting || lighting->Packed().empty()) {
        if (!empty_) {
            const glm::vec4 zero{0};
            empty_ = UploadWorldLighting(device, slot, {&zero, 1});
        }
        slot.references_.emplace_back(empty_);
        return empty_.Get();
    }

    /*
     * The two trace lobes usually refer to one snapshot. Check identity before
     * comparing bytes so a second consumer does not scan a large visibility array.
     */
    const auto matchesIdentity = [&](const Entry& entry) { return entry.lighting_ == lighting; };
    auto       match           = std::ranges::find_if(entries_, matchesIdentity);
    if (match == entries_.end()) {
        match = std::ranges::find_if(entries_, [&](const Entry& entry) {
            return SameWorldLighting(entry.lighting_.get(), lighting.get());
        });
    }
    if (match == entries_.end()) {
        /*
         * A different snapshot may still be sampled by an earlier command.
         * Publish new native storage and let those slots retain evicted buffers.
         */
        auto buffer = UploadWorldLighting(device, slot, lighting->Packed());
        std::move_backward(entries_.begin(), entries_.end() - 1, entries_.end());
        entries_.front() = {lighting, std::move(buffer)};
    } else {
        /*
         * Cache the current owner on a content hit so its next trace is an identity hit.
         */
        std::rotate(entries_.begin(), match, match + 1);
        entries_.front().lighting_ = lighting;
    }
    const auto& buffer = entries_.front().buffer_;
    slot.references_.emplace_back(buffer);
    return buffer.Get();
}

/**
 * @brief Discard cache ownership while recorded slots preserve their own leases.
 */
void WorldLightUploads::Reset() noexcept {
    entries_ = {};
    empty_.Reset();
}

}  // namespace XOS::Nerion::Detail::D3D
