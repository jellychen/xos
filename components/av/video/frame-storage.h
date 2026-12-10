/**
 * @file frame-storage.h
 * @brief Validates packed RGBA storage before handing it to a scaler.
 */

#ifndef XOS_AV_VIDEO_FRAME_STORAGE_H
#define XOS_AV_VIDEO_FRAME_STORAGE_H

#include "operation.h"
#include "video-frame.h"

#include <limits>

namespace XOS::AV::Detail {

/**
 * @brief Get the number of bytes occupied by the declared RGBA rows.
 * @param frame Frame or application-provided effect output.
 * @return Logical size in bytes, excluding optional trailing padding.
 */
inline std::size_t RgbaBytes(const VideoFrame& frame) {
    if (frame.width_ <= 0 || frame.height_ <= 0 ||
        frame.width_ > std::numeric_limits<int>::max() / 4 || frame.stride_ < frame.width_ * 4 ||
        frame.pixels_.size() / static_cast<std::size_t>(frame.stride_) <
            static_cast<std::size_t>(frame.height_)) {
        throw Error{Error::Code::INVALID_ARGUMENT, "Invalid RGBA frame dimensions or storage"};
    }
    return static_cast<std::size_t>(frame.stride_) * frame.height_;
}

/**
 * @brief Preserve sufficient trailing storage for swscale's SIMD reads.
 * @param frame Input RGBA image.
 * @param scratch Reusable temporary storage when the original is unpadded.
 * @return Pixel pointer into frame or scratch, valid until the next mutation.
 */
inline const std::uint8_t* PaddedRgba(const VideoFrame& frame, std::vector<std::uint8_t>& scratch) {
    const auto  bytes = RgbaBytes(frame);
    const auto* data  = frame.pixels_.data();
    if (frame.pixels_.size() - bytes >= AV_INPUT_BUFFER_PADDING_SIZE) {
        return data;
    }
    if (scratch.max_size() < bytes || scratch.max_size() - bytes < AV_INPUT_BUFFER_PADDING_SIZE) {
        throw Error{Error::Code::INVALID_ARGUMENT, "RGBA storage exceeds the scaler's limits"};
    }
    scratch.assign(data, data + bytes);
    scratch.resize(bytes + AV_INPUT_BUFFER_PADDING_SIZE);
    return scratch.data();
}

}  // namespace XOS::AV::Detail

#endif
