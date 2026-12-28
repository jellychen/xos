/**
 * @file sample-surface.h
 * @brief Adapts polygon builders to the same sparse level-set rasterizer.
 */

#ifndef TS_VOXELS_SAMPLE_SURFACE_H
#define TS_VOXELS_SAMPLE_SURFACE_H

#include "distance-grid.h"
#include "voxels.h"
#include "tessellation/ear-clipper.h"

#include <cmath>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Samples the surface.
 * @param builder Builder receiving the generated geometry.
 * @param spacing Spacing.
 * @param band Half-width of the narrow band in voxels.
 * @param solid Fill sealed cavities independent of polygon winding.
 * @return Sample surface.
 */
template <class Builder>
Voxels SampleSurface(const Builder& builder, float spacing, float band, bool solid = false) {
    if (!(spacing > 0 && band > 0 && std::isfinite(spacing * band))) {
        return {};
    }
    std::vector<Triangle3> mesh;
    mesh.reserve(builder.PolygonCount());
    std::vector<glm::dvec3> loop;
    EarClipper              clipper;
    for (size_t f = 0; f < builder.PolygonCount(); ++f) {
        const auto n = builder.VertexCount(f);
        if (n < 3) {
            continue;
        }
        loop.resize(n);
        for (size_t i = 0; i < n; ++i) {
            builder.GetIndexSpacePoint(f, i, loop[i]);
        }
        if (n <= 4) {
            mesh.push_back({loop[0], loop[1], loop[2]});
            if (n == 4) {
                mesh.push_back({loop[0], loop[2], loop[3]});
            }
            continue;
        }
        glm::dvec3 normal(0);
        for (size_t i = 2; i < n; ++i) {
            normal += glm::cross(loop[i - 1] - loop[0], loop[i] - loop[0]);
        }
        const auto                         extent = glm::abs(normal);
        const int                          axis   = extent.x >= extent.y && extent.x >= extent.z ? 0
                                                    : extent.y >= extent.z                       ? 1
                                                                           : 2;
        std::vector<std::array<double, 2>> flat;
        flat.reserve(n);
        for (const auto& p : loop) {
            flat.push_back({p[(axis + 1) % 3], p[(axis + 2) % 3]});
        }
        const auto ids = clipper.Clip(flat);
        for (size_t i = 0; i < ids.size(); i += 3) {
            auto b = ids[i + 1], c = ids[i + 2];
            if (normal[axis] < 0) {
                std::swap(b, c);
            }
            mesh.push_back({loop[ids[i]], loop[b], loop[c]});
        }
    }
    auto grid = std::make_shared<DistanceGrid>(spacing, band);
    grid->Rasterize(mesh, solid);
    return Voxels(std::move(grid));
}
}

#endif
