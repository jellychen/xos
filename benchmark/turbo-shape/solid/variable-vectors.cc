/**
 * @file variable-vectors.cc
 * @brief Exercises the original vector solve and its planar fallback directly.
 */

#include <StdAfx.h>
#include <SmSurface.h>
#include <SmGeomUtility.h>

#include <iomanip>
#include <iostream>

/**
 * @brief Reports the native return and whether the direct Gram solve was usable.
 * @return Zero after reading all vector triples.
 */
int main() {
    SmContext  context;
    SmVector3d u, v, tangent;
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    while (std::cin >> u.x >> u.y >> u.z) {
        if (!(std::cin >> v.x >> v.y >> v.z >> tangent.x >> tangent.y >> tangent.z)) {
            return 1;
        }
        SmVector2d rate, direct;
        const auto status = smsurf_DropVectors(u, v, 1, &tangent, &rate);
        if (status != SM_SUCCESS) {
            std::cout << "refused refused refused\n";
            continue;
        }
        const auto collapsed =
            u.LengthSquared() < SM_EFF_ZERO_SQ || v.LengthSquared() < SM_EFF_ZERO_SQ;
        const auto method = collapsed ? "collapsed"
                            : smgu_VecLinCombTwoVectors(u, v, tangent, direct) == SM_SUCCESS
                                ? "direct"
                                : "plane";
        std::cout << method << ' ' << rate.x << ' ' << rate.y << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
