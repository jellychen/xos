/**
 * @file progressive-light-map.h
 * @brief Accumulate static diffuse lighting in a non-overlapping texture atlas.
 */
#ifndef NXR_RENDER_SCENE_PROGRESSIVE_LIGHT_MAP_H
#define NXR_RENDER_SCENE_PROGRESSIVE_LIGHT_MAP_H

#include "directional-sample.h"
#include <memory>
#include <span>
#include <vector>

namespace XOS::Nerion {

class Geometry;
class Texture;

/**
 * @brief Add unwrapped meshes once, accumulate jittered lights, then publish a texture.
 * @details Geometry and transforms are frozen at Add. Rebuild after mesh edits.
 */
class ProgressiveLightMap {
public:

    /**
     * @brief Allocate a square atlas with up to 2048 texels per side.
     */
    explicit ProgressiveLightMap(unsigned side = 512);

    /**
     * @brief Rasterize receiver positions and retain world triangles for shadow tests.
     */
    void
    Add(const Geometry& geometry, const glm::mat4& world, bool cast = true, bool receive = true);

    /**
     * @brief Blend one lighting frame into the atlas. Use 1/N for an N-frame running mean.
     */
    void Accumulate(std::span<const DirectionalSample> lights, float weight);

    /**
     * @brief Export immutable linear RGBA16F for a Phong or Lambert light map.
     */
    [[nodiscard]] std::shared_ptr<const Texture> Snapshot() const;

private:

    /**
     * @brief Width and height of the UV atlas.
     */
    unsigned side_;

    /**
     * @brief Consecutive triples of caster vertices in world coordinates.
     */
    std::vector<glm::vec3> casters_;

    /**
     * @brief Per-texel world position and normal. Zero normals mark unused texels.
     */
    std::vector<glm::vec3> positions_, normals_;

    /**
     * @brief Accumulated RGB and reusable working storage for a lighting frame.
     */
    std::vector<glm::vec3> result_, frame_;

    /**
     * @brief A single reusable depth image shared by successive light samples.
     */
    std::vector<float> depth_;
};

}
#endif
