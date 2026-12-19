/**
 * @file quad-isotropic.cc
 * @brief Redistributes triangles before fitting the integer grid.
 */

#include "quad-atlas.h"

#include "base/math/spatial/aabb/box-tree.h"
#include "base/parallel/parallel.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Detail::Grid {
namespace {
using Tri = std::array<Index, 3>;

/**
 * @brief Rejects a collapsed triangle independently of the scale of the scan.
 * @param p First vertex.
 * @param q Second vertex.
 * @param r Third vertex.
 * @return True if the altitude is large enough relative to the longest edge.
 */
bool HasArea(Vec p, Vec q, Vec r) {
    const auto a = q - p, b = r - p, c = r - q;
    return glm::length(glm::cross(a, b)) >
           2.e-6 * std::max({glm::dot(a, a), glm::dot(b, b), glm::dot(c, c)});
}

/**
 * @brief Holds mutable incidence lists during edge insertion, contraction and rotation.
 * @details Deleted faces have an invalid first corner. Indices stay stable during each pass.
 */
struct Sampling {
    /**
     * @brief Editable vertices, live or retired triangles, and incident triangle numbers.
     */
    std::vector<Vec>                points_;
    std::vector<Tri>                tris_;
    std::vector<std::vector<Index>> star_;

    /**
     * @brief Local target lengths and vertices on sharp ridges.
     */
    std::vector<double>        pitch_;
    std::vector<unsigned char> sharp_;

    /**
     * @brief Returns an incident triangle starting at the requested corner.
     * @param f Face index in the working array.
     * @param v Known corner of that face.
     * @return Rotated triangle in original cyclic order.
     */
    [[nodiscard]] Tri Ring(Index f, Index v) const {
        const auto [a, b, c] = tris_[f];
        return v == a ? Tri{a, b, c} : v == b ? Tri{b, c, a} : Tri{c, a, b};
    }

    /**
     * @brief Looks up a directed side in the current fans.
     * @param a Tail vertex.
     * @param b Tip vertex.
     * @return Face to the left or the invalid index.
     */
    [[nodiscard]] Index Left(Index a, Index b) const {
        for (auto f : star_[a]) {
            if (Ring(f, a)[1] == b) {
                return f;
            }
        }
        return UINT32_MAX;
    }

    /**
     * @brief Replaces one triangle and updates only the incident lists that changed.
     * @param f Face number or the next unused slot.
     * @param q New triangle, empty when removing the old one.
     */
    void Set(Index f, Tri q = {UINT32_MAX, 0, 0}) {
        if (f == tris_.size()) {
            tris_.push_back({UINT32_MAX, 0, 0});
        }
        const auto old = tris_[f];
        if (old[0] != UINT32_MAX) {
            for (auto v : old) {
                if (q[0] == UINT32_MAX || std::find(q.begin(), q.end(), v) == q.end()) {
                    std::erase(star_[v], f);
                }
            }
        }
        if (q[0] != UINT32_MAX) {
            for (auto v : q) {
                if (old[0] == UINT32_MAX || std::find(old.begin(), old.end(), v) == old.end()) {
                    star_[v].push_back(f);
                }
            }
        }
        tris_[f] = q;
    }

    /**
     * @brief Evaluates twice the signed vector area of a face.
     * @param q Three ordered vertex numbers.
     * @return Cross product before normalization.
     */
    [[nodiscard]] Vec Cross(Tri q) const {
        const auto [a, b, c] = q;
        return glm::cross(points_[b] - points_[a], points_[c] - points_[a]);
    }

    /**
     * @brief Sets the edge-length distribution using area-normalized curvature importance.
     * @param length Constant interval on a surface of uniform curvature.
     */
    void Size(double length) {
        const auto count = points_.size();
        pitch_.assign(count, length);
        sharp_.resize(count);
        std::vector<Vec>    normals(count);
        std::vector<double> area(count), curvature(count), positive;
        for (const auto& q : tris_) {
            const Vec n = Cross(q);
            for (auto v : q) {
                normals[v] += n;
                area[v] += glm::length(n);
            }
        }
        for (auto& n : normals) {
            const auto d = glm::length(n);
            if (d > 0) {
                n /= d;
            }
        }
        for (Index v = 0; v < count; ++v) {
            double bend = 0, total = 0;
            for (auto f : star_[v]) {
                const auto u = Ring(f, v)[1];
                bend += std::acos(std::clamp(glm::dot(normals[u], normals[v]), -1., 1.));
                total += glm::length(points_[u] - points_[v]);
            }
            if (total > 0) {
                curvature[v] = bend / total;
                if (curvature[v] > 1.e-12) {
                    positive.push_back(curvature[v]);
                }
            }
        }
        if (positive.empty()) {
            return;
        }

        /*
         * The upper quartile normalizes the field without letting a single
         * tiny edge determine spacing on all of the flatter regions.
         */
        const auto pivot = positive.begin() + (positive.size() - 1) * 3 / 4;
        std::nth_element(positive.begin(), pivot, positive.end());
        double total = 0, weighted = 0;
        for (Index v = 0; v < count; ++v) {
            const double k = std::min(4., curvature[v] / *pivot);
            curvature[v]   = 1. + 7. * k * k;
            total += area[v];
            weighted += area[v] * curvature[v];
        }
        for (Index v = 0; v < count; ++v) {
            pitch_[v] *= std::clamp(std::sqrt(weighted / (total * curvature[v])), .35, 3.);
        }
    }

