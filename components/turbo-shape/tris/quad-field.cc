/**
 * @file quad-field.cc
 * @brief Aligns surface frames under quarter turns and integer grid translations.
 */

#include "quad-field.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <unordered_map>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {

/**
 * @brief Selects the equivalent tangent with the greatest positive alignment.
 * @param axis Current tangent.
 * @param normal Normal of the current tangent plane.
 * @param other Neighbor tangent transferred to this plane.
 * @return Closest of four equivalent rotations of the neighbor.
 */
Vec Align(Vec axis, Vec normal, Vec other) {
    const Vec    rotated = glm::cross(normal, other);
    const double x = glm::dot(axis, other), y = glm::dot(axis, rotated);
    return std::abs(x) > std::abs(y) ? (x > 0 ? other : -other) : (y > 0 ? rotated : -rotated);
}
}

/**
 * @brief Pairs opposite halfedges, measures the area and marks constrained directions.
 * @param target Number of desired grid cells.
 * @param sharp Whether to mark creases.
 * @param boundary Whether to align frames to open edges.
 * @param adaptive Whether to reduce spacing in regions of rapid normal variation.
 * @return True if all triangles and halfedges are usable.
 */
bool Field::Prepare(int target, bool sharp, bool boundary, bool adaptive) {
    const size_t count = corners_.size() / 3;
    if (!count || corners_.size() != count * 3 || target <= 0) {
        return false;
    }
    normals_.resize(count);
    twin_.resize(corners_.size());
    std::iota(twin_.begin(), twin_.end(), 0u);
    std::unordered_map<uint64_t, Index> lookup;
    lookup.reserve(corners_.size() / 2);
    double area = 0;
    for (Index i = 0; i < corners_.size(); ++i) {
        const auto a = corners_[i], b = corners_[Next(i)];
        const auto [it, first] = lookup.try_emplace(Key(a, b), i);
        if (!first) {
            const auto reverse = it->second;
            if (corners_[reverse] != b || twin_[reverse] != reverse) {
                return false;
            }
            twin_[reverse] = i;
            twin_[i]       = reverse;
        }
        if (i % 3 == 0) {
            const auto n =
                glm::cross(points_[b] - points_[a], points_[corners_[i + 2]] - points_[a]);
            const double length = glm::length(n);
            if (!(length > 0) || !std::isfinite(length)) {
                return false;
            }
            normals_[i / 3] = n / length;
            area += length * 0.5;
        }
    }
    fixed_.resize(corners_.size());
    spacing_.assign(count, std::sqrt(area / target));
    for (Index i = 0; i < corners_.size(); ++i) {
        const auto j      = twin_[i];
        const auto cosine = glm::dot(normals_[i / 3], normals_[j / 3]);
        fixed_[i]         = i == j ? boundary : (sharp && cosine < 0.5);
        if (adaptive && j != i) {
            spacing_[i / 3] /= std::sqrt(1 + 0.23 * std::clamp(1. - cosine, 0., 1.));
        }
    }

    return true;
}

/**
 * @brief Smooths compatible tangent axes, then alternates integer offset and origin updates.
 */
