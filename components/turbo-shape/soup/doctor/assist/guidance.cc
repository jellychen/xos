/**
 * @file guidance.cc
 * @brief Resolves selected source boundaries against the actual rings after normalization.
 */

#include "guidance.h"

#include "soup/doctor/face-split.h"
#include "base/math/nearest.h"

#include <algorithm>
#include <unordered_map>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

using TriangleKey = std::array<float, 9>;

/**
 * @brief Encodes an unoriented triangle at publication precision.
 * @param positions Three working or audited positions.
 * @return Canonical key independent of ring origin and shell orientation.
 */
TriangleKey Key(const Positions& positions) {
    std::array<std::array<float, 3>, 3> corners;
    for (unsigned i = 0; i < 3; ++i) {
        const glm::vec3 point = positions[i];
        corners[i]            = {point.x, point.y, point.z};
    }
    std::ranges::sort(corners);
    TriangleKey result;
    for (unsigned i = 0; i < 3; ++i) {
        std::ranges::copy(corners[i], result.begin() + 3 * i);
    }
    return result;
}

/**
 * @brief Tests the whole cyclic order, including the wrap and either direction.
 * @param source Canonical input ring starting at its lowest vertex.
 * @param actual Cap vertices translated to original ids.
 * @param start Lowest vertex in the actual ring.
 * @return True when no side was lost, substituted or shuffled.
 */
bool SameCycle(std::span<const uint32_t> source, std::span<const uint32_t> actual, size_t start) {
    if (source.size() != actual.size() || source.size() < 3) {
        return false;
    }
    const auto size    = source.size();
    const bool reverse = actual[(start + 1) % size] != source[1];
    for (size_t i = 0; i < size; ++i) {
        const auto index = (start + (reverse ? size - i : i)) % size;
        if (source[i] != actual[index]) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Constructs a fan only if the supplied tip projects inside every oriented rim side.
 * @param map Private mesh and cap attribute ancestry.
 * @param loop Boundary in the closing direction.
 * @param peak Requested model-space point.
 * @param patches Receives one triangle per original edge.
 * @return False for a folded fan or lack of attribute support.
 */
bool Peak(PolygonMap& map, const Ring& loop, const glm::vec3& peak, std::vector<Polygon>& patches) {
    FaceSplit clip;
    Ring      indices;
    clip.Split(map.points_, loop, indices);
    if (indices.empty() || map.points_.size() >= UINT32_MAX) {
        return false;
    }

    /*
     * Find a measured triangle for color and UV interpolation. The projected
     * normal also defines which side of each rim edge the fan must occupy.
     */
    const Point             position = peak;
    Point                   normal(0);
    std::array<uint32_t, 3> support{};
    double                  best = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < indices.size(); i += 3) {
        const Point a = map.points_[indices[i]], b = map.points_[indices[i + 1]],
                    c = map.points_[indices[i + 2]];
        normal += glm::cross(b - a, c - a);
        const auto nearest  = Math::Nearest::OnTriangle(position, a, b, c);
        const auto distance = Math::Nearest::Squared(position - nearest);
        if (distance < best) {
            best = distance;
            std::copy_n(indices.begin() + i, 3, support.begin());
        }
    }
    const uint32_t tip      = map.points_.size();
    auto           previous = loop.back();
    for (auto vertex : loop) {
        const Point a = map.points_[previous], b = map.points_[vertex];
        if (glm::dot(glm::cross(b - a, position - a), normal) <= 0) {
            return false;
        }
        patches.push_back({
            UINT32_MAX, {previous, vertex, tip}
        });
        previous = vertex;
    }
    map.points_.push_back(peak);
    map.source_vertices_.push_back(UINT32_MAX);
    map.cap_samples_.emplace(tip, support);
    if (!map.lengths_.empty()) {
        map.lengths_.push_back(map.Length(loop.front()));
    }
    return true;
}

}

/**
 * @brief Binds every requested loop once before removing any provisional cap.
 * @param map Normalized input with provisional rings.
 * @param firstCap Start of the provisional cap range.
 * @param details Source cycles and closure audit.
 * @param patches Receives selected surfaces outside the automatic profile pass.
 * @return False for an ambiguous match or unsafe patch.
 */
