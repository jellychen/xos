/**
 * @file resolve-ambiguities.cc
 * @brief Resolves local sign patterns that pinch the dual surface around an edge or vertex.
 */

#include "distance-grid.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::TS::Detail {

/**
 * @brief Applies a bounded correction to ambiguous cells on the zero isosurface.
 * @details Alternating signs on a square create four quads on one dual edge.
 * A pair of diagonally opposed corners can instead create two disconnected
 * vertex fans. A correction is limited to active samples close to the surface.
 * @return True when at least one correction was made.
 */
bool DistanceGrid::ResolveAmbiguities() {
    constexpr Lattice  kX(1, 0, 0), kY(0, 1, 0), kZ(0, 0, 1);
    constexpr unsigned kPasses = 4;
    bool               changed = false;
    for (unsigned pass = 0; pass < kPasses; ++pass) {
        bool       modified = false;
        const auto flip     = [&](const auto& points, bool inside) {
            size_t selected = points.size();
            float  nearest  = spacing_ * .6f;
            for (size_t i = 0; i < points.size(); ++i) {
                const float value = At(points[i]);
                if ((value < 0) == inside && std::abs(value) < nearest && Active(points[i])) {
                    selected = i;
                    nearest  = std::abs(value);
                }
            }
            if (selected == points.size()) {
                return;
            }
            const auto p    = points[selected];
            auto&      line = lines_.at(Column(p.x, p.y));
            const auto entry =
                std::lower_bound(line.begin(), line.end(), p.z, [](const Sample& sample, int z) {
                    return sample.first < z;
                });
            entry->second = inside ? spacing_ * .01f : -spacing_ * .01f;
            modified      = true;
        };

        Visit([&](Lattice p, float value) {
            if (std::abs(value) > spacing_ * 1.75f) {
                return;
            }
            /*
             * Visit each square at its minimum corner. Choose which diagonal
             * survives using the sign of the bilinear saddle determinant.
             */
            for (const auto& [a, b] : {
                     std::pair{kX, kY},
                     std::pair{kX, kZ},
                     std::pair{kY, kZ}
            }) {
                const double u = At(p), v = At(p + a), w = At(p + b);
                if ((u < 0) == (v < 0) || (u < 0) == (w < 0)) {
                    continue;
                }
                const double m = At(p + a + b);
                if ((m < 0) == (u < 0)) {
                    flip(std::array{p, p + a, p + b, p + a + b}, u * m < v * w ? u < 0 : v < 0);
                }
            }

            /*
             * Bits are indexed by x + 2*y + 4*z. Opposite corners have
             * complementary indices. The same rule applies to enclosed air.
             */
            const std::array points{
                p, p + kX, p + kY, p + kX + kY, p + kZ, p + kX + kZ, p + kY + kZ, p + kX + kY + kZ};
            unsigned mask = 0;
            for (unsigned i = 0; i < points.size(); ++i) {
                mask |= unsigned(At(points[i]) < 0) << i;
            }
            for (unsigned i = 0; i < 4; ++i) {
                const unsigned pair = (1u << i) | (1u << (7 - i));
                if (mask == pair || mask == (255u ^ pair)) {
                    flip(points, mask == pair);
                    break;
                }
            }
        });
        if (!modified) {
            break;
        }
        changed = true;
        UpdateInterior();
    }
    return changed;
}

}