    /**
     * @brief Splits a long edge and both incident faces in their existing winding.
     * @param f First face.
     * @param g Second face.
     * @param q First face starting at the shared side.
     */
    void Split(Index f, Index g, Tri q) {
        const auto [a, b, c] = q;
        const Index d = Ring(g, b)[2], m = Index(points_.size());
        points_.push_back(.5 * (points_[a] + points_[b]));
        pitch_.push_back(.5 * (pitch_[a] + pitch_[b]));
        sharp_.push_back(sharp_[a] && sharp_[b]);
        star_.emplace_back().reserve(6);
        Set(f, {c, a, m});
        Set(Index(tris_.size()), {b, c, m});
        Set(g, {d, b, m});
        Set(Index(tris_.size()), {a, d, m});
    }

    /**
     * @brief Tests the link and all surviving faces before contracting to the midpoint.
     * @param f First triangle to remove.
     * @param g Opposite triangle to remove.
     * @param q Triangle starting at the candidate edge.
     * @param limit Longest permitted new edge in model units.
     * @return True after contracting the edge without folding the surrounding fan.
     */
    bool Collapse(Index f, Index g, Tri q, double limit) {
        const auto [a, b, c] = q;
        const auto d         = Ring(g, b)[2];
        if (c == d || sharp_[a] || sharp_[b] || sharp_[c] || sharp_[d] || star_[c].size() <= 3 ||
            star_[d].size() <= 3) {
            return false;
        }
        const auto middle = .5 * (points_[a] + points_[b]);
        for (auto v : {a, b}) {
            for (auto i : star_[v]) {
                const auto ring = Ring(i, v);
                const auto u    = ring[1];
                if (glm::length(points_[u] - middle) > limit ||
                    (v == a && u != b && u != c && u != d && Left(b, u) != UINT32_MAX)) {
                    return false;
                }
                if (i == f || i == g) {
                    continue;
                }
                const auto x = points_[u], y = points_[ring[2]];
                if (!HasArea(middle, x, y) ||
                    glm::dot(Cross(ring), glm::cross(x - middle, y - middle)) <= 0) {
                    return false;
                }
            }
        }
        Set(f);
        Set(g);
        while (!star_[a].empty()) {
            const auto i    = star_[a].back();
            auto       face = tris_[i];
            std::replace(face.begin(), face.end(), a, b);
            Set(i, face);
        }
        points_[b] = middle;
        return true;
    }

    /**
     * @brief Reduces squared deviation from valence six while preventing duplicate edges.
     * @param f First face.
     * @param g Second face.
     * @param q First triangle starting at their common side.
     * @return Whether the other diagonal improves the fan degrees.
     */
    bool Flip(Index f, Index g, Tri q) {
        const auto [a, b, c] = q;
        const Index d        = Ring(g, b)[2];
        if (c == d || star_[a].size() <= 3 || star_[b].size() <= 3 ||
            star_[a].size() + star_[b].size() <= star_[c].size() + star_[d].size() + 2 ||
            Left(c, d) != UINT32_MAX) {
            return false;
        }
        const Tri left{d, c, a}, right{c, d, b};
        for (auto face : {left, right}) {
            const auto n = Cross(face);
            if (!HasArea(points_[face[0]], points_[face[1]], points_[face[2]]) ||
                glm::dot(n, Cross(q)) <= 0 || glm::dot(n, Cross(tris_[g])) <= 0) {
                return false;
            }
        }
        Set(f, left);
        Set(g, right);
        return true;
    }

