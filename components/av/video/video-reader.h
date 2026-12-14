/**
 * @file video-reader.h
 * @brief Provides sequential video decoding and timestamp-based frame access.
 */

#ifndef XOS_AV_VIDEO_READER_H
#define XOS_AV_VIDEO_READER_H

#include "../error.h"
#include "video-surface.h"
#include "media-source.h"
#include "video-decode-options.h"

#include <filesystem>
#include <memory>
#include <optional>

namespace XOS::AV {

namespace Detail {
class Timeline;
}  // namespace Detail

/**
 * @brief A local video input with frame-accurate scrubbing and bounded decoding.
 * @details Call methods on one thread at a time. Frames are immutable and shareable.
 */
class VideoReader final {
public:

    /**
     * @brief Change the representation of newly decoded pictures without seeking.
     * @param output Preferred storage. Previously delivered images remain valid.
     */
    void SetFrameOutput(FrameOutput output) noexcept;

    /** @brief Rebuild the selected picture in the current output format, without reading or seeking. */
    [[nodiscard]] Result<VideoFramePtr> RefreshFrame();

    /**
     * @brief Inspect a local video without opening the playback decoder or hardware device.
     * @param path Local file.
     * @param options Track selection and cancellation.
     * @return Selected track metadata or a typed input failure.
     */
    static Result<VideoInfo> Probe(
        const std::filesystem::path& path,
        const VideoDecodeOptions&    options = {});

    /**
     * @brief Probe a local video and initialize the selected decoder.
     * @param path Local file.
     * @param options Track, hardware policy and cancellation.
     * @return Owned reader or an error describing the failed stage.
     */
    static Result<std::unique_ptr<VideoReader>> Open(
        const std::filesystem::path& path,
        const VideoDecodeOptions&    options = {});

    /**
     * @brief Open a file, owned encoded memory or HTTP(S) video.
     * @param source Media input to retain during reading.
     * @param options Track, hardware policy and cancellation.
     * @return Owned reader or a typed failure.
     */
    static Result<std::unique_ptr<VideoReader>> OpenSource(
        const MediaSource&        source,
        const VideoDecodeOptions& options = {});

#if XOS_AV_HAS_ASYNC
    /**
     * @brief Open a reader off the caller's thread.
     * @param path File path owned by the background task.
     * @param options Track, hardware policy and cancellation copied into the task.
     * @return Future containing a reader or a typed error.
     */
    static std::future<Result<std::unique_ptr<VideoReader>>> OpenAsync(
        std::filesystem::path path,
        VideoDecodeOptions    options = {});
#endif

    /**
     * @brief Test hardware decoding for this source by reading the first frame.
     * @param path Local video file to probe.
     * @param options Track selection, device preference and cancellation.
     * @return Active hardware device name, an empty value when unavailable, or a media error.
     */
    static Result<std::optional<std::string>> ProbeHardware(
        const std::filesystem::path& path,
        const VideoDecodeOptions&    options = {});

    /**
     * @brief Release the demuxer and decoder while leaving returned frames valid.
     */
    ~VideoReader();

    /**
     * @brief Inspect the selected track.
     * @return Metadata valid as long as the reader.
     */
    [[nodiscard]] const VideoInfo& Info() const noexcept;

    /**
     * @brief Read the next frame in presentation order.
     * @return Owned image, a successful null at EOF, or a decode error.
     */
    Result<VideoFramePtr> Read();

    /**
     * @brief Read the picture covering a position on the source timeline.
     * @param time Nonnegative time relative to the beginning of the file.
     * @return Latest frame at or before time, null before the first frame, or an error.
     * @details Backward queries seek to a keyframe. The final frame is held after EOF.
     * The next Read() returns the frame following the selected one.
     */
    Result<VideoFramePtr> FrameAt(MediaTime time);

    /**
     * @brief Check whether the demuxer has decoded through its last video frame.
     * @return True when there are no future video frames.
     */
    [[nodiscard]] bool AtEnd() const noexcept;

private:

    friend class Detail::Timeline;
    friend class VideoPlayer;
    class Impl;

#if XOS_AV_HAS_ASYNC
    /** @brief Decode an exact preview for an interactive scrub. */
    Result<VideoFramePtr> ScrubFrameAt(MediaTime time, Common::StopToken stop);

    /**
     * @brief Initialize an input with additional cancellation for a timeline request.
     * @param path Local input file.
     * @param options Open-time decoder settings and lifetime cancellation.
     * @param operation Cancellation scoped to the current request.
     * @return Owned reader or typed error.
     */
    static Result<std::unique_ptr<VideoReader>> OpenWithCancellation(
        const std::filesystem::path& path,
        const VideoDecodeOptions&    options,
        Common::StopToken            operation);

    /**
     * @brief Fetch a frame with request-level cancellation in addition to lifetime cancellation.
     * @param time Nonnegative container-relative position.
     * @param operation Cancellation observed during demux reads and seeks.
     * @return Shared frame or a typed error.
     */
    Result<VideoFramePtr> FrameAtWithCancellation(MediaTime time, Common::StopToken operation);
#endif

    /**
     * @brief Attach an opened decoder.
     * @param impl Owned demuxing and decoding resources.
     */
    explicit VideoReader(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;  ///< Short frame queue, decoder, and selected track.
};

}  // namespace XOS::AV

#endif
