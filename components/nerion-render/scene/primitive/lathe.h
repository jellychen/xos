/**
 * @file lathe.h
 * @brief Direct construction of Lathe geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_LATHE_H
#define NXR_RENDER_SCENE_PRIMITIVE_LATHE_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Lathe geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<LatheGeometry>() or use it by value.
 */
class LatheGeometry final : public Geometry {
public:

    /**
     * @brief Revolve a bottom-to-top radius/height profile about Y.
     * @param profile Two or more points with a nonnegative X radius and local Y height.
     * @param segments Number of angular segments, at least three.
     * @param start Initial angle around Y in radians.
     * @param length Sweep in radians, up to one turn.
     */
    explicit LatheGeometry(
        std::span<const Vec2> profile,
        unsigned              segments = 12,
        double                start    = 0,
        double                length   = 2 * std::numbers::pi);

    /**
     * @brief Create the default three-point spindle profile.
     */
    LatheGeometry();
};

}  // namespace XOS::Nerion
#endif
