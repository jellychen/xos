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
    /**
     * @brief Share hardware pictures on GPU canvases. Software and raster remain supported.
     */
    AUTO,

    /**
     * @brief Hardware decode and GPU presentation, including GPU-only interop copies.
     */
    GPU,

    /**
     * @brief Sample decoder storage directly without an intermediate picture.
     */
    DIRECT,

    /**
     * @brief Explicitly allow hardware readback and CPU texture uploads on GPU canvases.
     */
    COMPATIBLE,
};

/**
 * @brief UI-thread snapshot of the source and transport.
 */
struct VideoPlaybackStatus {
    /**
     * @brief Loading, playback, and failure states presented by a video view.
     */
    enum class State {
        /**
         * @brief No source opened.
         */
        EMPTY,

        /**
         * @brief Input probing or initial decode is in progress.
         */
        LOADING,

        /**
         * @brief A source is prepared and transport is paused.
         */
        PAUSED,

        /**
         * @brief Video transport is advancing.
         */
        PLAYING,

        /**
         * @brief Playback is waiting for correlated audio or input.
         */
        BUFFERING,

        /**
         * @brief Previewing requested positions with audio suspended.
         */
        SCRUBBING,

        /**
         * @brief The transport reached the end of the source.
         */
        ENDED,

        /**
         * @brief An open, decode, control, or output operation failed.
         */
        FAILED,
    };

    /**
     * @brief Actual path used to draw the current frame, independent of the decoder.
     */
    enum class Presentation {
        /**
         * @brief No draw yet for this frame.
         */
        NONE,

        /**
         * @brief Packed CPU pixels, also used by the compatibility path.
         */
        RGBA,

        /**
         * @brief GPU conversion from uploaded YUV planes.
         */
        YUV_UPLOAD,

        /**
         * @brief Direct sampling of an imported decoder surface.
         */
        SHARED_TEXTURE,

        /**
         * @brief GPU-only interop copy without CPU staging.
         */
        GPU_COPY,
    };

    /**
     * @brief Current observed state.
     */
    State state_{State::EMPTY};

    /**
     * @brief Last observed source timeline position.
     */
    AV::MediaTime position_{};

    /**
     * @brief Known duration, if declared by the media.
     */
    std::optional<AV::MediaTime> duration_;

    /**
     * @brief Most recent failed operation, if any.
     */
    std::optional<AV::Error> error_;

    /**
     * @brief Last draw of this picture.
     */
    Presentation presentation_{Presentation::NONE};

    /**
     * @brief Active hardware decoder, when in use.
     */
    std::string hardware_device_;

    /**
     * @brief Timestamp of the selected picture, if present.
     */
    std::optional<AV::MediaTime> frame_time_;

    /**
     * @brief Latest outstanding seek or preview.
     */
    std::optional<AV::MediaTime> requested_position_;

    /**
     * @brief Number of automatic restarts of this source.
     */
    std::uint64_t loop_count_{};

    /**
     * @brief Configured gain, before muting.
     */
    float volume_{1};

    /**
     * @brief Whether playback is muted.
     */
    bool muted_{};

    /**
     * @brief Whether playback restarts at the end.
     */
    bool looping_{};

    /**
     * @brief Waiting for input, including during loading and seeking.
     */
    bool buffering_{};
};

}  // namespace XOS::UI

#endif
