/**
 * @file video-playback-status.h
 * @brief Defines the observable transport state of a VideoView.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_PLAYBACK_STATUS_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_VIDEO_PLAYBACK_STATUS_H

#include <components/av/error.h>
#include <components/av/video/video-info.h>

namespace XOS::UI {

/**
 * @brief Allowed routes from the decoder to the final drawing device.
 */
enum class VideoPresentationPolicy {
    AUTO,    ///< Prefer GPU sharing and allow compatible fallbacks.
    GPU,     ///< Hardware decode and GPU presentation, including GPU-only interop copies.
    DIRECT,  ///< Sample decoder storage directly without an intermediate picture.
};

/**
 * @brief UI-thread snapshot of the source and transport.
 */
struct VideoPlaybackStatus {
    /**
     * @brief Loading, playback, and failure states presented by a video view.
     */
    enum class State {
        EMPTY,      ///< No source opened.
        LOADING,    ///< Input probing or initial decode is in progress.
        PAUSED,     ///< A source is prepared and transport is paused.
        PLAYING,    ///< Video transport is advancing.
        BUFFERING,  ///< Playback is waiting for correlated audio or input.
        SCRUBBING,  ///< Previewing requested positions with audio suspended.
        ENDED,      ///< The transport reached the end of the source.
        FAILED,     ///< An open, decode, control, or output operation failed.
    };

    /** @brief Actual path used to draw the current frame, independent of the decoder. */
    enum class Presentation {
        NONE,            ///< No draw yet for this frame.
        RGBA,            ///< Packed CPU pixels, also used by the compatibility path.
        YUV_UPLOAD,      ///< GPU conversion from uploaded YUV planes.
        SHARED_TEXTURE,  ///< Direct sampling of an imported decoder surface.
        GPU_COPY,        ///< GPU-only interop copy without CPU staging.
    };

    State                        state_{State::EMPTY};  ///< Current observed state.
    AV::MediaTime                position_{};           ///< Last observed source timeline position.
    std::optional<AV::MediaTime> duration_;         ///< Known duration, if declared by the media.
    std::optional<AV::Error>     error_;            ///< Most recent failed operation, if any.
    Presentation presentation_{Presentation::NONE};  ///< Last draw of this picture.
    std::string                  hardware_device_;  ///< Active hardware decoder, when in use.
};

}  // namespace XOS::UI

#endif
