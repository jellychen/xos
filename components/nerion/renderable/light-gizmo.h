/**
 * @file light-gizmo.h
 * @brief Pair a native emitter with an independently composited editor guide.
 */
#ifndef NXR_RENDERABLE_LIGHT_GIZMO_H
#define NXR_RENDERABLE_LIGHT_GIZMO_H

#include "editor-guide.h"
#include "light-source.h"
#include "light-grip.h"
#include <array>
#include "../scene/camera/viewport.h"
#include <optional>
#include <glm/mat4x4.hpp>

namespace XOS::Nerion {
class Geometry;

/**
 * @brief Screen projection shared by symbol drawing, hit testing and property grips.
 */
struct LightLayout {
    /** @brief Icon anchor and projected beam direction in logical pixels. */
    glm::vec2 center_{};
    glm::vec2 direction_{0, 1};
    /** @brief Eye depth for selection, clipped to the near plane for a pinned icon. */
    float depth_ = 0;
    /** @brief End-on beams use a dot toward the eye and a cross away from it. */
    enum class Facing {
        SIDE,
        TOWARD,
        AWAY
    };
    Facing facing_ = Facing::SIDE;
    bool   pinned_ = false;
    /** @brief Test the same circular hit area used by direct lamp manipulation. */
    [[nodiscard]] bool Contains(Vec2 point) const noexcept;
    /** @brief Energy, four rim handles and the optional aiming reticle. */
    std::array<std::optional<LightGrip>, 6> grips_{};
};

/**
 * @brief Mount Emitter() under the world and the gizmo under its editor overlay.
 * @details Both roots use world coordinates. Replace the pair for an authored pose change.
 * Helper visibility, highlight and hit testing never change the physical light.
 */
class LightGizmo final : public EditorGuide {
public:

    /** @brief Selection radius of a symbol in logical points. */
    static constexpr float kSymbolRadius = 13.f;

    /**
     * @brief Prepare a light and its immutable guide geometry.
     * @param source Finite world-space lighting parameters.
     */
    explicit LightGizmo(const LightSource& source);

    /**
     * @brief Adjust emission and symbol color without replacing the emitter or its guide.
     * @param tint Scene-linear light color.
     * @param intensity Nonnegative native emitter strength.
     * @throws std::invalid_argument For nonfinite channels or invalid intensity.
     */
    void SetRadiance(Color tint, float intensity);

    /** @brief Return the emitter to attach to the lit scene, independent of helper lifetime. */
    [[nodiscard]] const std::shared_ptr<Object3D>& Emitter() const noexcept {
        return emitter_;
    }

    /**
     * @brief Project the emitter and any visible controls.
     * @param view Full logical viewport.
     * @return Visible symbol and controls without per-frame heap allocations.
     */
    [[nodiscard]] std::optional<LightLayout> Layout(const Detail::CameraViewport& view) const;

    /**
     * @brief Identify an editable control on this selected light.
     * @param view Current viewport.
     * @param point Logical coordinates measured from its upper-left corner.
     * @return Nearest visible handle, or no hit outside the helper.
     */
    [[nodiscard]] std::optional<LightGrip> PickGrip(const Detail::CameraViewport& view, Vec2 point)
        const;

    /**
     * @brief Pick any visible part of the spot rim or an area light edge.
     * @param view Projection used to draw this light.
     * @param point Logical viewport position.
     * @return Radial or side constraint, after higher-priority controls have declined.
     */
    [[nodiscard]] std::optional<LightGrip> PickBoundary(
        const Detail::CameraViewport& view,
        Vec2                          point) const;

    /**
     * @brief Query the same fixed-size symbol used for drawing.
     * @param view Current unscaled viewport.
     * @param point Logical pointer relative to the top left.
     * @return Eye depth for nearest-hit arbitration, or no hit.
     */
    [[nodiscard]] std::optional<float> Hit(const Detail::CameraViewport& view, Vec2 point) const;

    /**
     * @brief Draw a constant-pixel symbol and an optional world-space guide.
     * @param frame Current camera and packet destination.
     * @param opacity Inherited visibility.
     */
    void Record(const Detail::GuideFrame& frame, float opacity) const override;

    /**
     * @brief Bound the source and target together with the actual projected aperture.
     * @return World-space lower and upper corners for framing the selected light.
     */
    [[nodiscard]] std::array<glm::vec3, 2> WorldBounds() const noexcept;

    /** @brief Only the focused source displays the full aiming volume. */
    bool selected_ = false;
    /** @brief Optional world-aligned translation control to avoid when placing grips. */
    float translation_radius_ = 0;

private:

    /**
     * @brief World-space pose and extents used by both the guide and its constraints.
     */
    LightSource                     source_;
    std::shared_ptr<Object3D>       emitter_;
    std::shared_ptr<const Geometry> symbol_;
    std::shared_ptr<const Geometry> aim_;
    std::shared_ptr<const Geometry> guides_;
    /** @brief Unit guide placements avoid allocating GPU buffers during a drag. */
    glm::mat4 aperture_{1.f};
    glm::mat4 beam_{1.f};
    Color     tint_;
};

}
#endif
