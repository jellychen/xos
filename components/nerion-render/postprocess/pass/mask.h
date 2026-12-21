/**
 * @file mask.h
 * @brief Scope of a geometry mask in an ordered post-process stack.
 */

#ifndef NXR_RENDER_POSTPROCESS_PASS_MASK_H
#define NXR_RENDER_POSTPROCESS_PASS_MASK_H

#include "../../core/pixel-size.h"

#include <optional>

namespace XOS::Nerion::Detail {

struct Frame;
struct MaskGeometry;

/**
 * @brief Pin one reusable coverage image while it is active in a single stack.
 */
class PostMask final {
public:

    /**
     * @brief Prepare an initially unmasked stack.
     * @param pixelRatio Physical pixels per logical unit, used by mask lines and points.
     */
    explicit PostMask(float pixelRatio) noexcept : pixel_ratio_(pixelRatio) {
    }

    /**
     * @brief Rasterize this mask and update the previous selection in the stack.
     * @param frame Mutable submission containing the pool of transient attachments.
     * @param source Current color image, whose size determines the mask camera's aspect.
     * @param mask Live scene, camera and inverse flag.
     */
    void Set(Frame& frame, unsigned source, const MaskGeometry& mask);

    /**
     * @brief Return whether effects currently apply within a selected region.
     * @return True between a Mask and the next ClearMask or stack end.
     */
    [[nodiscard]] bool Active() const noexcept {
        return active_;
    }

    /**
     * @brief Select the effect result where enabled, keeping the old color elsewhere.
     * @param frame Current submission and scratch attachments.
     * @param source Color before the effect.
     * @param filtered Color after the effect.
     * @param finalTarget Optional presentation target, distinct from the two inputs.
     * @return Result attachment, or filtered for an inactive mask.
     */
    [[nodiscard]] unsigned Apply(
        Frame&                  frame,
        unsigned                source,
        unsigned                filtered,
        std::optional<unsigned> finalTarget = std::nullopt) const;

    /**
     * @brief Disable masking while keeping coverage available for masks with clear disabled.
     */
    void Disable() noexcept {
        active_ = false;
    }

    /**
     * @brief End the stack and release its image for sibling Views.
     * @param frame Submission that owns the attachment pool.
     */
    void Reset(Frame& frame) noexcept;

private:

    /**
     * @brief Physical pixel scale shared with the scene and any points or lines in the mask.
     */
    float pixel_ratio_;

    /**
     * @brief Coverage kept within this stack for the next effect or partial mask update.
     */
    std::optional<unsigned> coverage_;

    /**
     * @brief Invert the coverage test when applying the mask.
     */
    bool inverse_{};

    /**
     * @brief Whether to apply the stored coverage to effects.
     */
    bool active_{};
};

}  // namespace XOS::Nerion::Detail
#endif
