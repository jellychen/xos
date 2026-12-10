/**
 * @file video-compositor.cc
 * @brief Implements fitted placement and SDR straight-alpha layer blending.
 */

#include "video-compositor.h"
#include "frame-storage.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

extern "C" {
#include <libavutil/imgutils.h>
}

namespace XOS::AV::Detail {
namespace {

/**
 * @brief Blend one SDR channel through a linear-light lookup table.
 * @param back Opaque background channel in display-encoded RGB.
 * @param front Foreground channel in display-encoded RGB.
 * @param alpha Effective coverage in [1, 254].
 * @return Display-encoded blended RGB channel.
 */
std::uint8_t Blend(std::uint8_t back, std::uint8_t front, unsigned alpha) {
    static const auto toLinear = [] {
        std::array<unsigned, 256> values{};
        for (unsigned i = 0; i < values.size(); ++i) {
            const auto c      = i / 255.0;
            const auto linear = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
            values[i]         = static_cast<unsigned>(std::lround(linear * 65535));
        }
        return values;
    }();
    static const auto toDisplay = [] {
        std::array<std::uint8_t, 4097> values{};
        for (unsigned i = 0; i < values.size(); ++i) {
            const auto c = i / 4096.0;
            const auto display =
                c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
            values[i] = static_cast<std::uint8_t>(std::lround(display * 255));
        }
        return values;
    }();
    const auto linear = (toLinear[front] * alpha + toLinear[back] * (255 - alpha) + 127) / 255;
    return toDisplay[(linear + 8) / 16];
}

}  // namespace

/**
 * @brief Reject invalid placements before starting any decoders.
 * @param placement Normalized canvas rectangle.
 * @param opacity Linear coverage.
 */
void VideoCompositor::Validate(const VideoPlacement& placement, float opacity) {
    constexpr auto kEpsilon = 4 * std::numeric_limits<double>::epsilon();
    if (!(placement.x_ >= 0 && placement.y_ >= 0 && placement.width_ > 0 && placement.height_ > 0 &&
          placement.x_ + placement.width_ <= 1 + kEpsilon &&
          placement.y_ + placement.height_ <= 1 + kEpsilon && opacity >= 0 && opacity <= 1)) {
        throw Error{
            Error::Code::INVALID_ARGUMENT,
            "Video placement and opacity must fit inside the canvas"};
    }
}

/**
 * @brief Allocate a black, opaque RGBA canvas.
 * @param width Canvas width.
 * @param height Canvas height.
 * @param timestamp Output timeline timestamp.
 * @param duration Display interval of the frame.
 * @return Mutable canvas.
 */
std::shared_ptr<VideoFrame>
VideoCompositor::Canvas(int width, int height, MediaTime timestamp, MediaTime duration) {
    const auto bytes = av_image_get_buffer_size(AV_PIX_FMT_RGBA, width, height, 32);
    Check(bytes, Error::Code::INVALID_ARGUMENT, "Validate timeline canvas");
    auto canvas        = std::make_shared<VideoFrame>();
    canvas->timestamp_ = timestamp;
    canvas->duration_  = duration;
    canvas->width_     = width;
    canvas->height_    = height;
    canvas->opaque_    = true;
    const auto stride  = static_cast<int>((static_cast<std::int64_t>(width) * 4 + 31) & ~31);
    canvas->stride_    = stride;
    canvas->pixels_.resize(static_cast<std::size_t>(bytes) + AV_INPUT_BUFFER_PADDING_SIZE);
    std::uint8_t*        data[4]    = {canvas->pixels_.data()};
    const std::ptrdiff_t strides[4] = {stride};
    Check(
        av_image_fill_black(data, strides, AV_PIX_FMT_RGBA, AVCOL_RANGE_JPEG, width, height),
        Error::Code::INTERNAL,
        "Clear timeline canvas");
    return canvas;
}

/**
 * @brief Letterbox the source inside its rectangle and blend it onto the canvas.
 * @param canvas Destination image.
 * @param source Source image in display orientation.
 * @param placement Normalized display rectangle.
 * @param opacity Multiplicative layer opacity.
 * @param stop Cancellation checked before scaling and in the blend loop.
 */
void VideoCompositor::Paint(
    VideoFrame&           canvas,
    const VideoFrame&     source,
    const VideoPlacement& placement,
    float                 opacity,
    Common::StopToken     stop) {
    CheckStop(stop);
    static_cast<void>(RgbaBytes(source));
    const auto left  = static_cast<int>(std::lround(placement.x_ * canvas.width_));
    const auto top   = static_cast<int>(std::lround(placement.y_ * canvas.height_));
    const auto right = std::min(
        canvas.width_,
        static_cast<int>(std::lround((placement.x_ + placement.width_) * canvas.width_)));
    const auto bottom = std::min(
        canvas.height_,
        static_cast<int>(std::lround((placement.y_ + placement.height_) * canvas.height_)));
    const auto areaWidth  = right - left;
    const auto areaHeight = bottom - top;
    if (areaWidth <= 0 || areaHeight <= 0 || opacity <= 0) {
        return;
    }

    const auto scale = std::min(
        static_cast<double>(areaWidth) / source.width_,
        static_cast<double>(areaHeight) / source.height_);
    const auto width =
        std::clamp(static_cast<int>(std::lround(scale * source.width_)), 1, areaWidth);
    const auto height =
        std::clamp(static_cast<int>(std::lround(scale * source.height_)), 1, areaHeight);
    const auto  x      = left + (areaWidth - width) / 2;
    const auto  y      = top + (areaHeight - height) / 2;
    const auto* pixels = source.pixels_.data();
    int         stride = source.stride_;
    if (width != source.width_ || height != source.height_) {
        const auto bytes = av_image_get_buffer_size(AV_PIX_FMT_RGBA, width, height, 32);
        Check(bytes, Error::Code::INVALID_ARGUMENT, "Validate scaled timeline image");
        stride = static_cast<int>((static_cast<std::int64_t>(width) * 4 + 31) & ~31);
        scaled_.resize(static_cast<std::size_t>(bytes) + AV_INPUT_BUFFER_PADDING_SIZE);
        scaler_.reset(sws_getCachedContext(
            scaler_.release(),
            source.width_,
            source.height_,
            AV_PIX_FMT_RGBA,
            width,
            height,
            AV_PIX_FMT_RGBA,
            SWS_BILINEAR,
            nullptr,
            nullptr,
            nullptr));
        if (!scaler_) {
            throw Error{Error::Code::UNSUPPORTED, "Cannot scale timeline layer"};
        }
        const std::uint8_t* input[4]        = {PaddedRgba(source, padded_)};
        const int           inputStride[4]  = {source.stride_};
        std::uint8_t*       output[4]       = {scaled_.data()};
        const int           outputStride[4] = {stride};
        const auto          scaledRows =
            sws_scale(scaler_.get(), input, inputStride, 0, source.height_, output, outputStride);
        if (scaledRows != height) {
            Check(scaledRows, Error::Code::DECODE, "Scale timeline video layer");
            throw Error{Error::Code::DECODE, "Incomplete scaled timeline image"};
        }
        pixels = scaled_.data();
    }

    const auto coverage = static_cast<unsigned>(std::lround(opacity * 255.0f));
    for (int row = 0; row < height; ++row) {
        if (row % 32 == 0) {
            CheckStop(stop);
        }
        const auto* front = pixels + static_cast<std::size_t>(row) * stride;
        auto*       back =
            canvas.pixels_.data() + static_cast<std::size_t>(y + row) * canvas.stride_ + x * 4;
        if (source.opaque_ && coverage == 255) {
            std::memcpy(back, front, static_cast<std::size_t>(width) * 4);
            continue;
        }
        for (int column = 0; column < width; ++column, front += 4, back += 4) {
            const auto alpha = (front[3] * coverage + 127) / 255;
            if (alpha == 255) {
                std::memcpy(back, front, 4);
            } else if (alpha != 0) {
                back[0] = Blend(back[0], front[0], alpha);
                back[1] = Blend(back[1], front[1], alpha);
                back[2] = Blend(back[2], front[2], alpha);
            }
        }
    }
}

}  // namespace XOS::AV::Detail
