/**
 * @file normal-fans.h
 * @brief Cached triangle adjacency and angular weights for one evaluated mesh revision.
 */

#ifndef APP_SR3D_MODEL_NORMAL_FANS_H
#define APP_SR3D_MODEL_NORMAL_FANS_H

#include "surface-shading.h"
#include "components/nerion/core/vec3.h"

#include <array>
#include <cstdint>
#include <memory>
#include <stop_token>
#include <vector>

namespace XOS::Nerion {
class Geometry;
}

namespace XOS::Sr3d::Detail {
struct TileLayout;

/**
 * @brief Evaluate immutable render buffers on a single worker. Never modify a source geometry.
 * @details Opposite half-edges use the original vertex identities across sculpt tiles.
 *          A paired edge joins two corners only if the normals pass the requested threshold.
 */
class NormalFans final {
public:

    using Geometry = std::shared_ptr<const Nerion::Geometry>;
    using Pieces   = std::vector<Geometry>;

    /**
     * @brief Bind an immutable input batch, retaining no renderer nodes.
     * @param sources Original triangle buffers in traversal order.
     * @param layout Optional common vertex identities for tiled sculpt buffers.
     */
    explicit NormalFans(Pieces sources, std::shared_ptr<const TileLayout> layout = {});

    /**
     * @brief Reuse adjacency and return the previous buffers for equivalent thresholds.
     * @param angle Tenths of degrees from zero to 1800 inclusive, or -1 for flat.
     * @param stop Cancellation of a superseded surface.
     * @return Ordered render geometries, empty on cancellation.
     */
    [[nodiscard]] Pieces Evaluate(int angle, std::stop_token stop = {});

private:

    /** @brief Build the half-edge pairs and per-corner weights at most once. */
    bool Prepare(std::stop_token stop);
    /** @brief Emit one normal per connected smooth fan, preserving mesh boundaries and UVs. */
    [[nodiscard]] Pieces Split(int angle, std::stop_token stop) const;

    Pieces                                                  sources_;
    std::shared_ptr<const TileLayout>                       layout_;
    std::vector<Nerion::Vec3>                               faces_;
    std::vector<float>                                      weights_;
    std::vector<std::uint32_t>                              opposite_;
    std::vector<std::uint16_t>                              cutoffs_;
    std::array<std::uint16_t, SurfaceShading::kMaximum + 1> intervals_{};
    Pieces                                                  result_;
    int                                                     last_     = -2;
    bool                                                    prepared_ = false;
};

}

#endif
