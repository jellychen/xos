/**
 * @file render-tier.h
 * @brief Render intent is local to each editing window.
 */
#ifndef APP_SR3D_MODEL_RENDER_TIER_H
#define APP_SR3D_MODEL_RENDER_TIER_H

#include <array>

namespace XOS::Sr3d::Detail {

/** @brief Each quality shortcut changes sampling and bounce depth in a single edit. */
struct TracePreset {
    int samples_;
    int bounces_;
};

inline constexpr std::array<TracePreset, 3> kTracePresets{
    {{16, 4}, {64, 8}, {256, 12}}
};

/**
 * @brief Select interactive rasterization, high quality rasterization or GPU path tracing.
 */
enum class RenderTier {
    NORMAL,
    HIGH,
    TRACE
};
}
#endif
