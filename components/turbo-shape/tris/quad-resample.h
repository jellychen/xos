/**
 * @file quad-resample.h
 * @brief Converts integer quad patches to a shared vertex grid on the source surface.
 */

#ifndef TS_TRIS_QUAD_RESAMPLE_H
#define TS_TRIS_QUAD_RESAMPLE_H

#include "quad-field.h"
#include "bvh/triangle-projector.h"

#include <memory>

namespace XOS::TS {
class Soup;

namespace Detail::Grid {

/**
 * @brief Assigns consistent integer lengths and projects the lattice back to the input.
 * @param source Projection tree borrowing the original triangle buffers.
 * @param field Coordinates and local lattice spacing.
 * @param patches Oriented four-sided domains.
 * @param sharp Whether to keep crease samples fixed.
 * @param boundary Whether to keep open boundaries fixed.
 * @param regular Whether the patches already cover flat rectangles exactly.
 * @return Newly owned quad soup, or null for unrepresentable output.
 */
[[nodiscard]] std::shared_ptr<Soup> Resample(
    const TriangleProjector& source,
    const Field&             field,
    std::span<const Quad>    patches,
    bool                     sharp,
    bool                     boundary,
    bool                     regular);

}
}

#endif
