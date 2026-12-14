/**
 * @file frame-layout.h
 * @brief Validate the complete readable range of decoded software video planes.
 */

#ifndef XOS_AV_VIDEO_FRAME_LAYOUT_H
#define XOS_AV_VIDEO_FRAME_LAYOUT_H

#include <cstddef>
#include <cstdint>
#include <limits>

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
}

namespace XOS::AV::Detail {

/**
 * @brief Check every visible row before handing a decoder buffer to Skia or swscale.
 * @param frame Software frame with positive or negative line strides.
 * @param mapped True only for a direct Core Video map whose AVBufferRef owns the mapping,
 *               while Core Video owns the pixel addresses.
 * @return Whether all the planes cover the declared image without wrapping an offset.
 */
inline bool ValidFrameLayout(const AVFrame& frame, bool mapped = false) noexcept {
    const auto  format     = static_cast<AVPixelFormat>(frame.format);
    const auto* descriptor = av_pix_fmt_desc_get(format);
    if (!descriptor || (descriptor->flags & AV_PIX_FMT_FLAG_HWACCEL) || frame.width <= 0 ||
        frame.height <= 0 || !frame.buf[0] || !frame.extended_data || frame.nb_extended_buf < 0 ||
        (frame.nb_extended_buf && !frame.extended_buf)) {
        return false;
    }

    /*
     * FFmpeg computes the active bytes in odd-sized chroma rows and special palette planes.
     * Use the tightly packed sizes only to derive the row counts.
     */
    int lines[4]{};
    if (av_image_fill_linesizes(lines, format, frame.width) < 0) {
        return false;
    }
    const std::ptrdiff_t packed[]{lines[0], lines[1], lines[2], lines[3]};
    std::size_t          sizes[4]{};
    if (av_image_fill_plane_sizes(sizes, format, frame.height, packed) < 0 || !sizes[0]) {
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        if (!sizes[i]) {
            continue;
        }
        const bool palette = (descriptor->flags & AV_PIX_FMT_FLAG_PAL) && i == 1;
        if (!frame.data[i] || frame.extended_data[i] != frame.data[i] ||
            (!palette && lines[i] <= 0) || frame.linesize[i] == std::numeric_limits<int>::min()) {
            return false;
        }
        const std::uint64_t row    = palette ? sizes[i] : static_cast<std::size_t>(lines[i]);
        const auto          stride = static_cast<std::int64_t>(frame.linesize[i]);
        const auto          pitch  = static_cast<std::uint64_t>(stride < 0 ? -stride : stride);
        if (!palette && pitch < row) {
            return false;
        }
        const auto distance = (sizes[i] / row - 1) * pitch;
        const auto address  = reinterpret_cast<std::uintptr_t>(frame.data[i]);
        if (distance > std::uint64_t(std::numeric_limits<std::ptrdiff_t>::max()) - row ||
            (stride < 0 && distance > address)) {
            return false;
        }
        const auto first = stride < 0 ? address - distance : address;
        const auto span  = distance + row;
        if (span > std::numeric_limits<std::uintptr_t>::max() - first) {
            return false;
        }
        if (!mapped) {
            const auto* owner = av_frame_get_plane_buffer(&frame, i);
            if (!owner || !owner->data) {
                return false;
            }
            const auto base = reinterpret_cast<std::uintptr_t>(owner->data);
            if (first < base || span > owner->size || first - base > owner->size - span) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace XOS::AV::Detail
#endif
