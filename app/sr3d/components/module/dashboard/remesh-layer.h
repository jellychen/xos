/**
 * @file remesh-layer.h
 * @brief Compare immutable reconstruction layers in one camera without changing scene rows.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_REMESH_LAYER_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_REMESH_LAYER_H

#include "app/sr3d/model/remesh-preview.h"
#include "components/nerion/scene/clipping-plane.h"

#include <array>
#include <glm/mat4x4.hpp>
#include <memory>

namespace XOS::Nerion {
class Object3D;
class Mesh;
class Line;
class Group;
}

namespace XOS::Sr3d::Detail {

/**
 * @brief Temporarily cover one scene object's display with registered comparison geometry.
 */
class RemeshLayer final {
public:
    /**
     * @brief Create two surfaces with independently clipped polygon edges.
     * @param root Scene transform shared by the original and candidate.
     * @param residual Local shear not represented by the editable transform.
     * @param preview Worker-owned immutable buffers.
     */
    RemeshLayer(Nerion::Object3D& root, const glm::mat4& residual, const RemeshPreview& preview);

    /**
     * @brief Unmount the temporary branch and restore the authored node.
     */
    ~RemeshLayer();

    /**
     * @brief Change visible halves without rebuilding the GPU buffers.
     * @param mode Zero for original, one for comparison and two for result.
     * @param wire Whether to draw the true cage edges.
     */
    void Show(int mode, bool wire);

    /**
     * @brief Clip both the lit mesh and its wire in the same world half-space.
     * @param plane Half-space to the right of the divider.
     */
    void Split(Nerion::ClippingPlane plane);

private:
    /**
     * @brief Original display and its visibility before the comparison.
     */
    std::weak_ptr<Nerion::Object3D> source_;
    bool                            visible_ = true;
    /**
     * @brief Retain geometry nodes for constant-cost divider updates.
     */
    std::shared_ptr<Nerion::Group>                group_;
    std::array<std::shared_ptr<Nerion::Mesh>, 2> surfaces_;
    std::array<std::shared_ptr<Nerion::Line>, 2> edges_;
};

}

#endif
