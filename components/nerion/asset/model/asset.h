/**
 * @file asset.h
 * @brief An imported scene with animation clips targeting its nodes.
 */

#ifndef NXR_ASSET_MODEL_ASSET_H
#define NXR_ASSET_MODEL_ASSET_H

#include "../../animation/clip.h"
#include "../../scene/camera/projection.h"
#include "../../scene/group.h"

#include <string_view>

namespace XOS::Nerion {

class Mesh;
class Points;
class Line;

/**
 * @brief Add the root to a Scene and play any of its clips with AnimationMixer.
 */
struct ModelAsset {
    /**
     * @brief Imported root that owns the mesh, joint and camera mount hierarchy.
     */
    std::shared_ptr<Group> scene_;

    /**
     * @brief Named clips in source order.
     */
    std::vector<std::shared_ptr<const AnimationClip>> animations_;

    /**
     * @brief glTF camera definitions in file order, followed by extra instances in node order.
     * @details Keep scene_ alive for camera mounts. Use a camera directly in SceneView.
     */
    std::vector<std::shared_ptr<Camera>> cameras_{};

    /**
     * @brief Returns all imported mesh primitives with morph targets, in traversal order.
     * @return Owned mesh handles for inspecting target names or editing influences by index.
     */
    [[nodiscard]] std::vector<std::shared_ptr<Mesh>> MorphMeshes() const;

    /**
     * @brief Find all imported point primitives with morph targets in scene traversal order.
     * @return Owned handles for reading weight state or changing an individual point cloud.
     */
    [[nodiscard]] std::vector<std::shared_ptr<Points>> MorphPoints() const;

    /**
     * @brief Find imported lines with morph influences in scene traversal order.
     * @return Owned handles for inspecting target names or editing a line instance.
     */
    [[nodiscard]] std::vector<std::shared_ptr<Line>> MorphLines() const;

    /**
     * @brief Applies an authored morph target name throughout this asset's instance hierarchy.
     * @param name Nonempty target name exported by the model.
     * @param weight Finite relative influence. Values outside [0, 1] extrapolate.
     * @return Number of matching primitives, including those sharing weights.
     */
    std::size_t SetMorphWeight(std::string_view name, float weight) const;
};

}  // namespace XOS::Nerion
#endif
