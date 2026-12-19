/**
 * @file quad-traces.h
 * @brief Measures edge flow on exported polygons independently of the reconstruction process.
 */

#ifndef TS_TEST_QUAD_TRACES_H
#define TS_TEST_QUAD_TRACES_H

#include <soup/soup.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glm/geometric.hpp>

namespace XOS::TS::Test {

/**
 * @brief Continuity and bending of edge chains in the final indexed mesh.
 */
struct EdgeTraces {
    /**
     * @brief Total number of chains and the subset that close without meeting a pole.
     */
    size_t runs_ = 0, cycles_ = 0;

    /**
     * @brief Edge fraction in one- or two-edge open chains, mean length and RMS turn in degrees.
     */
    double short_edges_ = 0, run_mean_ = 0, turn_rms_deg_ = 0;
};

/**
 * @brief Follows opposing edges around four-quad fans, stopping at every pole and boundary.
 * @param soup Validated polygon rings from one contestant.
 * @return Chain statistics, with zero turn if no regular fan was available.
 */
[[nodiscard]] inline EdgeTraces TraceEdges(const Soup& soup) {
    using Vec = glm::dvec3;
    if (!soup.FacesCount()) {
        return {};
    }
    const auto positions = soup.Vertices().View();
    const auto ids       = soup.FacesIndices().View();
    const auto key       = [](uint32_t a, uint32_t b) {
        return (uint64_t(std::min(a, b)) << 32) | std::max(a, b);
    };
    std::unordered_map<uint64_t, size_t> edges;
    edges.reserve(ids.size() / 2);
    std::vector<std::array<std::pair<uint32_t, uint32_t>, 4>> incident(positions.size());
    std::vector<unsigned>                                     count(positions.size());
    size_t                                                    offset = 0;
    for (size_t n : soup.FacesVerticesCount().View()) {
        for (size_t i = 0; i < n; ++i) {
            const auto v = ids[offset + i], u = ids[offset + (i + 1) % n];
            edges.try_emplace(key(v, u), edges.size());
            if (n != 4) {
                count[v] = 5;
            } else if (count[v] < 4) {
                incident[v][count[v]++] = {u, ids[offset + (i + 3) % 4]};
            } else {
                count[v] = 5;
            }
        }
        offset += n;
    }
    /*
     * Join two undirected edge IDs at each straight-through continuation.
     * Two ends disappear per join, including the last join on a closed loop.
     */
    std::vector<size_t> parent(edges.size()), length(edges.size(), 1);
    std::vector<int>    ends(edges.size(), 2);
    std::iota(parent.begin(), parent.end(), 0);
    const auto find = [&](size_t i) {
        while (i != parent[i]) {
            parent[i] = parent[parent[i]];
            i         = parent[i];
        }
        return i;
    };
    double squared = 0;
    size_t turns   = 0;
    for (size_t v = 0; v < count.size(); ++v) {
        if (count[v] != 4) {
            continue;
        }
        auto                  order = incident[v];
        std::array<double, 4> angles{};
        std::array<size_t, 4> links{};
        bool                  complete = true;
        for (size_t j = 0; j < 4; ++j) {
            const auto [next, previous] = order[j];
            const Vec a                 = Vec(positions[previous]) - Vec(positions[v]),
                      b                 = Vec(positions[next]) - Vec(positions[v]);
            angles[j]                   = std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
            links[j]                    = edges.at(key(v, next));
            size_t k                    = j == 3 ? 0 : j + 1;
            while (k < 4 && order[k].first != previous) {
                ++k;
            }
            if (k == 4 || (j == 3 && k != 0)) {
                complete = false;
                break;
            }
            std::swap(order[(j + 1) % 4], order[k]);
        }
        if (!complete) {
            continue;
        }
        /*
         * Compare the two intrinsic paths around the fan. This removes
         * the effect of bending the surface along an otherwise straight line.
         */
        const auto half = .5 * std::accumulate(angles.begin(), angles.end(), 0.);
        for (size_t j = 0; j < 2; ++j) {
            const double bend = angles[j] + angles[j + 1] - half;
            squared += bend * bend;
            ++turns;
            const auto a = find(links[j]), b = find(links[j + 2]);
            if (a != b) {
                parent[b] = a;
                ends[a] += ends[b];
                length[a] += length[b];
            }
            ends[a] -= 2;
        }
    }
    size_t runs = 0, shortEdges = 0, cycles = 0;
    for (size_t i = 0; i < parent.size(); ++i) {
        if (parent[i] != i) {
            continue;
        }
        ++runs;
        if (ends[i] == 0) {
            ++cycles;
        } else if (length[i] <= 2) {
            shortEdges += length[i];
        }
    }

    return {
        runs,
        cycles,
        double(shortEdges) / edges.size(),
        double(edges.size()) / runs,
        turns ? std::sqrt(squared / turns) * 180. / std::acos(-1.) : 0.};
}

}
#endif