bool Guidance::Apply(
    PolygonMap&           map,
    size_t                firstCap,
    RepairDetails&        details,
    std::vector<Polygon>& patches) {
    tips_.clear();
    required_.clear();
    const auto                             count = details.inferred_rims_.size();
    Ring                                   slots(choices_.size(), UINT32_MAX);
    std::vector<bool>                      selected(count);
    std::unordered_map<uint32_t, uint32_t> requested;
    for (uint32_t i = 0; i < choices_.size(); ++i) {
        const auto& choice = choices_[i];
        if (choice.closure_ == Closure::DEFER) {
            return false;
        }
        if (choice.closure_ != Closure::AUTOMATIC) {
            requested.emplace(boundaries_[i].front(), i);
        }
        if (choice.closure_ == Closure::BRIDGE) {
            requested.emplace(boundaries_[choice.outer_].front(), choice.outer_);
        }
    }
    for (uint32_t cap = 0; cap < count; ++cap) {
        const auto& cycle = details.inferred_rims_[cap];
        const auto  first = std::ranges::min_element(cycle);
        const auto  found = requested.find(*first);
        if (found == requested.end()) {
            continue;
        }
        const auto id = found->second;
        if (slots[id] != UINT32_MAX || !SameCycle(boundaries_[id], cycle, first - cycle.begin())) {
            return false;
        }
        slots[id]     = cap;
        selected[cap] = true;
    }
    if (size_t(std::ranges::count(selected, true)) != requested.size()) {
        return false;
    }

    /*
     * Group multiple inner contours under one outer ring. An unselected cap
     * still uses the standard automatic pairing and profile recovery.
     */
    std::vector<Ring> holes(count);
    for (size_t i = 0; i < choices_.size(); ++i) {
        if (choices_[i].closure_ == Closure::BRIDGE) {
            holes[slots[choices_[i].outer_]].push_back(slots[i]);
        }
    }
    for (size_t i = 0; i < choices_.size(); ++i) {
        const auto cap = slots[i];
        if (cap == UINT32_MAX || choices_[i].closure_ == Closure::BRIDGE) {
            continue;
        }
        auto& polygon = map.polygons_[firstCap + cap];
        if (!holes[cap].empty()) {
            if (!JoinSelected(map, firstCap, cap, holes[cap], patches)) {
                return false;
            }
            details.bridged_rims_ += holes[cap].size();
        } else if (choices_[i].closure_ == Closure::PEAK) {
            if (!Peak(map, polygon.ring_, choices_[i].peak_, patches)) {
                return false;
            }
            tips_.push_back(choices_[i].peak_);
        } else {
            patches.push_back(std::move(polygon));
        }
    }

    /*
     * A later self-intersection correction may not silently erase or move a
     * user-selected surface. Compare actual triangles at the final audit.
     */
    FaceSplit clip;
    Ring      triangles;
    for (const auto& polygon : patches) {
        clip.Split(map.points_, polygon.ring_, triangles);
        if (triangles.size() != 3 * (polygon.ring_.size() - 2)) {
            return false;
        }
        for (size_t i = 0; i < triangles.size(); i += 3) {
            required_.push_back(Key(
                {map.points_[triangles[i]],
                 map.points_[triangles[i + 1]],
                 map.points_[triangles[i + 2]]}));
        }
    }
    std::ranges::sort(required_);
    details.cap_sizes_.clear();
    size_t output = firstCap;
    for (size_t i = 0; i < count; ++i) {
        if (!selected[i]) {
            auto& polygon = map.polygons_[firstCap + i];
            details.cap_sizes_.push_back(polygon.ring_.size());
            if (output != firstCap + i) {
                map.polygons_[output] = std::move(polygon);
            }
            ++output;
        }
    }
    map.polygons_.resize(output);
    return !required_.empty();
}

/**
 * @brief Verifies exact coverage of user-selected surfaces at output precision.
 * @param map Face ancestry of the final candidate.
 * @param geometry Audited triangle stream, including automatic caps.
 * @return True when each requested triangle occurs in the final inferred surface.
 */
bool Guidance::Matches(const PolygonMap& map, const Geometry& geometry) const {
    std::vector<TriangleKey> actual;
    actual.reserve(required_.size());
    for (uint32_t i = 0; i < geometry.triangles_.size(); ++i) {
        if (map.polygons_[geometry.triangles_[i].owner_].owner_ == UINT32_MAX) {
            actual.push_back(Key(geometry.Get(i)));
        }
    }
    std::ranges::sort(actual);
    return !required_.empty() && std::ranges::includes(actual, required_);
}

}
