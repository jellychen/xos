/**
 * @file pixels.cc
 * @brief Converts native camera and screen planes into owned BGRA frames.
 */

#include "pixels.h"

extern "C" {
#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include <cstring>

namespace XOS::Capture::Detail {

bool ConvertPixels(VideoFrame& frame, PixelFormat format,
    const std::array<const std::uint8_t*, 4>& planes, const std::array<int, 4>& strides,
    bool fullRange) {
    if (!ValidFrame(frame)) {
        return false;
    }
    if (format == PixelFormat::BGRA || format == PixelFormat::RGBA) {
        const int rowBytes = frame.width_ * 4;
        if (!planes[0] || strides[0] < rowBytes) {
            return false;
        }
        for (int row = 0; row < frame.height_; ++row) {
            const auto* source = planes[0] + static_cast<std::size_t>(row) * strides[0];
            auto* target = frame.bgra_.data() + static_cast<std::size_t>(row) * rowBytes;
            if (format == PixelFormat::BGRA) {
                std::memcpy(target, source, rowBytes);
                for (int col = 3; col < rowBytes; col += 4) {
                    target[col] = 255;
                }
            } else {
                for (int col = 0; col < rowBytes; col += 4) {
                    target[col] = source[col + 2];
                    target[col + 1] = source[col + 1];
                    target[col + 2] = source[col];
                    target[col + 3] = 255;
                }
            }
        }
        return true;
    }
    AVPixelFormat source = AV_PIX_FMT_NONE;
    switch (format) {
        case PixelFormat::NV12: source = AV_PIX_FMT_NV12; break;
        case PixelFormat::NV21: source = AV_PIX_FMT_NV21; break;
        case PixelFormat::I420: source = AV_PIX_FMT_YUV420P; break;
        default: return false;
    }
    int rowBytes[4]{};
    if (av_image_fill_linesizes(rowBytes, source, frame.width_) < 0) {
        return false;
    }
    for (std::size_t plane = 0; plane < planes.size(); ++plane) {
        if (rowBytes[plane] && (!planes[plane] || strides[plane] < rowBytes[plane])) {
            return false;
        }
    }
    // Native buffers can end at the last pixel. FFmpeg's SIMD converters require padded input.
    const auto freeFrame = [](AVFrame* image) { av_frame_free(&image); };
    const std::unique_ptr<AVFrame, decltype(freeFrame)> input(av_frame_alloc(), freeFrame);
    if (!input) {
        return false;
    }
    input->format = source;
    input->width = frame.width_;
    input->height = frame.height_;
    if (av_frame_get_buffer(input.get(), 0) < 0) {
        return false;
    }
    auto nativePlanes = planes;
    av_image_copy(input->data, input->linesize, nativePlanes.data(), strides.data(), source, frame.width_, frame.height_);
    std::unique_ptr<SwsContext, decltype(&sws_freeContext)> scaler(
        sws_getContext(frame.width_, frame.height_, source, frame.width_, frame.height_,
            AV_PIX_FMT_BGRA, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr), sws_freeContext);
    if (!scaler) {
        return false;
    }
    const int* matrix = sws_getCoefficients(frame.width_ >= 1280 ? SWS_CS_ITU709 : SWS_CS_ITU601);
    if (sws_setColorspaceDetails(scaler.get(), matrix, fullRange, matrix, 1, 0, 1 << 16, 1 << 16) < 0) {
        return false;
    }
    const std::uint8_t* paddedPlanes[4] = {input->data[0], input->data[1], input->data[2], input->data[3]};
    std::uint8_t* output[4] = {frame.bgra_.data()};
    const int outputStride[4] = {frame.width_ * 4};
    if (sws_scale(scaler.get(), paddedPlanes, input->linesize, 0, frame.height_, output, outputStride) != frame.height_) {
        return false;
    }
    for (std::size_t i = 3; i < frame.bgra_.size(); i += 4) {
        frame.bgra_[i] = 255;
    }
    return true;
}

}  // namespace XOS::Capture::Detail
