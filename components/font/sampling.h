/**
 * @file sampling.h
 * @brief Samples font curves and resolves the nonzero fill on the clipping grid.
 */

#ifndef XOS_FONT_SAMPLING_H
#define XOS_FONT_SAMPLING_H

#include "extrusion.h"

#include <clipper2/clipper.core.h>

namespace XOS::Font::Detail {

/**
 * @brief Sample only curved commands and combine their oriented contours.
 * @param outline Absolute commands starting with MOVE.
 * @param options Sampling mode, threshold and per-command budget.
 * @param tolerance Automatic chord error in model units.
 * @param step Model units per integer grid coordinate.
 * @return Filled cycles, empty when no nonzero area remains.
 * @throws std::bad_alloc If sampling or clipping allocation fails.
 * @throws std::length_error If the path exceeds container capacity.
 */
[[nodiscard]] Clipper2Lib::Paths64
Flatten(std::span<const Curve> outline, const Extrusion& options, double tolerance, double step);

}

#endif
