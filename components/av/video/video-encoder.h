/**
 * @file video-encoder.h
 * @brief Shares hardware encoder negotiation between probing and timeline export.
 */

#ifndef XOS_AV_VIDEO_ENCODER_H
#define XOS_AV_VIDEO_ENCODER_H

#include "composition-settings.h"
#include "../audio/ffmpeg.h"

namespace XOS::AV::Detail {

/**
 * @brief Check for a compiled MP4 encoder understood by the built-in export pipeline.
 * @param format Requested container.
 * @return True if at least one registered encoder can be tried.
 */
[[nodiscard]] bool HasVideoEncoder(const AVOutputFormat& format) noexcept;

/**
 * @brief Initialize an MP4-compatible video encoder following startup preferences.
 * @param format MP4 muxer format used to validate compatibility.
 * @param width Even output width.
 * @param height Even output height.
 * @param settings Encoder selection and video format.
 * @return Open encoder owning its optional hardware device and surface pool.
 */
XOS::Detail::FfmpegPtr<AVCodecContext, avcodec_free_context> OpenVideoEncoder(
    const AVOutputFormat&      format,
    int                        width,
    int                        height,
    const CompositionSettings& settings);

/**
 * @brief Get the CPU pixel format used for conversion before encoding or upload.
 * @param encoder Open encoder including optional hardware frames configuration.
 * @return NV12 or YUV420P.
 */
AVPixelFormat UploadFormat(const AVCodecContext& encoder) noexcept;

}  // namespace XOS::AV::Detail

#endif
