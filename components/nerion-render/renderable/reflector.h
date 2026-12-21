/**
 * @file reflector.h
 * @brief A projectively sampled planar mirror node.
 */

#ifndef NXR_RENDER_RENDERABLE_REFLECTOR_H
#define NXR_RENDER_RENDERABLE_REFLECTOR_H

#include "reflector-options.h"
#include "../scene/mesh.h"

namespace XOS::Nerion {

/**
 * @brief Draw planar mesh geometry as a one-sided mirror, facing local +Z.
 * @details Add it to a Scene as a mesh. Use Geometry::Plane and transform the node normally.
 */
class Reflector final : public Mesh {
public:

    /**
     * @brief Construct a mirror occupying the supplied planar triangle geometry.
     * @param geometry Geometry on the local XY plane with a front face toward +Z.
     * @param options Tint, capture scale, sample count and clipping settings.
     * @throws std::invalid_argument For nonplanar geometry or invalid capture settings.
     */
    explicit Reflector(
        std::shared_ptr<const Geometry> geometry,
        const ReflectorOptions&         options = {});

    /**
     * @brief Replace the mirror's capture controls between frames.
     * @param options Validated value to copy into the node.
     * @throws std::invalid_argument If any capture, tint or depth-fade control is out of range.
     */
    void SetOptions(const ReflectorOptions& options);

    /**
     * @brief Borrow the current capture settings.
     * @return Settings valid for the lifetime of this node.
     */
    [[nodiscard]] const ReflectorOptions& Options() const noexcept {
        return options_;
    }

private:

    /**
     * @brief Enforce the local XY plane required by a reflected camera.
     * @param geometry Proposed triangles with their current vertex bounds.
     */
    void ValidateGeometry(const Geometry& geometry) const override;

    /**
     * @brief Settings used when the compositor paints this node in a SceneView.
     */
    ReflectorOptions options_;
};

}  // namespace XOS::Nerion
#endif
