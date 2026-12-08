/**
 * @file mesh.h
 * @brief Scene node that draws shared geometry with per-node material settings.
 */

#ifndef NXR_SCENE_MESH_H
#define NXR_SCENE_MESH_H

#include "geometry.h"
#include "material/surface.h"
#include "morph-weights.h"
#include "object-3d.h"
#include "skin.h"

#include <optional>
#include <string_view>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Scene node that draws shared geometry with per-node material settings.
 */
class Mesh : public Object3D {
public:

    /**
     * @brief Create a mesh from a valid geometry. The default material draws it unlit in white.
     * @param geometry Shared triangle geometry.
     * @param material Surface material evaluated for this mesh.
     */
    explicit Mesh(std::shared_ptr<const Geometry> geometry, const MeshMaterial& material = {});

    /**
     * @brief Create a mesh by transferring a temporary material into the new node.
     */
    Mesh(std::shared_ptr<const Geometry> geometry, MeshMaterial&& material);

    /**
     * @brief Access the shared geometry for the lifetime of this mesh.
     */
    [[nodiscard]] const std::shared_ptr<const Geometry>& GetGeometry() const noexcept {
        return geometry_;
    }

    /**
     * @brief Return the target index for an authoring name, or an empty result.
     */
    [[nodiscard]] std::optional<std::size_t> GetMorphTargetIndex(
        std::string_view name) const noexcept;

    /**
     * @brief Change one target's relative weight for this mesh instance.
     */
    void SetMorphWeight(std::size_t target, float weight);

    /**
     * @brief Borrow the animatable state shared only by the primitives of this instance.
     */
    [[nodiscard]] const std::shared_ptr<MorphWeights>& GetMorphWeights() const noexcept {
        return morph_weights_;
    }

    /**
     * @brief Share weights with another primitive with the same target count.
     */
    void SetMorphWeights(const std::shared_ptr<MorphWeights>& weights);

    /**
     * @brief Assign a material or edit its color, texture and shading parameters between frames.
     */
    MeshMaterial material_;

    /**
     * @brief Assign materials by Geometry::AddGroup slot when this array is populated.
     * @details Missing or hidden slots draw nothing. Clear the vector to use material_ over the
     * ordinary draw range again. All groups use this mesh's pose and its existing vertex data.
     */
    std::vector<MeshMaterial> materials_;

    /**
     * @brief Joint binding for a geometry containing skin vertices.
     */
    std::shared_ptr<const Skin> skin_;

private:

    /**
     * @brief Immutable triangles shared with other instances.
     */
    std::shared_ptr<const Geometry> geometry_;

    /**
     * @brief Instance-local influences, absent for ordinary geometry.
     */
    std::shared_ptr<MorphWeights> morph_weights_;
};

}  // namespace XOS::Nerion
#endif
