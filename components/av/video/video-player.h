/**
 * @file video-player.h
 * @brief Provides a local video player controlled by a host's render loop.
 */

#ifndef XOS_AV_VIDEO_PLAYER_H
#define XOS_AV_VIDEO_PLAYER_H

#include "video-reader.h"

#include <functional>

namespace XOS::AV {

/** @brief Current playback transport state. */
enum class VideoPlaybackState {
    PAUSED,     ///< The first frame is prepared or playback is paused.
    PLAYING,    ///< The transport is advancing.
    BUFFERING,  ///< Playback is waiting for the audio clock.
    ENDED,      ///< Playback reached the end of the source.
    SCRUBBING,  ///< Previewing positions with audio paused.
};

/** @brief One playback notification, delivered on the operation's calling thread. */
struct VideoPlaybackEvent {
    enum class Type {
        OPENING,  ///< A source probe is starting.
        READY,    ///< The source and first available frame are ready.
        UPDATED,  ///< State, position, or displayed frame changed.
        SEEKED,   ///< Exact positioning completed.
        ENDED,    ///< Transport reached the end without looping.
        LOOPED,   ///< Transport restarted at the beginning.
        ERROR,    ///< An operation returned a typed error.
        BUFFERING,      ///< A range miss or audio underrun requires more data.
        BUFFERED,       ///< The pending operation can continue.
        BUFFER_FAILED,  ///< The data request failed after any retries. Followed by ERROR.
    };

    Type                     type_;        ///< Reason for the event.
    VideoPlaybackState       state_{};     ///< Transport state after the operation.
    MediaTime                position_{};  ///< Transport position.
    std::optional<MediaTime> duration_;    ///< Duration when available.
    const VideoFrame*        frame_{};     ///< Borrowed display frame during the callback.
    const Error*             error_{};     ///< Borrowed typed error during the callback.
};

/**
 * @brief Observe playback on the operation thread.
 * @details Native async opens notify from their worker. Stub opens complete inline.
 * Inspect state or enqueue work from the callback. Do not mutate the player from inside
 * the callback. Exceptions from observers are isolated from playback.
 */
using VideoPlaybackCallback = std::function<void(const VideoPlaybackEvent&)>;

/**
 * @brief Initial playback options applied before opening the audio device.
 */
struct VideoPlayerOptions {
    VideoDecodeOptions    decode_;       ///< Track selection and video acceleration.
    bool                  sound_{true};  ///< Play embedded audio through the default device.
    bool                  loop_{};       ///< Restart at time zero after the video ends.
    float                 volume_{1};    ///< Linear gain in [0, 4].
    VideoPlaybackCallback on_event_;  ///< Optional listener, including during source preparation.
};

/**
 * @brief Video playback with synchronized audio and an explicit render-loop update.
 * @details Manage the player on one control thread. Update() may decode from disk.
 */
class VideoPlayer final {
public:

    /**
     * @brief Change the representation of newly decoded pictures without seeking.
     * @param output Preferred storage. Previously delivered images remain valid.
     */
    void SetFrameOutput(FrameOutput output) noexcept;

    /** @brief Re-export the current picture for a new device without touching playback or audio. */
    [[nodiscard]] Result<VideoFramePtr> RefreshFrame();

    using State = VideoPlaybackState;  ///< Transport state reported by playback and callbacks.

    /**
     * @brief Open a local video and prepare the first preview frame.
     * @param path Local video file.
     * @param options Initial transport and audio settings.
     * @return A paused player or an error.
     */
    static Result<std::unique_ptr<VideoPlayer>> Open(
        const std::filesystem::path& path,
        const VideoPlayerOptions&    options = {});

#if XOS_AV_HAS_ASYNC
    /**
     * @brief Open a paused player on a background worker.
     * @param path Local file owned by the task.
     * @param options Initial settings copied into the task.
     * @return Future with the same result as Open().
     */
    static std::future<Result<std::unique_ptr<VideoPlayer>>> OpenAsync(
        std::filesystem::path path,
        VideoPlayerOptions    options = {});
#endif

