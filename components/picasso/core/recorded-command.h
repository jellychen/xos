/**
 * @file recorded-command.h
 * @brief Value and immutable resource operands for in-process canvas playback.
 */

#ifndef XOS_PICASSO_CORE_RECORDED_COMMAND_H
#define XOS_PICASSO_CORE_RECORDED_COMMAND_H

#include "canvas.h"

#include <array>
#include <variant>

namespace XOS::Picasso {
class CanvasPicture;

namespace Detail {

/**
 * @brief Operations which can affect the pixels or clip of a replay destination.
 */
enum class RecordedOp {
    /**
     * @brief Paints a positioned vector outline.
     */
    PATH,

    /**
     * @brief Paints a continuous rectangle.
     */
    RECT,

    /**
     * @brief Paints an integer rectangle using the original fast path.
     */
    INTEGER_RECT,

    /**
     * @brief Paints the current clip.
     */
    PAINT,

    /**
     * @brief Composites captured image pixels.
     */
    IMAGE,

    /**
     * @brief Uses captured alpha as a paint mask.
     */
    MASK,

    /**
     * @brief Paints a region.
     */
    REGION,

    /**
     * @brief Replaces the recording surface.
     */
    CLEAR,

    /**
     * @brief Clears device-space damage.
     */
    CLEAR_REGION,

    /**
     * @brief Intersects the clip with vector geometry.
     */
    CLIP_PATH,

    /**
     * @brief Intersects the clip with device pixels.
     */
    CLIP_REGION,

    /**
     * @brief Restores the clip inherited from the playback destination.
     */
    RESET_CLIP,

    /**
     * @brief Saves drawing state.
     */
    SAVE,

    /**
     * @brief Starts a compositing layer.
     */
    LAYER,

    /**
     * @brief Restores state or composites a layer.
     */
    RESTORE,

    /**
     * @brief Replays an independently retained command list.
     */
    PICTURE,
};

/**
 * @brief Stores small geometry inline and shares immutable variable-sized draw resources.
 */
struct RecordedCommand {
    /**
     * @brief Values retained for the lifetime of the command list.
     */
    using Operand = std::variant<
        std::monostate,
        Rect,
        std::array<int, 4>,
        std::vector<std::array<int, 4>>,
        Region,
        std::shared_ptr<const Path>,
        std::shared_ptr<const Image>,
        std::shared_ptr<const CanvasPicture>>;

    /**
     * @brief Drawing or state operation.
     */
    RecordedOp op_;

    /**
     * @brief Owned geometry, source pixels or nested picture.
     */
    Operand operand_{};

    /**
     * @brief Value copy retaining immutable dash, pattern, gradient and effect resources.
     */
    Paint paint_{};

    /**
     * @brief Placement of an image, mask or path.
     */
    Point origin_{};

    /**
     * @brief Replacement color for a clear.
     */
    std::uint32_t color_ = 0;

    /**
     * @brief Absolute transform in the recording's local coordinates.
     */
    Affine matrix_{};
};

}
}
#endif
