/**
 * @file falloff.h
 * @brief Shared normalized tip response before pressure, masks and symmetry.
 */
#ifndef TS_SCULPTER_STROKE_FALLOFF_H
#define TS_SCULPTER_STROKE_FALLOFF_H
#include "../brushes/preset.h"
#include <algorithm>
#include <cmath>

namespace XOS::TS::Sculpter {

[[nodiscard]] inline double TipWeight(Tool tool, double distance, double falloff) noexcept {
    if (!(distance < 1.0)) {
        return 0.0;
    }

    /*
     * Hard paint keeps a constant core. Sharp relief uses a narrow quartic falloff.
     */
    if (falloff != 1.0) {
        distance = 1.0 - std::pow(1.0 - distance, falloff);
    }
    switch (tool) {
    case Tool::SHARPEN:
    case Tool::SMEAR:               return std::sqrt(1. - distance * distance);
    case Tool::AIRBRUSH:            return (1. - distance) * (1. - distance);
    case Tool::PAINT_HARD:
    case Tool::PAINT_HARD_PRESSURE:
    case Tool::BLEND_HARD:          distance = std::max(0.0, (distance - 0.8) * 5.0); break;
    case Tool::PAINT_BLEND:         distance = std::max(0., (distance - .4) / .6); break;
    case Tool::CLAY:                distance = std::max(0.0, (distance - .65) / .35); break;
    case Tool::TRIM:                distance = std::max(0.0, (distance - .6) / .4); break;
    case Tool::CLAY_THUMB:
    case Tool::PLATEAU:
    case Tool::MASK:                distance = std::max(0.0, (distance - 0.5) * 2.0); break;
    case Tool::LAYER:               distance = std::max(0.0, (distance - 0.35) / 0.65); break;
    case Tool::DRAW_SHARP:
    case Tool::CREASE_SHARP:        return std::pow(1.0 - distance, 4);
    default:                        break;
    }
    const double t = 1.0 - distance;
    return t * t * (3.0 - 2.0 * t);
}

}
#endif
