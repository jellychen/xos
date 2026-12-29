/**
 * @file d3d-video-importer.h
 * @brief Import immutable video textures on the window's D3D12 device.
 */

#ifndef XOS_UI_D3D_VIDEO_IMPORTER_H
#define XOS_UI_D3D_VIDEO_IMPORTER_H

#include "../../../../renderer/video/video-importer.h"

struct ID3D12Device;

namespace XOS::UI::Detail {

/**
 * @brief Share RGB resources without uploading them through the CPU.
 */
class D3dVideoImporter final : public VideoImporter {
public:

    /**
     * @brief Borrow the device that owns this Ganesh context.
     * @param context Context for the current operation.
     * @param device Native device for this operation.
     */
    D3dVideoImporter(GrDirectContext& context, ID3D12Device& device)
        : VideoImporter(context), device_(device) {
    }

    /**
     * @brief Ganesh D3D12 expects a single-plane shader resource.
     * @return Frame format negotiated with the video decoder.
     */
    [[nodiscard]] AV::FrameOutput Output() const noexcept override {
        return AV::FrameOutput::SHARED_RGBA;
    }

    /**
     * @brief Open a compatible shared handle on this adapter.
     * @param source Source of the operation.
     * @param info Metadata for the current operation.
     * @return Imported image, or null when this path cannot handle the frame.
     */
    sk_sp<SkImage> Import(
        const std::shared_ptr<const AV::VideoSurface>& source,
        const SkYUVAInfo&                              info) override;

private:

    /**
     * @brief Window-owned D3D12 device.
     */
    ID3D12Device& device_;
};

}  // namespace XOS::UI::Detail
#endif
