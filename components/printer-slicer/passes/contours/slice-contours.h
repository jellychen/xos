/**
 * @file
 * @brief Declares the plane intersection and contour reconstruction pass.
 */

#ifndef PRINTER_SLICER_CONTOURS_SLICE_CONTOURS_H
#define PRINTER_SLICER_CONTOURS_SLICE_CONTOURS_H

#include "../../layer.h"
#include "../../mesh/mesh-index.h"

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Reconstructs the section rings at one sample height.
 * @param mesh Indexed mesh in local coordinates.
 * @param stop Cooperative cancellation.
 * @param layer Destination layer with its sample elevation.
 * @return Failure or NONE. Rings are returned in the original XY coordinates.
 * @throws std::bad_alloc If loop storage cannot be allocated.
 */
[[nodiscard]] SliceError SliceContours(const MeshIndex& mesh, std::stop_token stop, Layer& layer);

}

#endif
