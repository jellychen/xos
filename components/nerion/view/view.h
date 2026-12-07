/**
 * @file view.h
 * @brief Common layout and filter state for a composited view.
 */

#ifndef NXR_VIEW_VIEW_H
#define NXR_VIEW_VIEW_H

#include "../core/rect.h"
#include "../postprocess/post-effect.h"
#include "view-filter.h"

#include <optional>
#include <cstddef>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace XOS::Nerion {

namespace Detail {
class Compositor;
}

/**
 * @brief Common layout and filter state for a composited view.
 */
class View {
public:

    /**
     * @brief Create a visible view that fills its parent.
     */
    View() = default;

    /**
     * @brief Transfer layout and filter state into another instance.
     */
    View(View&&) noexcept = default;

    /**
     * @brief Replace layout and filter state by moving another instance.
     */
    View& operator=(View&&) noexcept = default;

    /**
     * @brief Destroy the view via its concrete type.
     */
    virtual ~View() = default;

    /**
     * @brief Set the rectangle in parent-local logical pixels. Child content is clipped to it.
     * @param bounds Parent-local rectangle in logical pixels.
     */
    void SetBounds(Rect bounds);

    /**
     * @brief Remove an explicit rectangle so this view inherits its parent's extent.
     */
    void FillParent() noexcept {
        bounds_.reset();
    }

    /**
     * @brief Return the explicit rectangle, or no value for fill-parent behavior.
     */
    [[nodiscard]] std::optional<Rect> Bounds() const noexcept {
        return bounds_;
    }

    /**
     * @brief Replace the effects applied to the view's completed image.
     * @param filters Effects used to process the completed subtree image.
     */
    void SetFilters(const std::vector<ViewFilter>& filters) {
        filters_ = filters;
    }

    /**
     * @brief Transfer effects from a temporary vector into this view.
     */
    void SetFilters(std::vector<ViewFilter>&& filters) {
        filters_ = std::move(filters);
    }

    /**
     * @brief Borrow the current effects until the next call to SetFilters().
     * @return Borrowed view of the effects in the supplied order.
     */
    [[nodiscard]] std::span<const ViewFilter> Filters() const noexcept {
        return filters_;
    }

    /**
     * @brief Replace this View's effect stack before it is composited into its parent.
     * @param effects Ordered image effects. Output conversion belongs to the final frame stack.
     */
    void SetPostEffects(const std::vector<PostEffect>& effects) {
        effects_ = effects;
    }

    /**
     * @brief Transfer a temporary effect stack into this View.
     */
    void SetPostEffects(std::vector<PostEffect>&& effects) {
        effects_ = std::move(effects);
    }

    /**
     * @brief Borrow the View's ordered post-process effects.
     */
    [[nodiscard]] virtual std::span<const PostEffect> PostEffects() const noexcept {
        return effects_ ? std::span<const PostEffect>{*effects_} : std::span<const PostEffect>{};
    }

    /**
     * @brief Whether the compositor emits this view and any descendants.
     */
    bool visible_{true};

protected:

    /**
     * @brief Distinguish an explicit empty stack from the default inherited stack.
     */
    [[nodiscard]] bool HasPostEffectsOverride() const noexcept {
        return effects_.has_value();
    }

private:

    friend class Detail::Compositor;

    /**
     * @brief Stable ownership key for this View's device-local backing image, even when moved.
     */
    mutable std::shared_ptr<const std::byte> backing_key_;

    /**
     * @brief Explicit extent, when supplied.
     */
    std::optional<Rect> bounds_;

    /**
     * @brief Effects applied before alpha blending into the parent.
     */
    std::vector<ViewFilter> filters_;

    /**
     * @brief Effects evaluated on the retained image before opacity and other blend filters.
     */
    std::optional<std::vector<PostEffect>> effects_;
};

}  // namespace XOS::Nerion
#endif
