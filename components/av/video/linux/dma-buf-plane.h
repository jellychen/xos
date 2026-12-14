/**
 * @file dma-buf-plane.h
 * @brief Validate the same DRM PRIME layout for EGL, ANGLE and Vulkan.
 */

#ifndef XOS_AV_DMA_BUF_PLANE_H
#define XOS_AV_DMA_BUF_PLANE_H

#include <cstdint>
#include <limits>

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/hwcontext_drm.h>
}

namespace XOS::AV::Detail {

/** @brief Borrow one plane of a composed or split NV12 or P010 DRM descriptor. */
struct DmaBufPlane {
    static constexpr std::uint64_t kInvalidModifier = 0x00ffffffffffffffULL;
    int                            fd_{-1};
    int                            offset_{};
    int                            pitch_{};
    std::uint32_t                  format_{};
    std::uint64_t                  modifier_{};
    std::uint64_t                  size_{};

    /**
     * @brief Identify a native frame independently of an optional hardware frames context.
     * @param frame DRM PRIME frame retaining the full descriptor.
     * @return Plane layout or AV_PIX_FMT_NONE for an unsupported format.
     */
    [[nodiscard]] static AVPixelFormat Layout(const AVFrame& frame);

    /**
     * @brief Validate every visible row against the exported allocation before GPU import.
     * @param handle Borrowed DRM PRIME descriptor owned by the decoded picture.
     * @param index Zero for luma or one for interleaved chroma.
     * @param width Width of this plane in texels.
     * @param height Height of this plane in texels.
     * @param wide Use 16-bit components for P010.
     * @return True only if the entire view fits the advertised storage.
     */
    bool Read(const void* handle, int index, int width, int height, bool wide = false) noexcept {
        if (!handle || index < 0 || index > 1 || width <= 0 || height <= 0) {
            return false;
        }
        const auto&             drm   = *static_cast<const AVDRMFrameDescriptor*>(handle);
        const bool              split = drm.nb_layers == 2;
        constexpr std::uint32_t kNv12 = 0x3231564e, kP010 = 0x30313050;
        constexpr std::uint32_t kR8 = 0x20203852, kGr88 = 0x38385247;
        constexpr std::uint32_t kR16 = 0x20363152, kGr1616 = 0x32335247;
        format_ = wide ? (index ? kGr1616 : kR16) : (index ? kGr88 : kR8);
        if (drm.nb_objects < 1 || drm.nb_objects > AV_DRM_MAX_PLANES ||
            (!split && (drm.nb_layers != 1 || drm.layers[0].format != (wide ? kP010 : kNv12)))) {
            return false;
        }
        const auto& layer = drm.layers[split ? index : 0];
        if (layer.nb_planes != (split ? 1 : 2) || (split && layer.format != format_)) {
            return false;
        }
        const auto& plane = layer.planes[split ? 0 : index];
        if (plane.object_index < 0 || plane.object_index >= drm.nb_objects || plane.offset < 0 ||
            plane.offset > std::numeric_limits<int>::max() || plane.pitch <= 0 ||
            plane.pitch > std::numeric_limits<int>::max()) {
            return false;
        }
        const auto& object = drm.objects[plane.object_index];
        fd_                = object.fd;
        modifier_          = object.format_modifier;
        size_              = object.size;
        offset_            = static_cast<int>(plane.offset);
        pitch_             = static_cast<int>(plane.pitch);
        const auto bytes   = (index + 1) * (wide ? 2 : 1);
        const auto row     = static_cast<std::uint64_t>(width) * bytes;
        const auto offset  = static_cast<std::uint64_t>(offset_);
        const auto pitch   = static_cast<std::uint64_t>(pitch_);
        if (fd_ < 0 || pitch < row || offset >= size_ || row > size_ - offset ||
            (wide && (offset % bytes || pitch % bytes))) {
            return false;
        }
        return static_cast<std::uint64_t>(height - 1) <= (size_ - offset - row) / pitch;
    }
};
}  // namespace XOS::AV::Detail
#endif
