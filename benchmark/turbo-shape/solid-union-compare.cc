/**
 * @file solid-union-compare.cc
 * @brief Emits planar union vertices and directed triangle indices for independent replay.
 */

#include "solid/tessellation/planar-union.h"

#include <iomanip>
#include <iostream>

/**
 * @brief Reads a list of region groups until end of stream.
 * @return Zero for complete records or nonzero for an invalid stream.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    std::size_t count{};
    while (std::cin >> count) {
        if (count > 500001) {
            return 1;
        }
        std::vector<std::vector<std::vector<glm::dvec2>>> regions(count);
        for (auto& group : regions) {
            if (!(std::cin >> count) || count > 500001) {
                return 1;
            }
            group.resize(count);
            for (auto& ring : group) {
                if (!(std::cin >> count) || count > 500001) {
                    return 1;
                }
                ring.resize(count);
                for (auto& p : ring) {
                    if (!(std::cin >> p.x >> p.y)) {
                        return 1;
                    }
                }
            }
        }
        const auto result = XOS::TS::Solid::TriangulateUnion(regions);
        if (!result) {
            std::cout << "err\n";
            continue;
        }
        std::cout << result.points_.size() << ' ' << result.triangles_.size();
        for (auto p : result.points_) {
            std::cout << ' ' << p.x << ' ' << p.y;
        }
        for (auto t : result.triangles_) {
            std::cout << ' ' << t.x << ' ' << t.y << ' ' << t.z;
        }
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
