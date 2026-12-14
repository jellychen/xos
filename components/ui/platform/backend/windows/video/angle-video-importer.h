/**
 * @file angle-video-importer.h
 * @brief Samples a D3D11 video surface from an ANGLE window.
 */

#ifndef XOS_UI_ANGLE_VIDEO_IMPORTER_H
#define XOS_UI_ANGLE_VIDEO_IMPORTER_H

#include "../win32-angle-api.h"
#include "../../video/gl-video-importer.h"

#include <d3d11.h>
#include <wrl/client.h>

namespace XOS::UI::Detail {

/** @brief Bridge a decoder device and ANGLE's actual D3D11 device through keyed DXGI textures. */
class AngleVideoImporter final : public GlVideoImporter {
public:

    /** @brief Discover optional ANGLE extension functions on the selected display. */
    AngleVideoImporter(
        GrDirectContext&           context,
        sk_sp<const GrGLInterface> gl,
        const Win32AngleApi&       api,
        void*                      display,
        bool                       vulkan);

    /** @brief Probe GL external-memory or the D3D11 EGL bridge on this display only. */
    [[nodiscard]] bool Available() const noexcept override;
    /** @brief ANGLE Vulkan consumes shared RGB handles when its GL extensions allow it. */
    [[nodiscard]] AV::FrameOutput Output() const noexcept override;
    /** @brief Route by the actual ANGLE device selected by the window. */
    sk_sp<SkImage> Import(
        const std::shared_ptr<const AV::VideoSurface>& source,
        const SkYUVAInfo&                              info) override;

private:

    /** @brief Acquire a published frame without waiting and create a view for each plane. */
    std::shared_ptr<const void> Create(
        const std::shared_ptr<const AV::VideoSurface>& source,
        SkISize                                        size,
        void*                                          images[2]) override;

    Microsoft::WRL::ComPtr<ID3D11Device> device_;  ///< ANGLE device, never a guessed adapter.
    void*(WINAPI* create_)(void*, void*, unsigned, void*, const int*){};  ///< eglCreateImageKHR.
    bool vulkan_{};  ///< This ANGLE display uses Vulkan, with no D3D11 device to query.
    void(WINAPI* create_memory_)(int, unsigned*){};
    void(WINAPI* delete_memory_)(int, const unsigned*){};
    void(WINAPI* set_parameter_)(unsigned, unsigned, const int*){};
    void(WINAPI* import_handle_)(unsigned, std::uint64_t, unsigned, void*){};
    void(WINAPI* storage_)(unsigned, int, unsigned, int, int, unsigned, std::uint64_t){};
};

}  // namespace XOS::UI::Detail

#endif
