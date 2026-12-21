/**
 * @file transition-view.h
 * @brief Combine two independently rendered Views with a crossfade or a texture wipe.
 */

#ifndef NXR_RENDER_VIEW_TRANSITION_VIEW_H
#define NXR_RENDER_VIEW_TRANSITION_VIEW_H

#include "view.h"

#include <concepts>
#include <type_traits>

namespace XOS::Nerion {

class Texture;

/**
 * @brief Compose two owned Views into one layer before applying this View's effects and filters.
 */
class TransitionView final : public View {
public:

    /**
     * @brief Retain two detached Views at progress zero and one.
     * @param from Starting layer, such as a SceneView borrowing its scene and camera.
     * @param to Ending layer, sized independently inside the same transition bounds.
     * @throws std::invalid_argument If either View is empty.
     */
    TransitionView(std::shared_ptr<View> from, std::shared_ptr<View> to);

    /**
     * @brief Move a detached transition and update its endpoints' parent links.
     * @param other Detached transition with an installed pair of endpoints.
     */
    TransitionView(TransitionView&& other);

    /**
     * @brief Replace a detached transition by moving another detached transition.
     * @param other Source transition.
     * @return This transition after transferring its endpoints and settings.
     */
    TransitionView& operator=(TransitionView&& other);

    /**
     * @brief Detach the endpoints before releasing their ownership.
     */
    ~TransitionView() override;

    /**
     * @brief Move two concrete layers into the transition.
     * @param from View to show initially.
     * @param to View to reveal as progress reaches one.
     * @details Use TransitionView{SceneView{sceneA, cameraA}, SceneView{sceneB, cameraB}}.
     */
    template <class From, class To>
        requires std::derived_from<std::remove_cvref_t<From>, View> &&
                 std::derived_from<std::remove_cvref_t<To>, View>
    TransitionView(From&& from, To&& to)
        : TransitionView(
              std::make_shared<std::remove_cvref_t<From>>(std::forward<From>(from)),
              std::make_shared<std::remove_cvref_t<To>>(std::forward<To>(to))) {
    }

    /**
     * @brief Set the fraction of the transition already played.
     * @param progress Finite fraction from zero (From) to one (To).
     * @throws std::invalid_argument If progress is outside the permitted range.
     */
    void SetProgress(float progress);

    /**
     * @brief Return the current transition fraction.
     */
    [[nodiscard]] float Progress() const noexcept {
        return progress_;
    }

    /**
     * @brief Use the mask's red channel to control the wipe.
     * @param mask Texture sampled with its own filtering. Null selects a plain crossfade.
     * @param threshold Width of the transition band in [0, 1]. Zero uses a hard edge.
     * @throws std::invalid_argument If threshold is outside the permitted range.
     */
    void SetMask(std::shared_ptr<const Texture> mask, float threshold = 0.1f);

    /**
     * @brief Borrow the immutable mask retained by the transition.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>& Mask() const noexcept {
        return mask_;
    }

    /**
     * @brief Return the width of the soft mask band.
     */
    [[nodiscard]] float Threshold() const noexcept {
        return threshold_;
    }

    /**
     * @brief Borrow the starting layer for configuration or independent updates.
     */
    [[nodiscard]] View& From() noexcept {
        return *from_;
    }

    /**
     * @brief Inspect the starting layer.
     */
    [[nodiscard]] const View& From() const noexcept {
        return *from_;
    }

    /**
     * @brief Borrow the ending layer for configuration or independent updates.
     */
    [[nodiscard]] View& To() noexcept {
        return *to_;
    }

    /**
     * @brief Inspect the ending layer.
     */
    [[nodiscard]] const View& To() const noexcept {
        return *to_;
    }

private:

    /**
     * @brief Set both fixed endpoints' composition parent after attaching or detaching them.
     * @param parent Current owning transition, or null when releasing its endpoint handles.
     */
    void LinkEndpoints(View* parent) noexcept;

    /**
     * @brief Owned endpoints, drawn in independent color and depth attachments.
     */
    std::shared_ptr<View> from_, to_;

    /**
     * @brief Optional immutable red-channel wipe texture.
     */
    std::shared_ptr<const Texture> mask_;

    /**
     * @brief Amount revealed and soft band width, respectively, in [0, 1].
     */
    float progress_{}, threshold_{0.1f};
};

}  // namespace XOS::Nerion
#endif
