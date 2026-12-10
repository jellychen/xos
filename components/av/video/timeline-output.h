/**
 * @file timeline-output.h
 * @brief Encodes one video timeline and its mix to a staged MP4 file.
 */

#ifndef XOS_AV_VIDEO_TIMELINE_OUTPUT_H
#define XOS_AV_VIDEO_TIMELINE_OUTPUT_H

#include "composition-settings.h"
#include "video-frame.h"
#include "../audio/media-muxer.h"

#include <span>

extern "C" {
#include <libswscale/swscale.h>
}

namespace XOS::AV::Detail {

/**
 * @brief Owns video and optional stereo AAC encoders for an editing export.
 */
class TimelineOutput final {
public:

    /**
     * @brief Configure encoders and stage an MP4 container.
     * @param path Final destination.
     * @param width Even output width in pixels.
     * @param height Even output height in pixels.
     * @param hasAudio Whether the timeline contains audible input.
     * @param settings Output encoding properties.
     */
    TimelineOutput(
        const std::filesystem::path& path,
        int                          width,
        int                          height,
        bool                         hasAudio,
        const CompositionSettings&   settings);

    /**
     * @brief Encode one video picture at a constant-rate timestamp.
     * @param image Source pixels, or null for black.
     * @param index Output frame number.
     */
    void WriteVideo(const VideoFrame* image, std::int64_t index);

    /**
     * @brief Encode a block of the stereo mix.
     * @param samples Interleaved 48 kHz samples, up to AudioBlock() frames.
     * @param first Output sample frame index.
     */
    void WriteAudio(std::span<const float> samples, std::int64_t first);

    /**
     * @brief Get the encoder's preferred number of PCM frames per write.
     * @return Block length, or zero when no audio track was configured.
     */
    [[nodiscard]] int AudioBlock() const noexcept;

    /**
     * @brief Drain encoders and publish the finalized MP4.
     * @param control Progress and cancellation signal for publication.
     */
    void Finish(const ExportControl& control);

private:

    using Encoder = XOS::Detail::FfmpegPtr<AVCodecContext, avcodec_free_context>;
    using Frame   = XOS::Detail::FfmpegPtr<AVFrame, av_frame_free>;

    /**
     * @brief Configure the selected video encoder.
     * @param width Output pixel width.
     * @param height Output pixel height.
     * @param settings Frame rate, bitrate, and optional encoder override.
     */
    void OpenVideo(int width, int height, const CompositionSettings& settings);

    /**
     * @brief Configure a stereo AAC encoder at the shared mixer's sample rate.
     */
    void OpenAudio();

    /**
     * @brief Configure stream parameters from an open encoder.
     * @param encoder Configured encoder.
     * @return Stream borrowed from the muxer.
     */
    AVStream* AddStream(const AVCodecContext& encoder);

    /**
     * @brief Send a video or audio frame and drain its available packets.
     * @param encoder Encoder belonging to the stream.
     * @param stream Destination stream.
     * @param frame Source picture, audio block, or null to drain.
     */
    void Write(AVCodecContext& encoder, AVStream& stream, AVFrame* frame);

    XOS::Detail::MediaMuxer muxer_;                      ///< Staged destination.
    Encoder                 video_;                      ///< Video encoder.
    Encoder                 audio_;                      ///< Optional AAC encoder.
    AVStream*               video_track_{};              ///< Video stream owned by the muxer.
    AVStream*               audio_track_{};              ///< Audio stream owned by the muxer.
    Frame                   picture_{av_frame_alloc()};  ///< Reusable YUV image.
    Frame                   sound_{av_frame_alloc()};    ///< Reusable planar float stereo block.
    XOS::Detail::FfmpegPtr<AVPacket, av_packet_free> packet_{av_packet_alloc()};  ///< Encoded data.
    std::unique_ptr<SwsContext, decltype(&sws_freeContext)> scaler_{nullptr, sws_freeContext};
};

}  // namespace XOS::AV::Detail

#endif
