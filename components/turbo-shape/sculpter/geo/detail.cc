/**
 * @file detail.cc
 * @brief Carry fine displacements across matching subdivision levels.
 */
#include "detail.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Sculpter {

std::optional<std::vector<glm::vec3>> RebaseDetail(
    std::span<const glm::vec3>     saved,
    std::span<const glm::vec3>     reference,
    std::span<const glm::vec3>     refined,
    std::span<const std::uint32_t> quads,
    std::stop_token                stop) {
    if (stop.stop_requested() || saved.empty() || saved.size() != reference.size() ||
        saved.size() != refined.size() || quads.empty() || quads.size() % 4) {
        return {};
    }
    std::vector<glm::vec3> result;
    result.reserve(saved.size());
    for (size_t i = 0; i < saved.size(); ++i) {
        if ((i & 4095) == 0 && stop.stop_requested()) {
            return {};
        }
        const auto p = saved[i] + (refined[i] - reference[i]);
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return {};
        }
        result.push_back(p);
    }
    for (size_t i = 0; i < quads.size(); i += 4) {
        if ((i & 4095) == 0 && stop.stop_requested()) {
            return {};
        }
        const auto face = quads.subspan(i, 4);
        for (size_t j = 0; j < 4; ++j) {
            if (face[j] >= saved.size() || face[j] == face[(j + 1) % 4]) {
                return {};
            }
        }
        const auto normal = [&](std::span<const glm::vec3> points) {
            const glm::dvec3 a = points[face[0]], b = points[face[1]], c = points[face[2]],
                             d = points[face[3]];
            return glm::cross(c - a, d - b);
        };
        if (!(glm::dot(normal(saved), normal(result)) > 0.)) {
            return {};
        }
    }
    return result;
}
}