    /**
     * @brief Relaxes each fan tangentially and intersects its normal with compatible source faces.
     * @param input Full resolution input.
     * @param faces Island face numbers.
     * @param boxes Source face bounds to filter false positives from a shared leaf.
     * @param tree Immutable index of the island's triangle bounds.
     */
    void Project(
        const Field&            input,
        std::span<const Index>  faces,
        std::span<const Bounds> boxes,
        const BoxTree&          tree) {
        std::vector<Vec> normals(points_.size());
        for (const auto& q : tris_) {
            if (q[0] != UINT32_MAX) {
                const auto n = Cross(q);
                for (auto v : q) {
                    normals[v] += n;
                }
            }
        }
        for (Index v = 0; v < points_.size(); ++v) {
            const double length = glm::length(normals[v]);
            if (!(length > 0)) {
                continue;
            }
            const auto n = normals[v] /= length;
            Vec        mean(0);
            for (auto f : star_[v]) {
                mean += points_[Ring(f, v)[1]];
            }
            mean /= double(star_[v].size());
            const auto p = mean + n * glm::dot(n, points_[v] - mean);
            if (std::all_of(star_[v].begin(), star_[v].end(), [&](Index f) {
                    const auto ring = Ring(f, v);
                    return HasArea(p, points_[ring[1]], points_[ring[2]]);
                })) {
                points_[v] = p;
            }
        }

        /*
         * A projection through a thin part must stay on its original side.
         * Restrict the search to overlapping faces facing the same direction.
         */
        const auto project = [&](Index v) {
            Bounds    bounds;
            const Vec p = points_[v], n = normals[v];
            bounds.Extend(p);
            for (auto f : star_[v]) {
                bounds.Extend(points_[Ring(f, v)[1]]);
            }
            const auto     radius   = glm::dot(bounds.high_ - bounds.low_, Vec(1));
            const auto     start    = p - n * radius;
            const auto     ray      = (p + n * radius) - start;
            constexpr auto kEpsilon = std::numeric_limits<double>::epsilon();
            double         best     = std::numeric_limits<double>::infinity();
            tree.Overlap(bounds, 0, [&](Index k) {
                if (!bounds.Overlaps(boxes[k])) {
                    return;
                }
                const Index  f         = faces[k];
                const auto   m         = input.normals_[f];
                const double alignment = glm::dot(n, m);
                if (!(alignment > 0)) {
                    return;
                }
                const auto vertex = [&](Index i) {
                    return input.points_[input.corners_[3 * f + i]];
                };
                const auto a = vertex(0), b = vertex(1), c = vertex(2);
                const auto denominator = glm::dot(m, ray);
                if (std::abs(denominator) <= kEpsilon) {
                    return;
                }
                const auto t = glm::dot(a - start, m) / denominator;
                if (!(t >= 0 && t <= 1)) {
                    return;
                }
                const Vec    hit      = start + ray * t;
                const double distance = glm::dot(hit - p, hit - p);
                if (!(distance < best)) {
                    return;
                }

                /*
                 * The three oriented subtriangles must each define a
                 * normal. A ray on a shared edge cannot select either
                 * of its incident faces through roundoff alone.
                 */
                const auto x = glm::cross(a - hit, b - hit), y = glm::cross(b - hit, c - hit),
                           z = glm::cross(c - hit, a - hit);
                if (glm::length(x) > kEpsilon && glm::length(y) > kEpsilon &&
                    glm::length(z) > kEpsilon && glm::dot(x, y) > 0 && glm::dot(x, z) > 0) {
                    points_[v] = hit;
                    best       = distance;
                }
            });
        };

        /*
         * Bounds read the current positions of neighboring vertices. Preserve
         * the original increasing-index dependencies while projecting vertices
         * of the same level in parallel. The closed fan visits every neighbor.
         */
        const auto count = points_.size();
        if (count < 4096 || Base::Concurrency() == 1) {
            for (Index v = 0; v < count; ++v) {
                if (!sharp_[v] && !star_[v].empty()) {
                    project(v);
                }
            }
            return;
        }
        std::vector<Index>              level(count);
        std::vector<std::vector<Index>> batches;
        for (Index v = 0; v < count; ++v) {
            if (sharp_[v] || star_[v].empty()) {
                continue;
            }
            Index wave = 0;
            for (auto f : star_[v]) {
                for (const auto u : tris_[f]) {
                    if (u < v) {
                        wave = std::max(wave, level[u]);
                    }
                }
            }
            if (wave == batches.size()) {
                batches.emplace_back();
            }
            batches[wave].push_back(v);
            level[v] = wave + 1;
        }
        for (const auto& batch : batches) {
            Base::ParallelFor(batch.size(), 96, [&](size_t i) { project(batch[i]); });
        }
    }
};
}

