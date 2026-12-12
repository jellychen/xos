/**
 * @file
 * @brief Exposes the independent FFF slicing entry point.
 */

#ifndef PRINTER_SLICER_PRINTER_SLICER_H
#define PRINTER_SLICER_PRINTER_SLICER_H

#include "pipeline.h"
#include "sliced-model.h"
#include "support-material.h"
#include "system-support.h"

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

/**
 * @brief Runs the pipeline once and retains a welded copy of the original geometry.
 * @param mesh Borrowed indexed or direct triangles in millimeters.
 * @param pipeline Optional configuration and interceptors.
 * @return Independently owned geometry and layer data, or a structured failure.
 */
[[nodiscard]] std::variant<SlicedModel, SliceError> SliceModel(
    const MeshView& mesh,
    const Pipeline& pipeline = {}) noexcept;

/**
 * @brief Retains original and sliced geometry from a contiguous triangle array.
 * @param triangles Borrowed faces in input coordinates.
 * @param pipeline Optional configuration and interceptors.
 * @return Independently owned model or a structured failure.
 */
[[nodiscard]] inline std::variant<SlicedModel, SliceError> SliceModel(
    std::span<const Triangle> triangles,
    const Pipeline&           pipeline = {}) noexcept {
    return SliceModel(MeshView{.faces_ = triangles}, pipeline);
}
}

#endif
