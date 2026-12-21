/**
 * @file volume.h
 * @brief Scalar field rendered by tracing camera rays in the node's local space.
 */
#ifndef NXR_RENDER_RENDERABLE_VOLUME_H
#define NXR_RENDER_RENDERABLE_VOLUME_H

#include "../core/color.h"
#include "../core/matrix.h"
#include "../core/pixel-size.h"
#include "../scene/object-3d.h"

#include <glm/vec3.hpp>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace XOS::Nerion {

class Geometry;

namespace Detail {
struct VolumeDraw;
}  // namespace Detail

/**
 * @brief Construct with a grid size and X-fastest scalar samples, then add to a Scene.
 * @details One shared grid can have many independently transformed placements. Each
 * camera renders the nearest occupied position with the ordinary scene depth test.
 */
class Volume final : public Object3D {
public:

    /**
     * @brief Isosurface gradient, occupied coordinates, lit transfer function or peak intensity.
     */
    enum class Mode {
        GRADIENT,
        POSITION,
        ISOSURFACE,
        MAXIMUM
    };

    /**
     * @brief Copy finite scalar samples. The default proxy spans [-0.5,0.5] on each axis.
     */
    Volume(glm::ivec3 size, std::span<const float> values);

    /**
     * @brief Set the density cutoff, interpolation mode and interval count.
     * @details Zero intervals selects approximately one step per voxel.
     */
    void SetSampling(
        Mode     mode,
        float    threshold,
        unsigned steps  = 0,
        bool     linear = true,
        bool     refine = true);

    /**
     * @brief Set local bounds and normalized sample offset, e.g. for voxel-centered grids.
     */
    void SetBounds(glm::vec3 minimum, glm::vec3 maximum, glm::vec3 offset = {});

    /**
     * @brief Map [low, high] to a linear RGB ramp. An empty ramp selects grayscale.
     * @details Up to 1048576 colors. Mipmaps filter rapid changes across adjacent pixels.
     */
    void
    SetColorMap(std::span<const Color> colors, float low = 0, float high = 1, bool mipmaps = false);

    /**
     * @brief Replace local-to-node matrices. An empty span restores one identity placement.
     */
    void SetInstances(std::span<const glm::mat4> instances);

    /**
     * @brief Project into a physical viewport. Returns null when no sample is visible.
     */
    [[nodiscard]] std::shared_ptr<const Geometry> Project(const glm::mat4& clip, PixelSize size)
        const;

private:

    /**
     * @brief Clamp and filter a normalized lookup within one grid.
     */
    [[nodiscard]] float Sample(glm::vec3 uv) const noexcept;

    /**
     * @brief Find the first visible surface or maximum along a clipped segment.
     */
    [[nodiscard]] bool
    Trace(glm::vec3 start, glm::vec3 end, glm::vec3& hit, Color& color, glm::vec3& transfer) const;

    /**
     * @brief Grid dimensions and immutable X-fastest samples shared across placements.
     */
    glm::ivec3                                size_;
    std::shared_ptr<const std::vector<float>> values_;

    /**
     * @brief The device packet snapshots mutable controls while holding the projection lock.
     */
    friend struct Detail::VolumeDraw;
    mutable std::shared_ptr<const Detail::VolumeDraw> packet_;

    /**
     * @brief Conservative maxima per four-voxel brick including the interpolation halo.
     */
    mutable glm::ivec3         bricks_{};
    mutable std::vector<float> maxima_;

    /**
     * @brief Construct the immutable grid accelerator under the projection lock.
     */
    void BuildMaxima() const;

    /**
     * @brief Local support and optional shift of the voxel centers.
     */
    glm::vec3 minimum_{-0.5f}, maximum_{0.5f}, offset_{};

    /**
     * @brief Classification, sampling and transfer controls.
     */
    Mode     mode_{Mode::GRADIENT};
    float    threshold_{0.5f}, low_{}, high_{1};
    unsigned steps_{};
    bool     linear_{true}, refine_{true};
    /**
     * @brief Optional transfer curve followed by successively filtered levels.
     */
    std::vector<std::vector<glm::vec3>> ramps_;

    /**
     * @brief Filter a transfer lookup using the footprint of a 2x2 pixel quad.
     */
    [[nodiscard]] Color Transfer(float t, float light, float footprint) const;

    /**
     * @brief Instance transforms, independent of the Object3D hierarchy.
     */
    std::vector<glm::mat4> instances_{glm::mat4{1}};

    /**
     * @brief Keep one projection only. Draw packets retain their own geometry references.
     */
    mutable std::mutex                      mutex_;
    mutable PixelSize                       raster_{};
    mutable glm::mat4                       clip_{1};
    mutable std::shared_ptr<const Geometry> cached_;
};

}  // namespace XOS::Nerion
#endif
