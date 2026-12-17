/**
 * @file repair-manifold.cc
 * @brief Removes collapsed facets only when their entire geometric support is already retained.
 */

#include "manifold.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include <glm/gtx/hash.hpp>

namespace XOS::TS {

namespace {

/**
 * @brief Encodes a pair of exact coordinate identifiers without regard to edge direction.
 * @param a First coordinate identifier.
 * @param b Second coordinate identifier.
 * @return Canonical undirected edge key.
 */
uint64_t EdgeKey(uint32_t a, uint32_t b) {
    return (uint64_t(std::min(a, b)) << 32) | std::max(a, b);
}

}

/**
 * @brief Keeps every nonzero triangle and verifies coverage of every discarded element.
 * @param input Source triangle data in unchanged corner order.
 * @param sourceVertices Optional new-to-original vertex map.
 * @param sourceFaces Optional new-to-original triangle map.
 * @param requireClosed Enforce two oppositely directed incident faces per edge.
 * @return Audited geometry, or null if a point, line or invalid reference would be lost.
 */
std::shared_ptr<Tris> TrisManifold::Repair(
    const Tris&            input,
    std::vector<uint32_t>* sourceVertices,
    std::vector<uint32_t>* sourceFaces,
    bool                   requireClosed) {
    if (sourceVertices && sourceVertices == sourceFaces) {
        return {};
    }
    std::vector<uint32_t> vertices, faces;
    auto result = Split(input, sourceVertices ? &vertices : nullptr, requireClosed);
    if (result) {
        if (sourceFaces) {
            faces.resize(result->IndicesCount() / 3);
            std::iota(faces.begin(), faces.end(), 0u);
        }
    } else {
        const auto&  points = input.Vertices();
        const auto&  ids    = input.Indices();
        const size_t count  = ids.empty() ? points.size() : ids.size();
        if (!count || count % 3 || count >= UINT32_MAX || points.size() >= UINT32_MAX) {
            return {};
        }
        const auto id = [&](size_t offset) { return ids.empty() ? uint32_t(offset) : ids[offset]; };
        Tris       retained;
        std::vector<std::array<uint32_t, 2>> segments;
        for (size_t i = 0; i < count; i += 3) {
            std::array<uint32_t, 3> row{id(i), id(i + 1), id(i + 2)};
            if (*std::max_element(row.begin(), row.end()) >= points.size()) {
                return {};
            }
            const glm::dvec3 a = points[row[0]], b = points[row[1]], c = points[row[2]];
            const auto       normal  = glm::cross(b - a, c - a);
            const auto       squared = glm::dot(normal, normal);
            if (!std::isfinite(squared)) {
                return {};
            }
            if (squared > 0) {
                retained.indices_.insert(retained.indices_.end(), row.begin(), row.end());
                faces.push_back(i / 3);
                continue;
            }
            /*
             * The farthest pair spans an entire collinear triangle. The two
             * endpoints must coincide with an actual retained edge or point.
             */
            std::sort(row.begin(), row.end(), [&](auto u, auto v) {
                const auto& p = points[u];
                const auto& q = points[v];
                return std::tie(p.x, p.y, p.z) < std::tie(q.x, q.y, q.z);
            });
            segments.push_back({row.front(), row.back()});
        }
        if (segments.empty() || faces.empty()) {
            return {};
        }
        /*
         * Index only coordinates used by collapsed rows. Match identical
         * positions across different source slots without welding those slots.
         */
        std::unordered_map<glm::vec3, uint32_t> coordinates;
        for (const auto& segment : segments) {
            for (auto v : segment) {
                coordinates.try_emplace(points[v], coordinates.size());
            }
        }
        std::unordered_set<uint64_t> covered;
        for (size_t i = 0; i < retained.indices_.size(); i += 3) {
            for (unsigned j = 0; j < 3; ++j) {
                const auto a = coordinates.find(points[retained.indices_[i + j]]);
                if (a == coordinates.end()) {
                    continue;
                }
                covered.insert(EdgeKey(a->second, a->second));
                const auto b = coordinates.find(points[retained.indices_[i + (j + 1) % 3]]);
                if (b != coordinates.end()) {
                    covered.insert(EdgeKey(a->second, b->second));
                }
            }
        }
        for (const auto& [a, b] : segments) {
            if (!covered.contains(EdgeKey(coordinates.at(points[a]), coordinates.at(points[b])))) {
                return {};
            }
        }
        retained.vertices_ = points;
        result             = Split(retained, sourceVertices ? &vertices : nullptr, requireClosed);
        if (!result) {
            return {};
        }
    }
    if (sourceVertices) {
        *sourceVertices = std::move(vertices);
    }
    if (sourceFaces) {
        *sourceFaces = std::move(faces);
    }
    return result;
}

}
