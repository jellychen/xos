/** @file piece.h
 * @brief Viewport correspondence to exact entities, independent of display density.
 */
#ifndef APP_SR3D_MODEL_SURFACE_PIECE_H
#define APP_SR3D_MODEL_SURFACE_PIECE_H
#include "sketch-plane.h"
#include <glm/vec3.hpp>

namespace XOS::Sr3d::Detail {
struct SurfacePiece {
    SurfaceKind                         kind_{};
    uint32_t                            first_{}, faces_{}, columns_{};
    std::vector<glm::vec3>              points_;
    std::vector<std::vector<glm::vec3>> edges_;
    std::vector<uint32_t>               triangle_faces_;
    // Real tangent joins stay available for measurement and other tools.
    std::vector<uint32_t>                   tangent_joins_;
    std::vector<double>                     areas_;
    std::vector<std::optional<SketchPlane>> planes_;
    double                                  volume_{};
    // Local coordinates, relative to the source document origin. Use the
    // same mass center as the kernel even for translated or asymmetric parts.
    glm::dvec3 center_{}, reach_{};

    [[nodiscard]] bool PickableEdge(size_t id) const {
        return id < edges_.size() && edges_[id].size() >= 2;
    }

    [[nodiscard]] glm::dvec3 CutCenter(int axis, double offset) const {
        auto result = center_;
        result[axis] += offset;
        return result;
    }
};
}
#endif
