/**
 * @file composition-preview.h
 * @brief Exposes seekable previews of the same timeline used for export.
 */

#ifndef XOS_AV_VIDEO_COMPOSITION_PREVIEW_H
#define XOS_AV_VIDEO_COMPOSITION_PREVIEW_H

#include "../async.h"
#include "../error.h"
#include "video-frame.h"
#include "../audio/audio-format.h"

#include <memory>
#include <span>

namespace XOS::AV {

namespace Detail {
class Timeline;
}  // namespace Detail

/**
 * @brief Prepared snapshot for scrubbing pictures and reading the timeline audio.
 * @details FrameAt() and ReadAudio() may decode from disk. Picture requests are serialized
 * independently from audio reads. Processing callbacks may run on different threads and must
 * synchronize any shared state. Create a new preview after editing the composition.
 */
class CompositionPreview final {
public:

    /**
     * @brief Cancel asynchronous requests and release the prepared snapshot.
     * @details A processing callback already in progress may finish on its worker.
     */
    ~CompositionPreview();

    /**
     * @brief Query the exact end of the original edit after resolving source ranges.
     * @return Timeline duration before export frame-rate rounding.
     */
    [[nodiscard]] MediaTime Duration() const noexcept;

    /**
     * @brief Render the frame displayed at the given point on the output frame grid.
     * @param time Nonnegative time on the timeline.
     * @return Canvas image, a successful null at or after the end, or an error.
     */
    Result<VideoFramePtr> FrameAt(MediaTime time);

#if XOS_AV_HAS_ASYNC
    /**
     * @brief Request a preview frame without blocking the caller on decoding.
     * @param time Nonnegative time on the timeline.
     * @return Future containing the frame, a successful null at EOF, or a typed error.
     * @details A newer request cancels older outstanding asynchronous requests on this preview.
     * Keep the newest future to display the current scrub position. Dropping a future never waits.
     * Callback captures used for asynchronous rendering must remain valid until the callback exits.
     */
    std::future<Result<VideoFramePtr>> FrameAtAsync(MediaTime time);
#endif

    /**
     * @brief Cancel outstanding asynchronous picture requests without blocking on decode.
     * @details The preview remains open and can accept new requests immediately.
     */
    void CancelFrames() noexcept;

    /**
     * @brief Read mixed audio at a timeline position, with the same processing as export.
     * @param time Nonnegative time of the first requested sample.
     * @param stereo Destination for interleaved 48 kHz float stereo with whole frames.
     * @return Number of sample frames written. Gaps are silence and the tail after EOF is
     * untouched.
     */
    Result<std::size_t> ReadAudio(MediaTime time, std::span<float> stereo);

private:

    friend class Composition;

    /**
     * @brief Adopt a prepared snapshot.
     * @param timeline Owned edit, renderer and audio cursors.
     */
    explicit CompositionPreview(std::unique_ptr<Detail::Timeline> timeline);

    class State;
    std::shared_ptr<State> state_;  ///< Prepared edit retained by any scheduled scrub task.
};

}  // namespace XOS::AV

#endif