void Field::Optimize() {
    const auto count = normals_.size();
    directions_.resize(count);
    origins_.resize(count);
    std::vector<unsigned char> locked(count);
    for (Index f = 0; f < count; ++f) {
        Index edge = f * 3;
        Vec   center(0);
        for (Index i = edge; i < 3 * f + 3; ++i) {
            center += points_[corners_[i]];
            if (fixed_[i]) {
                edge      = i;
                locked[f] = 1;
            }
        }
        origins_[f]    = center / 3.;
        directions_[f] = glm::normalize(points_[corners_[Next(edge)]] - points_[corners_[edge]]);
    }

    for (int pass = 0; pass < 8; ++pass) {
        for (Index f = 0; f < count; ++f) {
            if (locked[f]) {
                continue;
            }
            const Vec normal = normals_[f], axis = directions_[f];
            Vec       sum = axis;
            for (Index i = 3 * f; i < 3 * f + 3; ++i) {
                const auto g = twin_[i] / 3;
                if (f == g) {
                    continue;
                }

                /*
                 * Parallel transport around the common edge preserves the tangent component
                 * along the hinge even where the two planes meet at a right angle.
                 */
                const auto hinge =
                    glm::normalize(points_[corners_[Next(i)]] - points_[corners_[i]]);
                const Vec tangent = hinge * glm::dot(hinge, directions_[g]) +
                                    glm::cross(normal, hinge) *
                                        glm::dot(glm::cross(normals_[g], hinge), directions_[g]);
                sum += Align(axis, normal, tangent);
            }
            directions_[f] = glm::normalize(sum);
        }
    }
    const auto centers = origins_;
    for (int pass = 0; pass < 8; ++pass) {
        for (Index f = 0; f < count; ++f) {
            const Vec    u = directions_[f], v = glm::cross(normals_[f], u);
            const double h      = spacing_[f];
            Vec          sum    = origins_[f];
            int          weight = 1;
            for (Index i = f * 3; i < f * 3 + 3; ++i) {
                if (!fixed_[i] && twin_[i] == i) {
                    continue;
                }
                const auto g        = twin_[i] / 3;
                const Vec  other    = fixed_[i] ? points_[corners_[i]] : origins_[g];
                const Vec  delta    = other - origins_[f];
                const auto residual = [&](Vec axis) {
                    return std::remainder(glm::dot(delta, axis), h);
                };
                sum += origins_[f] + u * residual(u) + v * residual(v);
                ++weight;
            }
            const Vec offset = sum / double(weight) - centers[f];
            origins_[f]      = centers[f] + u * std::remainder(glm::dot(offset, u), h) +
                          v * std::remainder(glm::dot(offset, v), h);
        }
    }
}

/**
 * @brief Traces the complete rim of each flat component and rejects holes or bent sides.
 * @return Four oriented corners for each rectangular component, or an empty vector.
 */
std::vector<Quad> Field::Rectangles() const {
    std::vector<Quad>                result;
    std::vector<unsigned char>       seen(normals_.size());
    std::vector<Index>               queue;
    std::unordered_map<Index, Index> rim;
    for (Index f = 0; f < normals_.size(); ++f) {
        if (seen[f]) {
            continue;
        }
        seen[f] = 1;
        queue.assign(1, f);
        rim.clear();
        Index start = corners_.size();
        for (size_t i = 0; i < queue.size(); ++i) {
            const auto face = queue[i];
            for (Index j = 3 * face; j < 3 * face + 3; ++j) {
                const auto next = twin_[j] / 3;
                if (next != face && glm::dot(normals_[f], normals_[next]) > 1. - 1e-12) {
                    if (!seen[next]) {
                        queue.push_back(next);
                        seen[next] = 1;
                    }
                } else {
                    if (!rim.emplace(corners_[j], corners_[Next(j)]).second) {
                        return {};
                    }
                    if (start == corners_.size()) {
                        start = j;
                    }
                }
            }
        }
        if (rim.size() < 4) {
            return {};
        }
        Quad   quad{};
        size_t corners = 0;
        Index  a       = corners_[start];
        for (size_t i = 0; i < rim.size(); ++i) {
            const auto it = rim.find(a);
            if (it == rim.end()) {
                return {};
            }
            const auto b    = it->second;
            const auto next = rim.find(b);
            if (next == rim.end() || (b == corners_[start] && i + 1 != rim.size())) {
                return {};
            }
            const Vec u = glm::normalize(points_[b] - points_[a]),
                      v = glm::normalize(points_[next->second] - points_[b]);
            if (glm::dot(u, v) < 1. - 1e-10) {
                if (corners >= 4 || glm::dot(glm::cross(u, v), normals_[f]) < 1. - 1e-10) {
                    return {};
                }
                quad[corners++] = b;
            }
            a = b;
        }
        if (corners != 4 || a != corners_[start]) {
            return {};
        }
        result.push_back(quad);
    }

    return result;
}
}
