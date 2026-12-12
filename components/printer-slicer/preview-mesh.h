/**
 * @file
 * @brief Builds display geometry from an existing slice without rerunning the pipeline.
 */

#ifndef PRINTER_SLICER_PREVIEW_MESH_H
#define PRINTER_SLICER_PREVIEW_MESH_H

#include "layer.h"
#include "preview-layer-range.h"
#include "preview-options.h"
#include "slice-error.h"

#include <cstdint>
#include <span>
#include <variant>
#include <vector>

#include <glm/vec3.hpp>

namespace XOS::PrinterSlicer {

/**
 * @brief Stores a triangle list of filled section slabs with per-vertex face normals.
 */
struct PreviewMesh {
    /**
     * @brief Vertex positions in input XY and bed-relative Z, in millimeters.
     */
    std::vector<glm::dvec3> positions_;
    /**
     * @brief Outward unit normals in position order.
     */
    std::vector<glm::vec3> normals_;
    /**
     * @brief Triangle indices, counterclockwise as seen from the outside.
     */
    std::vector<std::uint32_t> indices_;
    /**
     * @brief Draw ranges in ascending layer order.
     */
    std::vector<PreviewLayerRange> layers_;
};

/**
 * @brief Contains the complete selected mesh or an error.
 */
using PreviewResult = std::variant<PreviewMesh, SliceError>;

/**
 * @brief Creates renderable sections with horizontal caps and walls around holes and islands.
 * @param layers Normalized layer contours from Slice, borrowed while tessellating.
 * @param options Optional layer window, triangle budget, and cancellation token.
 * @return A display mesh, or a structured error with no partially emitted mesh.
 * @details Each layer is an independent slab. Layer::paths_ supplies role-tagged extrusions.
 */
[[nodiscard]] PreviewResult BuildPreviewMesh(
    std::span<const Layer> layers,
    const PreviewOptions&  options = {}) noexcept;

/**
 * @brief Triangulates the rounded footprint of each support or interface extrusion segment.
 * @param layers Ordered, bed-relative deposition layers.
 * @param options Optional layer selection, triangle cap and cancellation.
 * @return Indexed stroke solids and layer ranges. Adjacent stroke solids may overlap at joints.
 */
[[nodiscard]] PreviewResult BuildSupportMesh(
    std::span<const Layer> layers,
    const PreviewOptions&  options = {}) noexcept;
}

#endif
