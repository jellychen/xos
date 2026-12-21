/**
 * @file view.h
 * @brief Common layout and filter state for a composited view.
 */

#ifndef NXR_RENDER_VIEW_VIEW_H
#define NXR_RENDER_VIEW_VIEW_H

#include "../core/rect.h"
#include "../postprocess/post-effect.h"
#include "view-filter.h"

#include <any>
#include <optional>
#include <cstddef>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace XOS::Nerion {

class ViewGroup;
class TransitionView;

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
     * @brief Transfer a detached View's layout and device backing identity.
     * @param other Detached View that can be reused or destroyed after the move.
     * @throws std::invalid_argument If the source has a parent.
     */
    View(View&& other);

    /**
     * @brief Replace a detached View by moving another detached instance.
     * @param other Source View whose layout and identity are transferred.
     * @return This View after the transfer.
     * @throws std::invalid_argument If either instance has a parent.
     */
    View& operator=(View&& other);

    /**
     * @brief Destroy the view via its concrete type.
     */
    virtual ~View() = default;

    /**
     * @brief Borrow the current composition parent, or null for a detached View.
     */
    [[nodiscard]] View* ParentNode() const noexcept {
        return parent_;
    }

    /**
     * @brief Check ownership ancestry, including the current View.
     * @param view A candidate node in a View hierarchy.
     * @return True when the candidate is this node or one of its descendants.
     */
    [[nodiscard]] bool Contains(const View& view) const noexcept;

    /**
     * @brief Detach this View from its current group, preserving any external handles.
     * @details Transition endpoints stay attached for the lifetime of the transition.
     */
    void Remove() noexcept;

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
     * @brief Drop this View's stack override and restore the Scene default when applicable.
     * @details Use SetPostEffects({}) for an explicit empty override on a SceneView.
     */
    void ClearPostEffectsOverride() noexcept {
        effects_.reset();
    }

    /**
     * @brief Borrow the View's effective effects until its configuration changes.
     * @return An empty span when there is no active stack.
     */
    [[nodiscard]] virtual std::span<const PostEffect> PostEffects() const noexcept {
        return post_effects_enabled_ && effects_ ? std::span<const PostEffect>{*effects_}
                                                 : std::span<const PostEffect>{};
    }

    /**
     * @brief Run this View's image stack before compositing. The authored stack is retained.
     * @details Child Views and layout filters have independent controls. For a SceneView,
     * the Scene's stack switch must also be enabled.
     */
    bool post_effects_enabled_{true};

    /**
     * @brief Whether the compositor emits this view and any descendants.
     */
    bool visible_{true};

    /**
     * @brief Optional application data. Starts empty and is ignored by the renderer.
     * @details Assign a copyable value and read it with std::any_cast<T>(&user_data_).
     */
    std::any user_data_{};

protected:

    /**
     * @brief Distinguish an explicit empty stack from the default inherited stack.
     */
    [[nodiscard]] bool HasPostEffectsOverride() const noexcept {
        return effects_.has_value();
    }

private:

    friend class Detail::Compositor;
    friend class ViewGroup;
    friend class TransitionView;

    /**
     * @brief Non-owning observer cleared whenever the parent releases this child.
     */
    View* parent_{};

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
