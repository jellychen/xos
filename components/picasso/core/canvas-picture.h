/**
 * @file canvas-picture.h
 * @brief Immutable CPU drawing commands and the resources required for playback.
 */

#ifndef XOS_PICASSO_CORE_CANVAS_PICTURE_H
#define XOS_PICASSO_CORE_CANVAS_PICTURE_H

#include <memory>
#include <vector>

namespace XOS::Picasso {
class Canvas;

namespace Detail {
struct RecordedCommand;
}

/**
 * @brief Shares a finished recording independently of its recorder and original draw resources.
 */
class CanvasPicture {
public:

    /**
     * @brief Replays within the destination's transform and clip, restoring its state on exit.
     * @param target Writable canvas. Concurrent playback requires separate destinations.
     */
    void Replay(Canvas& target) const;

    /**
     * @brief Returns the retained drawing, clip and layer command count.
     * @return Stored command count, including a consecutive rectangle run as one command.
     */
    [[nodiscard]] std::size_t CommandCount() const noexcept;

private:

    friend class CanvasRecorder;

    /**
     * @brief Captures the logical extent and immutable command ownership.
     * @param width Recording width.
     * @param height Recording height.
     * @param commands Shared immutable commands.
     */
    CanvasPicture(
        int                                                         width,
        int                                                         height,
        std::shared_ptr<const std::vector<Detail::RecordedCommand>> commands) noexcept;

    /**
     * @brief Recording width in local pixels.
     */
    int width_;

    /**
     * @brief Recording height in local pixels.
     */
    int height_;

    /**
     * @brief Shared command list with exclusive or immutable operands.
     */
    std::shared_ptr<const std::vector<Detail::RecordedCommand>> commands_;
};
}
#endif
