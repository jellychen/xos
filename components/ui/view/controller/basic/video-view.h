/**
 * @file video-view.h
 * @brief Presents native audio/video playback in a reusable UI element.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_VIEW_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_VIEW_H

#include "video-playback-status.h"
#include "../../base/element.h"

#include <components/av/video/video-player.h>

#include <functional>

namespace XOS::UI {

/**
 * @brief A Skia video display with background decode and an independent audio clock.
 * @details Use on the UI thread. Sources start paused unless autoplay is enabled. Observe
 * playback with SetOnEvent, named UI events or Status().
 */
class VideoView final : public Element {
public:

    /** @brief UI-thread notifications. A preview is distinct from a committed seek. */
    enum class Event {
        LOADING,
        READY,
        PLAYING,
        PAUSED,
        BUFFERING,
        BUFFERED,
        BUFFER_FAILED,
        SEEKING,
        SEEKED,
        SCRUB_STARTED,
        SCRUBBED,
        LOOPED,
        ENDED,
        POSITION,
        FRAME,
        PRESENTATION_CHANGED,
        SETTINGS_CHANGED,
        DECODER_CHANGED,
        STOPPED,
        REPLAYED,
        ERROR,
        CLOSED
    };

    /** @brief The snapshot is valid throughout the callback, even if the view is reopened. */
    using EventCallback = std::function<void(Event, const VideoPlaybackStatus&)>;

    /**
     * @brief Observe playback on the UI thread, including future sources. Pass {} to unsubscribe.
     * @details Callbacks may close or replace the source. Throwing does not stop playback.
     */
    void SetOnEvent(EventCallback callback);

    /** @brief Construct an empty video viewport. */
    VideoView();

    /** @brief Cancel pending input work before releasing the viewport. */
    ~VideoView() override;

    /** @brief Open a source with the policy, volume and loop settings configured on the view. */
    void Open(AV::MediaSource source);

    /**
     * @brief Start loading any supported AV source in the background.
     * @details The AV observer runs on the worker. Closing or replacing the source suppresses
     * subsequent events. An in-flight callback may finish after Close returns.
     * The renderer negotiates surface output even when a worker observer is installed.
     * Prefer SetOnEvent for UI updates.
     * @param source Owned file, memory, or HTTP(S) source.
     * @param options Decoder and initial playback settings.
     */
    void Open(AV::MediaSource source, const AV::VideoPlayerOptions& options);

    /**
     * @brief Load a local video.
     * @param path Local file path.
     */
    void OpenFile(const std::filesystem::path& path);

    /**
     * @brief Adopt an encoded video buffer without copying its bytes.
     * @param bytes Owned encoded media.
     */
    void OpenMemory(std::vector<std::byte>&& bytes);

    /** @brief Share immutable encoded data across views without copying it. */
    void OpenMemory(const AV::MediaSource::SharedBytes& bytes);

    /**
     * @brief Copy borrowed encoded media once for asynchronous playback.
     * @param bytes Borrowed encoded video.
     */
    void OpenMemory(std::span<const std::byte> bytes);

    /**
     * @brief Load an HTTP(S) video with seekable byte-range requests.
     * @param url Absolute video URL.
     */
    void OpenUrl(std::string_view url);

    /** @brief Load an HTTP(S) video with a deadline for each request. */
    void OpenUrl(std::string_view url, std::chrono::milliseconds requestTimeout);

    /** @brief Cancel the source and clear the viewport. */
    void Close();

    /** @brief Play or resume the current source when it is ready. */
    void Play();

    /** @brief Pause the current source. */
    void Pause();

    /** @brief Pause and rewind the current source. */
    void Stop();

    /** @brief Restart playback at the start of the current source. */
    void Replay();

    /**
     * @brief Seek to the newest requested position.
     * @param time Nonnegative source time.
     * @return True if the request can be applied to the current source.
     */
    bool Seek(AV::MediaTime time);

    /** @brief Suspend audio and retain the play or pause intent for a drag. */
    void BeginScrub();

    /** @brief Preview the newest pending drag position without seeking audio. */
    bool ScrubTo(AV::MediaTime time);

    /** @brief Commit the final position and restore transport. */
    bool EndScrub(AV::MediaTime time);

    /**
     * @brief Change the linear volume.
     * @param gain Finite gain in [0, 4].
     * @return True if the gain is valid.
     */
    bool SetVolume(float gain);

    /**
     * @brief Mute or restore sound while keeping the audio clock.
     * @param muted True to mute.
     */
    void SetMuted(bool muted);

    /**
     * @brief Set whether the transport repeats at end of file.
     * @param loop True to repeat.
     */
    void SetLooping(bool loop);

    /**
     * @brief Select software, automatic or required hardware decoding for the next open.
     * @param policy AUTO prefers software on an explicit CPU window with default device and presentation.
     */
    void SetHardwareAcceleration(AV::Acceleration policy) noexcept;

    /** @brief Read the decoder policy for the next open. */
    [[nodiscard]] AV::Acceleration HardwareAcceleration() const noexcept;

    /**
     * @brief Select the presentation policy for the next source.
     * @param policy GPU and DIRECT fail with UNSUPPORTED instead of staging CPU pixels.
     */
    void SetPresentationPolicy(VideoPresentationPolicy policy) noexcept;

    /** @brief Return the policy sampled when source preparation starts. */
    [[nodiscard]] VideoPresentationPolicy PresentationPolicy() const noexcept;

    /**
     * @brief Set whether the next opened source starts playing immediately.
     * @param autoplay True to play a newly prepared source.
     */
    void SetAutoplay(bool autoplay);

    /**
     * @brief Fit the whole frame or crop to fill the viewport.
     * @param cover True to fill and center-crop.
     */
    void SetCover(bool cover);

    /**
     * @brief Query the last reported source and transport state.
     * @return Snapshot borrowed until the next UI-thread update.
     */
    [[nodiscard]] const VideoPlaybackStatus& Status() const noexcept;

    /**
     * @brief Consume ready background work without blocking.
     * @details Attached views call this on native frames. Detached or offscreen hosts may poll it.
     * @return True if the view still has loading or playback work.
     */
    bool PollPlayback();

    /**
     * @brief Apply source, decoder, playback or sizing XML attributes.
     * @details The hardware-acceleration value is sampled when source preparation starts.
     * @param name Attribute name.
     * @param value Attribute value.
     * @return True if the value was accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

private:

    class Impl;

    /** @brief Dispatch one transition and stop a batch when a callback replaces the source. */
    bool Notify(Event event, bool changed = false);

    /** @brief Coalesce pending positions and request immediate worker dispatch. */
    bool RequestPosition(AV::MediaTime time, Event completion);

    /** @brief Apply configured gain, mute and loop settings to the visible snapshot. */
    void SettingsChanged();

    /** @brief Wake the native frame loop after changing a control. */
    void Wake();

    /**
     * @brief Advance UI-side presentation without decoding on the UI thread.
     * @param time Native monotonic frame time.
     * @return Whether to redraw through the regular native frame cadence.
     */
    bool OnFrame(Window::Clock::time_point time) override;

    /**
     * @brief Paint the current video and its black letterbox area.
     * @param canvas Borrowed Skia canvas.
     * @param bounds Local viewport bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Provide the viewport's default size prior to explicit sizing by layout.
     * @return Logical video viewport size.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    std::unique_ptr<Impl> impl_;  ///< UI presentation and the active background session.
};

}  // namespace XOS::UI

#endif
