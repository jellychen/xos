/**
 * @file pressure.h
 * @brief Tablet force response shared by sculpt strokes and on-screen guides.
 */
#ifndef TS_SCULPTER_STROKE_PRESSURE_H
#define TS_SCULPTER_STROKE_PRESSURE_H

#include "../brushes/preset.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Sculpter {

/**
 * @brief Map tablet force to a fraction of the base brush radius.
 * @param tool Active preset.
 * @param pressure Normalized input force. Missing values use full pressure.
 * @return Nonzero radius multiplier.
 */
[[nodiscard]] inline double RadiusScale(Tool tool, double pressure) noexcept {
    const double p = std::isfinite(pressure) ? std::clamp(pressure, .01, 1.) : 1.;
    switch (tool) {
    case Tool::CLAY:        return std::max(.2, p * p * p);
    case Tool::CLAY_STRIPS: return std::max(.3, p * std::sqrt(p));
    default:                return std::max(.05, p);
    }
}
}
#endif