    /**
     * @brief Prepare a paused player backed by a file, memory buffer or HTTP(S) source.
     * @param source Source to retain for both audio and video.
     * @param options Decoder and initial playback settings.
     * @return Paused player or typed initialization failure.
     */
    static Result<std::unique_ptr<VideoPlayer>> OpenSource(
        const MediaSource&        source,
        const VideoPlayerOptions& options = {});

#if XOS_AV_HAS_ASYNC
    /**
     * @brief Prepare any supported source on a background worker.
     * @param source Source owned by the task.
     * @param options Decoder and initial playback settings.
     * @return Future with the same result as OpenSource().
     */
    static std::future<Result<std::unique_ptr<VideoPlayer>>> OpenSourceAsync(
        MediaSource        source,
        VideoPlayerOptions options = {});
#endif

    /**
     * @brief Stop playback and close the audio device.
     */
    ~VideoPlayer();

    /**
     * @brief Start or resume playback, opening the audio device only when needed.
     * @return Success or the startup error. Start again after ENDED to replay.
     */
    Result<> Play();

    /**
     * @brief Pause at the current playback position.
     * @return Success or an error encountered while sampling the current position.
     */
    Result<> Pause();

    /**
     * @brief Pause and move to the beginning of the source.
     * @return Success or a repositioning error.
     */
    Result<> Stop();

    /**
     * @brief Reposition playback or scrub a paused preview.
     * @param time Requested nonnegative position, clamped to a known video end.
     * @return Success or a seek error.
     */
    Result<> Seek(MediaTime time);

    /** @brief Seek relative to the current cursor, clamped at the start and known end. */
    Result<> SeekBy(MediaTime delta);

    /** @brief Restart playback from the beginning. */
    Result<> Replay();

    /** @brief Pause and advance by one decoded frame. Returns false at the last frame. */
    Result<bool> StepForward();

    /** @brief Pause audio once and enter a scrub session. Repeating is safe. */
    Result<> BeginScrub();

    /** @brief Decode the frame covering a drag position. Begins scrubbing if needed. */
#if XOS_AV_HAS_ASYNC
    Result<VideoFramePtr> ScrubTo(MediaTime time, Common::StopToken stop = {});
#else
    Result<VideoFramePtr> ScrubTo(MediaTime time);
#endif

    /** @brief Seek precisely and restore the pre-drag play or pause intent. */
    Result<> EndScrub(MediaTime time);

    /** @brief Replace the callback on the control thread. Pass an empty callback to disconnect. */
    void SetOnEvent(VideoPlaybackCallback callback);

    /** @brief Retain the displayed frame without advancing playback or copying pixels. */
    [[nodiscard]] VideoFramePtr CurrentFrame() const noexcept;

    /**
     * @brief Change the audio volume and preserve it across seek and replay.
     * @param gain Linear gain from 0 through 4.
     * @return Success or an error for an invalid gain.
     */
    Result<> SetVolume(float gain);

    /**
     * @brief Mute or restore the configured volume without stopping the audio clock.
     * @param muted True for silent playback.
     */
    void SetMuted(bool muted);

    /**
     * @brief Turn looping on or off.
     * @param loop True to restart after the video ends.
     */
    void SetLooping(bool loop) noexcept;

    /**
     * @brief Advance the transport and get the current image for rendering.
     * @return Shared image, null before the first picture, or a playback error.
     */
    Result<VideoFramePtr> Update();

    /**
     * @brief Inspect the current transport state.
     * @return State observed at the most recent control call or update.
     */
    [[nodiscard]] State GetState() const noexcept;

    /**
     * @brief Inspect the current playback cursor.
     * @return Time observed at the most recent control call or update.
     */
    [[nodiscard]] MediaTime Position() const noexcept;

    /** @brief Return automatic loop restarts, independent of manual seeks and replays. */
    [[nodiscard]] std::uint64_t LoopCount() const noexcept;

    /**
     * @brief Inspect the opened video.
     * @return Metadata valid for the lifetime of the player.
     */
    [[nodiscard]] const VideoInfo& Info() const noexcept;

private:

    class Impl;

    /**
     * @brief Adopt an initialized playback session.
     * @param impl Session that owns the reader and device.
     */
    explicit VideoPlayer(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> impl_;  ///< Video cursor and lazily opened audio output.
};

}  // namespace XOS::AV

#endif
