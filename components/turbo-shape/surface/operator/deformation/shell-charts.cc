/**
 * @file shell-charts.cc
 * @brief Preserves authored seams and generates independent arc-length strips for shell walls.
 */

#include "shell-charts.h"

#include "surface/algorithms/texture-layers.h"

#include <cmath>
#include <string>
#include <type_traits>
#include <vector>

namespace XOS::TS::Surface::DeformationOps::Detail {

/**
 * @brief Unwraps each loop once in source arc length, reusing it across texture layers.
 * @param source Unmodified control surface.
 * @param shell Candidate with wall quads.
 * @param map Source boundary sides and matching wall faces.
 * @return True after all existing texture layers have been updated.
 */
bool ChartWalls(const Mesh& source, Mesh& shell, const SolidifyMap& map) {
    if (map.walls_.empty()) {
        return true;
    }
    HalfedgeProperty<TexCoord>               native;
    std::vector<HalfedgeProperty<glm::vec2>> charts;
    Surface::Detail::EachTextureLayer(source, [&](const std::string& name, auto sample) {
        using T      = decltype(sample);
        auto corners = Surface::Detail::CornerChart<T>(shell, name);
        if constexpr (std::is_same_v<T, TexCoord>) {
            native = corners;
        } else {
            charts.push_back(corners);
        }
    });
    if (!native && charts.empty()) {
        return true;
    }

    /*
     * Keep the first and last U coordinates distinct at the same geometric seam.
     * Moving the two surfaces during a drag leaves the control arc length unchanged.
     */
    const auto length = [&](Halfedge h) {
        const auto d =
            source.GetPosition(source.ToVertex(h)) - source.GetPosition(source.FromVertex(h));
        return std::hypot(double(d[0]), double(d[1]), double(d[2]));
    };
    size_t first = 0;
    while (first < map.walls_.size()) {
        const auto start     = map.walls_[first].first;
        size_t     end       = first;
        double     perimeter = 0;
        do {
            perimeter += length(map.walls_[end++].first);
        } while (end < map.walls_.size() &&
                 source.NextHalfedge(map.walls_[end - 1].first) != start);
        double distance = 0;
        float  u        = 0;
        for (; first < end; ++first) {
            const auto [edge, face] = map.walls_[first];
            distance += length(edge);
            const float next = float(distance / perimeter);
            if (!(next > u)) {
                return false;
            }
            auto h = shell.GetHalfedge(face);
            for (const auto uv :
                 {glm::vec2(u, 0), glm::vec2(next, 0), glm::vec2(next, 1), glm::vec2(u, 1)}) {
                if (native) {
                    native.Set(h, TexCoord(uv.x, uv.y));
                }
                for (auto& chart : charts) {
                    chart.Set(h, uv);
                }
                h = shell.NextHalfedge(h);
            }
            u = next;
        }
    }
    return true;
}

}
