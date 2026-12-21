/**
 * @file world-light-uploads.h
 * @brief Retain immutable GPU light records shared by D3D12 diffuse and specular traces.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_WORLD_LIGHT_UPLOADS_H
#define NXR_RENDER_ADAPTER_D3D12_WORLD_LIGHT_UPLOADS_H

#include "graphics.h"

#include <array>
#include <memory>

namespace XOS::Nerion::Detail {
class EmissiveLighting;
}

namespace XOS::Nerion::Detail::D3D {

struct FrameSlot;

/**
 * @brief Reuse world-light records across two or more Views on one submission stream.
 */
class WorldLightUploads final {
public:

    /**
     * @brief Stage a new record set or reuse one already readable by either trace.
     * @param device Owning D3D12 device.
     * @param slot Recording slot whose fence protects the returned native resource.
     * @param lighting Immutable world radiance and visibility, or null for the screen-only path.
     * @return Borrowed GPU buffer in PIXEL_SHADER_RESOURCE state, valid through the slot fence.
     */
    [[nodiscard]] ID3D12Resource* Stage(
        ID3D12Device*                                  device,
        FrameSlot&                                     slot,
        const std::shared_ptr<const EmissiveLighting>& lighting);

    /**
     * @brief Drop entries after a recording may have been canceled before its copies submitted.
     */
    void Reset() noexcept;

private:

    /**
     * @brief Hold the published CPU snapshot together with its device-local record buffer.
     */
    struct Entry {
        /**
         * @brief Immutable record owner used for identity and exact content checks.
         */
        std::shared_ptr<const EmissiveLighting> lighting_;

        /**
         * @brief GPU copy leased by each slot that reads it.
         */
        ComPtr<ID3D12Resource> buffer_;
    };

    /**
     * @brief Keep a bounded set of recent world snapshots, with the latest first.
     */
    std::array<Entry, 4> entries_;

    /**
     * @brief Shared zero header for rays that only consult screen-space inputs.
     */
    ComPtr<ID3D12Resource> empty_;
};

}  // namespace XOS::Nerion::Detail::D3D

#endif
