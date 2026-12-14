/**
 * @file video-surface.h
 * @brief Describes an immutable decoded picture retained for a presentation backend.
 */

#ifndef XOS_AV_VIDEO_SURFACE_H
#define XOS_AV_VIDEO_SURFACE_H

#include "../error.h"
#include "video-frame.h"
#include "video-decode-options.h"

#include <array>

struct AVFrame;

namespace XOS::AV {

/**
 * @brief Shared decoder storage for a single decoded frame.
 * @details Planes and handles are borrowed until the last surface reference is released.
 * Keep that reference through GPU completion. Do not retain a history of decoder surfaces.
 */
class VideoSurface {
public:

    /** @brief How the picture is accessible to a renderer. */
    enum class Storage {
        CPU,
        CORE_VIDEO,   ///< CVPixelBuffer.
        D3D11,        ///< ID3D11Texture2D and array slice.
        DXGI_SHARED,  ///< Shared NV12 or P010 resource published with DXGI mutex key 1.
        DXGI_RGBA,    ///< Display-oriented RGBA8 NT handle. format_ describes the decoder input.
        DRM_PRIME,    ///< AVDRMFrameDescriptor with borrowed DMA-BUF descriptors.
        HARDWARE,     ///< Other hardware frame exposed via DecoderFrame().
        MEDIA_CODEC,  ///< Android decoder output bound to a native presentation surface.
    };
    /** @brief Plane layout. P010 stores ten significant bits in the high bits of each word. */
    enum class Format {
        I420,
        NV12,
        P010,
        OTHER
    };
    /** @brief Matrix for conversion to RGB. */
    enum class Matrix {
        BT601,
        BT709,
        BT2020,
        FCC,
        SMPTE240
    };

    virtual ~VideoSurface() = default;

    /**
     * @brief Materialize this picture for a CPU consumer or incompatible device.
     * @return An independent display-oriented RGBA frame, or a typed transfer error.
     */
    [[nodiscard]] virtual Result<VideoFramePtr> ReadRgba() const = 0;

    /**
     * @brief Submit a native decoder output buffer to its configured display surface.
     * @details Call once for a selected Android MediaCodec picture. Drop skipped frames normally.
     * @return UNSUPPORTED when the decoder does not own a display surface.
     */
    [[nodiscard]] virtual Result<> PresentToSurface() const {
        return Result<>::Failure({Error::Code::UNSUPPORTED, "No native output surface"});
    }

    /**
     * @brief Borrow the original FFmpeg AVFrame, including its device and synchronization state.
     * @details Use only with the matching FFmpeg SDK. Do not mutate or free it.
     * @return A ref-counted frame borrowed for the lifetime of this surface.
     */
    [[nodiscard]] virtual const AVFrame* DecoderFrame() const noexcept = 0;

    Storage     storage_{Storage::CPU};           ///< Memory domain of the retained picture.
    FrameOutput requested_{FrameOutput::NATIVE};  ///< Storage requested for this picture.
    bool   export_busy_{};  ///< Retryable contention, distinct from an unsupported texture format.
    Format format_{Format::I420};   ///< Pixel layout before color conversion.
    Matrix matrix_{Matrix::BT601};  ///< YUV to RGB transform.
    bool   full_range_{};           ///< Full range instead of studio levels.
    int    rotation_{};             ///< Counterclockwise display rotation in degrees.
    std::array<const std::uint8_t*, 3> planes_{};  ///< CPU planes in coded orientation.
    std::array<int, 3> strides_{};  ///< Positive bytes per row for each populated plane.
    void* native_handle_{};         ///< Borrowed backend object, null for CPU and generic hardware.
    std::uintptr_t array_slice_{};  ///< D3D11 texture subresource.
};

}  // namespace XOS::AV

#endif