/**
 * @brief Redistributes an island with three split, contract, rotate, relax and project passes.
 * @param input Source geometry at original resolution.
 * @param faces Connected triangle IDs in traversal order.
 * @param length Equilateral reference edge length in model units.
 * @return True for an oriented sampling with complete adjacency.
 */
bool Atlas::Resample(const Field& input, std::span<const Index> faces, double length) {
    if (faces.empty() || !(length > 0) || !std::isfinite(length)) {
        return false;
    }
    Sampling            s;
    std::vector<Index>  remap(input.points_.size(), UINT32_MAX);
    std::vector<Bounds> boxes(faces.size());
    const auto          capacity = faces.size() + faces.size() / 2;
    s.tris_.reserve(capacity);
    s.points_.reserve(capacity / 2);
    s.star_.reserve(capacity / 2);
    for (Index i = 0; i < faces.size(); ++i) {
        Tri q;
        for (Index j = 0; j < 3; ++j) {
            const auto v = input.corners_[3 * faces[i] + j];
            const Vec  p = input.points_[v];
            if (remap[v] == UINT32_MAX) {
                remap[v] = Index(s.points_.size());
                s.points_.push_back(p);
                s.star_.emplace_back().reserve(8);
            }
            boxes[i].Extend(p);
            q[j] = remap[v];
        }
        s.Set(i, q);
    }
    BoxTree tree;
    tree.Build(boxes);
    s.Size(length);
    for (int pass = 0; pass < 3; ++pass) {
        for (int stage = 0; stage < 3; ++stage) {
            for (Index f = 0; f < s.tris_.size(); ++f) {
                const auto face = s.tris_[f];
                if (face[0] == UINT32_MAX) {
                    continue;
                }
                const bool last = f + 1 == s.tris_.size();
                for (auto v : face) {
                    const auto q        = s.Ring(f, v);
                    const auto u        = q[1];
                    double     interval = 0;

                    /*
                     * Rotations always inspect the other face. In the length
                     * passes most edges are untouched and need no fan search.
                     */
                    if (stage < 2) {
                        interval          = .5 * (s.pitch_[u] + s.pitch_[v]);
                        const double edge = glm::length(s.points_[u] - s.points_[v]);
                        if (stage == 0 ? !(edge > interval * 4. / 3.) : !(edge < .8 * interval)) {
                            continue;
                        }
                    }
                    const auto g = s.Left(u, v);
                    if (g == UINT32_MAX) {
                        return false;
                    }
                    if (stage == 0) {
                        if (s.tris_.size() > UINT32_MAX / 3 - 2) {
                            return false;
                        }
                        s.Split(f, g, q);
                        break;
                    }
                    if ((stage == 1 && s.Collapse(f, g, q, interval * 4. / 3.)) ||
                        (stage == 2 && s.Flip(f, g, q))) {
                        break;
                    }
                }
                if (last) {
                    break;
                }
            }
            if (pass == 0 && stage == 0) {
                for (Index f = 0; f < s.tris_.size(); ++f) {
                    for (auto v : s.tris_[f]) {
                        const auto u = s.Ring(f, v)[1], g = s.Left(u, v);
                        if (g == UINT32_MAX) {
                            return false;
                        }
                        if (f < g && glm::dot(
                                         glm::normalize(s.Cross(s.tris_[f])),
                                         glm::normalize(s.Cross(s.tris_[g]))) <= std::cos(sharp_)) {
                            s.sharp_[v] = s.sharp_[u] = 1;
                        }
                    }
                }
            }
        }
        s.Project(input, faces, boxes, tree);
    }

    /*
     * Compact only after the last edit. Retain the left face's cyclic
     * origin so that the first tangent direction is reproducible.
     */
    mesh_ = {};
    remap.resize(s.points_.size());
    for (Index v = 0; v < s.points_.size(); ++v) {
        if (!s.star_[v].empty()) {
            remap[v] = Index(mesh_.points_.size());
            mesh_.points_.push_back(s.points_[v]);
        }
    }
    for (const auto& q : s.tris_) {
        if (q[0] != UINT32_MAX) {
            for (auto v : {q[2], q[0], q[1]}) {
                mesh_.corners_.push_back(remap[v]);
            }
        }
    }
    return mesh_.Prepare(1, false, false, false);
}
}
