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
    constraints_.clear();
    fixed_.resize(corners_.size());
    spacing_.assign(count, std::sqrt(area / target));
    for (Index i = 0; i < corners_.size(); ++i) {
        const auto j      = twin_[i];
        const auto cosine = glm::dot(normals_[i / 3], normals_[j / 3]);
        fixed_[i]         = i == j ? boundary : (sharp && cosine < sharp_cosine_);
        if (fixed_[i] && i <= j) {
            constraints_.insert(Key(corners_[i], corners_[Next(i)]));
        }
        if (adaptive && j != i) {
            spacing_[i / 3] /= std::sqrt(1 + 0.23 * std::clamp(1. - cosine, 0., 1.));
        }
    }

    for (const auto& [a, b] : guides_) {
        const auto it = lookup.find(Key(a, b));
        if (it == lookup.end()) {
            return false;
        }
        fixed_[it->second] = fixed_[twin_[it->second]] = 1;
        constraints_.insert(it->first);
    }

    return true;
}

/**
 * @brief Estimates the cost of resolving folds without counting coplanar diagonals.
 * @param tolerance User-specified distance tolerance, or zero for the default.
 * @return A scale-invariant cell estimate when no absolute tolerance is provided.
 */
size_t Field::Estimate(double tolerance) const {
    /*
     * Normalize curvature and feature pitch on each connected shell.
     * A small detailed insert must not control the entire assembly.
     */
    size_t                     total = 0;
    std::vector<unsigned char> visited(normals_.size()), marked(points_.size());
    std::vector<Index>         faces;
    std::vector<double>        featureLengths;
    for (Index seed = 0; seed < normals_.size(); ++seed) {
        if (visited[seed]) {
            continue;
        }
        double area = 0, bending = 0, creases = 0;
        size_t vertices = 0;
        faces.assign(1, seed);
        visited[seed] = 1;
        featureLengths.clear();
        for (size_t i = 0; i < faces.size(); ++i) {
            const auto f = faces[i];
            for (Index e = 3 * f; e < 3 * f + 3; ++e) {
                const auto v = corners_[e];
                if (!marked[v]) {
                    marked[v] = 1;
                    ++vertices;
                }
                const Vec start = points_[v];
                const Vec d     = points_[corners_[Next(e)]] - start;
                if (e % 3 == 0) {
                    area += .5 * glm::length(glm::cross(d, points_[corners_[e + 2]] - start));
                }
                const auto t = twin_[e], g = t / 3;
                if (!visited[g]) {
                    visited[g] = 1;
                    faces.push_back(g);
                }
                if (t < e) {
                    continue;
                }
                const auto length = glm::length(d);
                if (fixed_[e]) {
                    creases += length;
                    featureLengths.push_back(length);
                } else {
                    bending += length * glm::length(normals_[f] - normals_[g]);
                }
            }
        }
        /*
         * Integrated normal change has units of length. Dividing its square
         * by surface area gives a sampling count independent of model units.
         * The sagitta estimate boosts density for a tighter absolute tolerance.
         */
        const auto   complexity = 2. * bending + .5 * creases;
        const double shape      = complexity * complexity / area;
        const double precision  = tolerance > 0 ? bending / (8. * tolerance) : 0;
        const double handles    = std::max(0., .5 * faces.size() - vertices);
        /*
         * Bending alone gives a thin rectangular wall the same resolution
         * as a solid block. Resolve short protected spans without letting a
         * single sliver dictate the density of a large model.
         */
        double detail = 0;
        if (!featureLengths.empty()) {
            auto shortEdge = featureLengths.begin() + featureLengths.size() / 32;
            std::nth_element(featureLengths.begin(), shortEdge, featureLengths.end());
            const double pitch = 1.25 * (*shortEdge);
            detail             = area / (pitch * pitch);
        }
        /*
         * Dense smooth surfaces are often sampled far beyond their
         * geometric complexity. Halve the estimated step on those
         * shells to limit chordal shrinkage during reduction.
         */
        const double curved =
            featureLengths.empty() && shape < faces.size() / 8. ? 4. * shape : shape;
        const double target = std::max({6., curved, precision, detail, 6. + 8. * handles});
        total += size_t(std::ceil(std::min(target, 3. * faces.size())));
    }
    return std::min<size_t>(total, UINT32_MAX / 4 - 1);
}

/**
 * @brief Smooths compatible tangent axes, then alternates integer offset and origin updates.
 * @param simplify Attempt short path cancellation before the lattice position solve.
 * @return Number of direction defects eliminated on closed, unconstrained input.
 */
size_t Field::Optimize(bool simplify) {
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
    const size_t removed = simplify ? SimplifyDirections() : 0;
    const auto   centers = origins_;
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
    return removed;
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
                if (next != face && !fixed_[j] &&
                    glm::dot(normals_[f], normals_[next]) > 1. - 1e-8) {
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
            if (glm::dot(u, v) < 1. - 2e-12) {
                if (corners >= 4 || glm::dot(glm::cross(u, v), normals_[f]) < 0.45) {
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
