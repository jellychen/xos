/**
 * @file
 * @brief Exposes the independent FFF slicing entry point.
 */

#ifndef PRINTER_SLICER_PRINTER_SLICER_H
#define PRINTER_SLICER_PRINTER_SLICER_H

#include "pipeline.h"
#include "support-material.h"

#include <variant>
#include <vector>

namespace XOS::PrinterSlicer {

/**
 * @brief Contains all output layers or an error. Failed jobs publish no partial result.
 */
using SliceResult = std::variant<std::vector<Layer>, SliceError>;

/**
 * @brief Slices a closed triangle mesh into ordered cross-sections and extrusion paths.
 * @param mesh Indexed geometry borrowed until the call returns.
 * @param pipeline Settings and optional stage handlers, borrowed until the call returns.
 * @return Complete layer results on success, or a structured failure.
 */
[[nodiscard]] SliceResult Slice(const MeshView& mesh, const Pipeline& pipeline = {}) noexcept;

/**
 * @brief Slices a contiguous array of positioned triangles in millimeters.
 * @param triangles Closed mesh faces borrowed until the call returns.
 * @param pipeline Settings and optional stage handlers.
 * @return Complete layer results on success, or a structured failure.
 */
[[nodiscard]] SliceResult Slice(
    std::span<const Triangle> triangles,
    const Pipeline&           pipeline = {}) noexcept;

}

#endif
