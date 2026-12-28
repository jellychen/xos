/**
 * @file pick-view.h
 * @brief Screen-space edit selection using the current off-axis camera and local mesh indices.
 */
#ifndef APP_SR3D_MODEL_PICK_VIEW_H
#define APP_SR3D_MODEL_PICK_VIEW_H

#include "pick-mesh.h"
#include <optional>

namespace XOS::Sr3d::Detail {

/** @brief Snapshot of the active instance and visible occluders for one gesture. */
class PickView final {
public:

    /** @brief Capture the viewport in logical pixels and a forward OpenGL clip matrix. */
    PickView(
        std::shared_ptr<PickMesh> mesh,
        glm::mat4                 world,
        glm::mat4                 clip,
        glm::vec2                 size,
        bool                      through);

    /** @brief Register another visible object without altering its cached local hierarchy. */
    void Block(std::shared_ptr<PickMesh> mesh, const glm::mat4& world);

    /** @brief Test a point on the active cage, including clipping at the near and far planes. */
    [[nodiscard]] bool Visible(glm::vec3 point) const;

    /** @brief Raycast the frontmost visible surface even when selection depth is unrestricted. */
    [[nodiscard]] std::optional<TS::OcclusionHit> SurfaceHit(glm::vec2 cursor) const;

    /** @brief Select the nearest click or all samples inside an ordered left/top/right/bottom box.
     */
    [[nodiscard]] PartIds Select(int domain, glm::vec2 cursor, std::optional<glm::vec4> box = {})
        const;

private:

    /** @brief Cast a single clipped ray and map the closest display triangle to its polygon. */
    [[nodiscard]] PartIds FaceAt(glm::vec2 cursor) const;

    std::shared_ptr<PickMesh>                                                       mesh_;
    glm::mat4                                                                       world_;
    glm::mat4                                                                       clip_;
    glm::mat4                                                                       local_clip_;
    glm::vec2                                                                       size_;
    bool                                                                            through_;
    std::vector<std::pair<std::shared_ptr<const TS::Occlusion>, TS::OcclusionView>> layers_;
};
}
#endif
