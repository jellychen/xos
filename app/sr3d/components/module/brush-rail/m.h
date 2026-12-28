/**
 * @file m.h
 * @brief Keep the active sculpt tool visible across toolbar changes.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BRUSH_RAIL_M_H
#define APP_SR3D_COMPONENTS_MODULE_BRUSH_RAIL_M_H

#include "app/sr3d/model/sculpt-catalog.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Blender 5.1 Essentials, Mesh Sculpt, All. Catalog path then asset name.
 * Keep command IDs, icons, localized names and per-tool settings stable.
 */
inline constexpr std::array kBrushOrder{
    // General/Add & Subtract
    11, 7, 8, 9, 18, 19, 6, 20, 10, 12,
    // General/Contrast
    1, 14, 13, 16, 2, 0, 15,
    // General/Transform
    26, 27, 28, 3, 29, 30, 31, 4, 32, 33, 21, 5, 34, 35, 36,
    // General/Utilities
    17, 24, 38, 37, 25,
    // Paint
    39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 22, 23,
    // Simulation
    50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62,
};

/** @brief Inverse permutation for scrolling and animation. */
inline constexpr auto kBrushSlots = []() consteval {
    static_assert(kBrushOrder.size() == kBrushes.size());
    std::array<int, kBrushes.size()> slots{};
    slots.fill(-1);
    for (size_t i = 0; i < kBrushOrder.size(); ++i) {
        slots.at(kBrushOrder[i]) = static_cast<int>(i);
    }
    return slots;
}();
static_assert(std::find(kBrushSlots.begin(), kBrushSlots.end(), -1) == kBrushSlots.end());

/**
 * @brief Resolve a stable command ID into a vertical rail offset.
 * @param id Document brush ID.
 * @return Zero-based slot, or -1 before initialization.
 */
[[nodiscard]] constexpr int BrushSlot(int id) noexcept {
    return id >= 0 && static_cast<size_t>(id) < kBrushSlots.size() ? kBrushSlots[id] : -1;
}

inline constexpr float kShelfHeight = 40;
inline constexpr float kBrushButton = 36;
inline constexpr float kBrushGap    = 4;
inline constexpr std::array kGroupStarts{10, 17, 32, 37, 50};

/**
 * @brief Share the exact rail geometry between the highlight, reveal and motion.
 * @param slot Display order, independent of the persisted tool ID.
 * @return Offset after the initial padding, including each divider and its gap.
 */
[[nodiscard]] constexpr float BrushTop(int slot) noexcept {
    const auto groups = std::upper_bound(kGroupStarts.begin(), kGroupStarts.end(), slot);
    return std::max(0, slot) * (kBrushButton + kBrushGap) +
           (groups - kGroupStarts.begin()) * (2 * kBrushGap);
}

/**
 * @brief Keep the current offset for visible tools and frame distant shortcut targets.
 * @param index Selected tool in display order.
 * @param offset Last scroll offset.
 * @param height Available rail height.
 * @return Requested offset, clamped to the content by the scroll view.
 */
[[nodiscard]] inline float RevealBrush(int index, float offset, float height) noexcept {
    const float top   = BrushTop(index);
    const float spare = std::max(0.f, height - kBrushButton - 2 * kBrushGap);
    const float next  = std::clamp(offset, std::max(0.f, top - spare), top);
    if (std::abs(next - offset) > kBrushButton + kBrushGap) {
        return std::max(0.f, top - std::floor(spare * .5f));
    }
    return next;
}

}

#endif
