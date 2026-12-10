/**
 * @file timeline.h
 * @brief Provides a prepared edit shared by the preview and encoder.
 */

#ifndef XOS_AV_VIDEO_TIMELINE_H
#define XOS_AV_VIDEO_TIMELINE_H

#include "audio-clip.h"
#include "composition-settings.h"
#include "timeline-audio.h"
#include "timeline-video.h"
#include "video-compositor.h"
#include "video-reader.h"

#include <list>

namespace XOS::AV::Detail {

/**
 * @brief Resolves clip ranges once and renders pictures and audio at arbitrary positions.
 */
class Timeline final {
public:

    /**
     * @brief Prepare a snapshot from file-backed sources.
     * @param video Input video clips in append and tie-break order.
     * @param audio Input audio layers in mix order.
     * @param settings Canvas, decoder and processing settings.
     */
    Timeline(
        std::span<const VideoClip> video,
        std::span<const AudioClip> audio,
        const CompositionSettings& settings);

    /**
     * @brief Get the chosen canvas width.
     * @return Even output width in pixels.
     */
    [[nodiscard]] int Width() const noexcept;

    /**
     * @brief Get the chosen canvas height.
     * @return Even output height in pixels.
     */
    [[nodiscard]] int Height() const noexcept;

    /**
     * @brief Inspect whether the edit contains a non-muted audio clip.
     * @return True when an audio stream is needed for export.
     */
    [[nodiscard]] bool HasAudio() const noexcept;

    /**
     * @brief Get the timeline end before frame rounding.
     * @return Exact end of the last video clip.
     */
    [[nodiscard]] MediaTime Duration() const noexcept;

    /**
     * @brief Get the number of frames in a constant-rate export.
     * @return Frame count rounded up to include the last part of the edit.
     */
    [[nodiscard]] std::int64_t FrameCount() const noexcept;

    /**
     * @brief Translate an in-range scrub position to an output frame index.
     * @param time Nonnegative output time.
     * @return Index of the frame covering that time.
     */
    [[nodiscard]] std::int64_t FrameIndex(MediaTime time) const noexcept;

    /**
     * @brief Render one frame as it appears on the final canvas.
     * @param index Output frame index in [0, FrameCount()).
     * @param stop Additional cancellation scoped to this picture.
     * @return Immutable rendered frame.
     */
    [[nodiscard]] VideoFramePtr RenderFrame(std::int64_t index, Common::StopToken stop = {});

    /**
     * @brief Fill the requested block with the shared 48 kHz stereo mix.
     * @param first Nonnegative first output sample frame.
     * @param stereo Writable complete interleaved stereo frames.
     */
    void RenderAudio(std::int64_t first, std::span<float> stereo);

private:

    /**
     * @brief Read a picture for one active layer through the bounded decoder cache.
     * @param clip Index into the prepared video clips.
     * @param at Output frame time.
     * @param stop Optional cancellation for this picture.
     * @return Shared decoded source picture, or null before its first timestamp.
     */
    [[nodiscard]] VideoFramePtr ReadLayer(std::size_t clip, MediaTime at, Common::StopToken stop);

    /**
     * @brief Add any portion of the embedded audio overlapping a video clip.
     * @param clip Prepared video placement and source trim.
     * @param info Selected video and audio metadata.
     */
    void AddEmbeddedAudio(const TimelineVideo& clip, const VideoInfo& info);

    /**
     * @brief Resolve independent audio file placement against the video timeline.
     * @param clip Audio source and placement.
     */
    void AddAudio(const AudioClip& clip);

    CompositionSettings        settings_;    ///< Immutable canvas and processing settings.
    MediaTime                  duration_{};  ///< Exact timeline end.
    int                        width_{};     ///< Resolved output width.
    int                        height_{};    ///< Resolved output height.
    std::vector<TimelineVideo> video_;       ///< Picture clips in original insertion order.
    std::vector<TimelineAudio> audio_;       ///< Independent and embedded audio clips.
    std::vector<std::size_t>   by_start_;    ///< Video indexes sorted by beginning.
    std::vector<MediaTime>     max_ends_;    ///< Running maximum of end times in start order.
    std::vector<std::size_t>   visible_;     ///< Scratch for visible indexes sorted by layer.
    using Reader = std::pair<std::size_t, std::unique_ptr<VideoReader>>;
    std::list<Reader>  video_readers_;   ///< Recently used decoders, newest first.
    VideoCompositor    compositor_;      ///< Shared picture renderer and scaling storage.
    std::vector<float> audio_scratch_;   ///< Reused decoder block.
    std::int64_t       last_index_{-1};  ///< Cached output frame index.
    VideoFramePtr      last_frame_;  ///< Most recent output frame for repeated preview requests.
};

}  // namespace XOS::AV::Detail

#endif
