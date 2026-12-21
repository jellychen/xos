/**
 * @file object-outlines.h
 * @brief Group selected scene draws and reuse one silhouette attachment for Sobel contours.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_OBJECT_OUTLINES_H
#define NXR_RENDER_POSTPROCESS_PASS_OBJECT_OUTLINES_H

#include "../../adapter/pass/draw-pass.h"
#include "../../scene/object-outline.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace XOS::Nerion::Detail {

struct Frame;
struct FrameTarget;

/**
 * @brief Record solid masks and composite their contours without sampling the beauty target.
 */
class ObjectOutlines final {
public:

    /**
     * @brief Collect only enabled rasterized packets and render the first style before beauty.
     * @param frame Current frame and its transient attachment pool.
     * @param scene Centered beauty projection and visible draw range.
     */
    ObjectOutlines(Frame& frame, const DrawPass& scene);

    /**
     * @brief Check whether visible primitives reserved a mask for this View.
     * @return True when the plan will generate a contour layer.
     */
    [[nodiscard]] bool HasSelection() const noexcept {
        return mask_.has_value();
    }

    /**
     * @brief Blend contours into a separate premultiplied layer after scene postprocessing.
     * @param frame Frame passed to the constructor.
     * @param previous Last retained layer, reusable when its extent and format match.
     * @return New layer index, or empty when no contour was selected.
     */
    [[nodiscard]] std::optional<unsigned> Render(Frame& frame, const FrameTarget* previous) const;

private:

    /**
     * @brief Contiguous solid-color packet range and shared contour settings.
     */
    struct Group {
        /**
         * @brief Appearance shared by the selected geometry in this range.
         */
        ObjectOutline style_;

        /**
         * @brief First mask packet and count in the frame's draw list.
         */
        std::size_t first_{};
        std::size_t count_{};
    };

    /**
     * @brief Render the group's prepared geometry into the reserved mask.
     * @param frame Current frame that owns the mask and its packets.
     * @param scene Original scene projection.
     * @param group One style and its contiguous mask draw range.
     */
    void AppendMask(Frame& frame, const DrawPass& scene, const Group& group) const;

    /**
     * @brief Nonempty styles in their original draw order.
     */
    std::vector<Group> groups_;

    /**
     * @brief One reserved mask slot, present only for a visible enabled outline.
     */
    std::optional<unsigned> mask_;

    /**
     * @brief Centered beauty projection used by subsequent style groups.
     */
    std::optional<DrawPass> scene_;
};

}  // namespace XOS::Nerion::Detail
#endif
