/**
 * @file m.h
 * @brief Convert canvas motion into bounded brush parameters.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BRUSH_ADJUST_M_H
#define APP_SR3D_COMPONENTS_MODULE_BRUSH_ADJUST_M_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace XOS::Sr3d::Detail {

/**
 * @brief Get the number of parameter units per logical pixel.
 * @param strength Select percent or radius.
 * @return Normal drag sensitivity.
 */
[[nodiscard]] inline constexpr float BrushSensitivity(bool strength) noexcept {
    return strength ? .35f : .5f;
}

/**
 * @brief Saturate travel at the limits so reversing a drag responds immediately.
 * @param initial Parameter value at gesture start.
 * @param distance Previous accumulated travel in logical pixels.
 * @param dx Current pointer delta.
 * @param strength Select percent or radius.
 * @param fine Reduce the current delta only, keeping earlier motion unchanged.
 * @return New bounded travel in logical pixels.
 */
[[nodiscard]] inline float
BrushTravel(int initial, float distance, float dx, bool strength, bool fine) noexcept {
    if (!std::isfinite(dx)) {
        return distance;
    }
    const float scale = BrushSensitivity(strength);
    return std::clamp(
        distance + dx * (fine ? .1f : 1.f),
        ((strength ? 0.f : 1.f) - initial) / scale,
        ((strength ? 100.f : 180.f) - initial) / scale);
}

/**
 * @brief Always evaluate from the press point so reversing a drag is lossless.
 * @param initial Value captured when the shortcut began.
 * @param dx Horizontal motion in logical pixels.
 * @param strength Select percentage instead of pixel radius.
 * @return Bounded value for both the overlay and the header slider.
 */
[[nodiscard]] inline int AdjustedBrushValue(int initial, float dx, bool strength) noexcept {
    if (!std::isfinite(dx)) {
        return initial;
    }
    const float delta = std::round(dx * BrushSensitivity(strength));
    return static_cast<int>(
        std::clamp(initial + delta, strength ? 0.f : 1.f, strength ? 100.f : 180.f));
}

/**
 * @brief Keep keyboard edits and pointer travel in the same uncommitted gesture.
 */
class BrushAdjustment final {
public:

    /**
     * @brief Anchor a new drag segment at the value currently visible to the artist.
     * @param value Bounded parameter after keyboard input or gesture start.
     * @param x Logical pointer position when the value was set.
     */
    void Anchor(int value, float x) noexcept {
        base_     = value;
        origin_   = x;
        distance_ = 0;
        moved_    = false;
    }

    /**
     * @brief Ignore pen jitter after typing, then continue from the new value.
     * @param x Latest logical pointer position.
     * @param dx Motion since the previous event.
     * @param strength Select percent instead of pixels.
     * @param fine Apply reduced sensitivity to this sample only.
     * @return The displayed value, including the initial dead zone.
     */
    [[nodiscard]] int Move(float x, float dx, bool strength, bool fine) noexcept {
        if (!std::isfinite(x) || !std::isfinite(dx)) {
            return AdjustedBrushValue(base_, distance_, strength);
        }
        if (!moved_) {
            dx = x - origin_;
            if (std::abs(dx) < 3.f) {
                return base_;
            }
            moved_ = true;
        }
        distance_ = BrushTravel(base_, distance_, dx, strength, fine);
        return AdjustedBrushValue(base_, distance_, strength);
    }

    /**
     * @brief Distinguish a held drag from a tap followed by keyboard entry.
     * @return True once deliberate horizontal movement began.
     */
    [[nodiscard]] bool Moved() const noexcept {
        return moved_;
    }

    /**
     * @brief Decode native arrows without requiring a modifier used by smoothing.
     * @param symbol Platform key symbol.
     * @return Horizontal single units or vertical five-unit steps.
     */
    [[nodiscard]] static constexpr int Step(std::uint32_t symbol) noexcept {
        switch (symbol) {
        case 0xff51:
        case 0xf702: return -1;
        case 0xff53:
        case 0xf703: return 1;
        case 0xff52:
        case 0xf700: return 5;
        case 0xff54:
        case 0xf701: return -5;
        default:     return 0;
        }
    }

private:

    /**
     * @brief Keyboard baseline, horizontal origin, integrated motion and release latch.
     */
    int   base_     = 0;
    float origin_   = 0;
    float distance_ = 0;
    bool  moved_    = false;
};
}

#endif
