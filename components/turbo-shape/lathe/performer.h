/**
 * @file performer.h
 * @brief Builds indexed polygon meshes from a radial cubic profile.
 */

#ifndef TS_LATHE_PERFORMER_H
#define TS_LATHE_PERFORMER_H

#include "path.h"
#include "soup/soup.h"

namespace XOS::TS::Lathe {

/**
 * @brief Revolves a single simple profile about the positive Z axis.
 * @details A closed profile produces a periodic strip. An open profile shares a fan
 * at each pole, with planar caps where its endpoints lie away from the axis.
 */
class Performer final {
public:

    /**
     * @brief Emits quads in angular order and uses triangles only at the two fans.
     * @param path Simple profile with nonzero interior radii of a consistent sign.
     * @param segmentsCount Uniform intervals per cubic, at least two.
     * @param steps Angular sectors for a full turn, at least three.
     * @return Owned mesh or null for invalid sampling, a pinched profile or index overflow.
     */
    [[nodiscard]] static std::shared_ptr<Soup>
    Do(const Path& path, size_t segmentsCount, size_t steps);
};

}

#endif
