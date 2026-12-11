/**
 * @file canvas-recorder.h
 * @brief Records ordinary Canvas calls for replay to memory, windows or another recorder.
 */

#ifndef XOS_PICASSO_CORE_CANVAS_RECORDER_H
#define XOS_PICASSO_CORE_CANVAS_RECORDER_H

#include "canvas.h"
#include "canvas-picture.h"

#include <array>
#include <tuple>

namespace XOS::Picasso {

/**
 * @brief Owns a recording canvas. A full pixel buffer is allocated only on explicit readback.
 * @details Use one writer at a time. Finish transfers the commands into a shareable picture.
 */
class CanvasRecorder {
public:

    /**
     * @brief Starts an empty recording with a local rectangular playback boundary.
     * @param width Logical width in pixels, from zero through 1048576.
     * @param height Logical height in pixels, from zero through 1048576.
     * @throws std::invalid_argument If either extent is outside the path domain.
     */
    CanvasRecorder(int width, int height);

    /**
     * @brief Releases all resources still owned by the recorder.
     */
    ~CanvasRecorder();

    /**
     * @brief Keeps the borrowed Canvas address and its recording owner stable.
     * @param other Recorder that cannot be copied.
     */
    CanvasRecorder(const CanvasRecorder& other) = delete;

    /**
     * @brief Prevents replacement of a live recording canvas.
     * @param other Recorder that cannot be assigned.
     * @return This recorder.
     */
    CanvasRecorder& operator=(const CanvasRecorder& other) = delete;

    /**
     * @brief Borrows the recording interface; its lifetime and ownership stay with the recorder.
     * @return Stable pointer for ordinary drawing calls, including after Finish. The caller
     * must leave ownership with the recorder and use the pointer only during its lifetime.
     */
    [[nodiscard]] Canvas* GetCanvas() noexcept {
        return &canvas_;
    }

    /**
     * @brief Plays the current command prefix, closing unfinished layers on the destination.
     * @param target Destination whose current transform and clip enclose playback.
     */
    void Replay(Canvas& target) const;

    /**
     * @brief Transfers the recorded commands and starts a fresh recording at the same extent.
     * @return Independent immutable picture safe to retain after destroying this recorder.
     */
    [[nodiscard]] CanvasPicture Finish();

private:

    friend class Canvas;
    friend class CanvasPicture;

    /**
     * @brief Captures one call and its current local transformation.
     * @param command Owned command operands.
     */
    void Add(Detail::RecordedCommand command);

    /**
     * @brief Appends integer coordinates to a run that shares paint and transform.
     * @param rect Left, top, width and height in user coordinates.
     * @param paint Paint evaluated separately for every rectangle, in order.
     */
    void AddRectangle(std::array<int, 4> rect, const Paint& paint);

    /**
     * @brief Rolls back an unfinished save scope after a drawing error.
     */
    void Discard() noexcept;

    /**
     * @brief Materializes root pixels for an explicit readback without completing open layers.
     * @return Preview borrowed until Finish or destruction, refreshed on the next readback.
     */
    [[nodiscard]] const Image& Preview() const;

    /**
     * @brief Replays commands within an isolated state, optionally composing incomplete layers.
     * @param commands Command prefix.
     * @param width Logical width.
     * @param height Logical height.
     * @param target Writable raster canvas.
     * @param finish Whether to composite layers still open at the end.
     */
    static void Play(
        const std::vector<Detail::RecordedCommand>& commands,
        int                                         width,
        int                                         height,
        Canvas&                                     target,
        bool                                        finish);

    /**
     * @brief Width of the local recording viewport.
     */
    int width_;

    /**
     * @brief Height of the local recording viewport.
     */
    int height_;

    /**
     * @brief Empty backing target used by the recording facade.
     */
    Image empty_{0, 0, 0};

    /**
     * @brief Stable Canvas returned to the caller.
     */
    Canvas canvas_;

    /**
     * @brief Sequential command storage with amortized growth.
     */
    std::vector<Detail::RecordedCommand> commands_;

    /**
     * @brief Command index, transform and explicit clip flag at each open save.
     */
    std::vector<std::tuple<std::size_t, Affine, bool>> saves_;

    /**
     * @brief Whether the recording currently reports a user clip.
     */
    bool clipped_ = false;

    /**
     * @brief Exact packed solid fill settings for the last consecutive rectangle run.
     */
    std::uint64_t rectangle_key_ = 0;

    /**
     * @brief Optional full raster for explicit pixel or PNG readback.
     */
    mutable std::unique_ptr<Image> preview_;

    /**
     * @brief Whether the preview contains the current command prefix.
     */
    mutable bool preview_valid_ = false;
};
}
#endif
