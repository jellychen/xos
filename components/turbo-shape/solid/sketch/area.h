/**
 * @file area.h
 * @brief Integrates signed areas in sketch coordinates.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_AREA_H
#define TS_SOLID_SKETCH_AREA_H

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Pairs signed sketch area with its absolute floating point error estimate.
 */
struct AreaEstimate {
    double value_, bound_;
};

/**
 * @brief Integrates all oriented segments and implicit closing chords.
 * @param loop Ordered boundary, positive for counterclockwise orientation.
 * @return Area with an absolute numerical error estimate, absent for invalid curves.
 */
[[nodiscard]] std::optional<AreaEstimate> LoopSignedArea(
    std::span<const SketchSegment> loop) noexcept;

}

#endif
