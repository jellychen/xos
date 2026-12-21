/**
 * @file wide-line-geometry.h
 * @brief Direct construction for a wide polyline or independent wide segments.
 */

#ifndef NXR_RENDER_RENDERABLE_WIDE_LINE_GEOMETRY_H
#define NXR_RENDER_RENDERABLE_WIDE_LINE_GEOMETRY_H

#include "../scene/geometry.h"

namespace XOS::Nerion {

/**
 * @brief Own the endpoints, adjacency and cumulative dash distances used by a Line2.
 */
class WideLineGeometry final : public Geometry {
public:

    /**
     * @brief Build a reusable wide-line geometry from ordered points.
     * @param points Two or more local positions with optional vertex colors.
     * @param topology Open path, independent pairs, or closed path.
     * @throws std::invalid_argument If positions, topology or the point count are invalid.
     */
    explicit WideLineGeometry(
        std::span<const PointVertex> points,
        PrimitiveTopology            topology = PrimitiveTopology::LINE_STRIP);
};

}  // namespace XOS::Nerion
#endif
