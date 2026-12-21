/**
 * @file cubic.h
 * @brief Recognizes trimmed cubic profiles.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_CUBIC_H
#define TS_SOLID_SKETCH_CUBIC_H

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Tests a cubic restriction in either direction by all four blossom controls.
 * @param source Original sketch cubic.
 * @param piece Candidate restriction.
 * @return False for noncubic segments or an unconfirmed restriction.
 */
[[nodiscard]] bool CubicContains(const SketchSegment& source, const SketchSegment& piece) noexcept;

}

#endif
