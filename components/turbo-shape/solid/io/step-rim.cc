/**
 * @file step-rim.cc
 * @brief Refines analytic rim uses and their incident caps without replacing the curves.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "step-rim.h"

#include "solid/surface/cylinder.h"

#include <algorithm>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief One full turn and the angular noise allowed for corresponding stations.
 */
constexpr double kTurn = 2. * std::numbers::pi;
constexpr double kSnap = 1e-12;

/**
 * @brief Restricts an original rational arc to the ordered stations of a split.
 * @param space Resolver for the original circle placement.
 * @param chain Ordered vertices and source circle.
 * @param points Shared vertex table.
 * @param curves Original edges and newly emitted subedges.
 * @param index Position of the arc to replace.
 * @return False if the requested traversal does not lie on the original curve.
 */
bool Divide(
    const StepSpace&            space,
    const RimChain&             chain,
    std::span<const glm::dvec3> points,
    std::vector<CurveEdge>&     curves,
    std::size_t                 index) {
    auto       arc     = std::move(curves[index]);
    const bool reverse = arc.vertices_.x != chain.front().x;
    const auto last    = chain.size() - 1;
    const auto node    = [&](std::size_t i) { return chain[reverse ? last - i : i].x; };
    const auto edge    = [&](std::size_t i) { return chain[reverse ? last - 1 - i : i].y; };
    PlaneForm  frame;
    double     radius;
    if (arc.vertices_ != glm::uvec2(node(0), node(last)) ||
        !space.Circle(chain.back().y, frame, radius)) {
        return false;
    }
    for (std::size_t i = 1; i < last; ++i) {
        auto u = RimParameter(frame, points[node(i)]);
        if (!u) {
            return false;
        }
        const auto range = arc.curve_.Space().Range();
        if (*u < range.x) {
            *u += 4.;
        }
        auto pieces = arc.curve_.Split(*u);
        if (!pieces) {
            return false;
        }
        curves.push_back({
            {node(i - 1), node(i)},
            std::move(pieces->first), edge(i - 1)
        });
        arc.curve_ = std::move(pieces->second);
    }
    curves[index] = {
        {node(last - 1), node(last)},
        std::move(arc.curve_), edge(last - 1)
    };
    return true;
}
}

/**
 * @brief Checks that original arc vertices visit the rim once in order.
 * @param space Source circle evaluator.
 * @param axis Wall traversal axis.
 * @param points Candidate vertices.
 * @return False for noncircular, collapsed or unordered rings.
 */
bool StepRim::Measure(
    const StepSpace&            space,
    const glm::dvec3&           axis,
    std::span<const glm::dvec3> points) {
    if (edges_.size() < 2 || vertices_.size() != edges_.size() + 1 ||
        circles_.size() != edges_.size() || vertices_.front() != vertices_.back() ||
        !space.Circle(circles_.front(), frame_, radius_)) {
        return false;
    }
    frame_.du_ = glm::normalize(points[vertices_.front()] - frame_.origin_);
    frame_.dv_ = glm::cross(axis, frame_.du_);
    angles_.reserve(vertices_.size());
    angles_.push_back(0.);
    for (std::size_t i = 1; i < edges_.size(); ++i) {
        const auto delta = points[vertices_[i]] - frame_.origin_;
        auto       angle = std::atan2(glm::dot(delta, frame_.dv_), glm::dot(delta, frame_.du_));
        if (angle < 0.) {
            angle += kTurn;
        }
        if (!(angle > angles_.back() + kSnap && angle < kTurn - kSnap)) {
            return false;
        }
        angles_.push_back(angle);
    }
    angles_.push_back(kTurn);
    return true;
}

/**
 * @brief Keeps every existing vertex and adds only missing angular stations.
 * @param stations Shared sorted angular grid.
 * @param keys One new identity per inserted vertex.
 * @param points Extended position table.
 * @param cuts Split chains to apply after both incident faces are known.
 * @return False on ambiguous angular order or conflicting split requests.
 */
bool StepRim::Refine(
    std::span<const double>   stations,
    std::span<const unsigned> keys,
    std::vector<glm::dvec3>&  points,
    RimCuts&                  cuts) {
    if (stations.size() != vertices_.size() + keys.size() ||
        points.size() + keys.size() > (1u << 20)) {
        return false;
    }
    std::vector<unsigned> vertices, edges;
    vertices.reserve(stations.size());
    edges.reserve(stations.size() - 1);
    std::size_t inserted = 0;
    for (std::size_t i = 0; i < edges_.size(); ++i) {
        vertices.push_back(vertices_[i]);
        edges.push_back(edges_[i]);
        const auto end = angles_[i + 1];
        RimChain   chain;
        while (vertices.size() < stations.size() && stations[vertices.size()] < end - kSnap) {
            if (inserted >= keys.size()) {
                return false;
            }
            if (chain.empty()) {
                chain.emplace_back(vertices_[i], edges_[i]);
            }
            const auto u    = stations[vertices.size()];
            const auto next = keys[inserted++];
            vertices.push_back(unsigned(points.size()));
            edges.push_back(next);
            chain.emplace_back(vertices.back(), next);
            points.push_back(
                frame_.origin_ + radius_ * (std::cos(u) * frame_.du_ + std::sin(u) * frame_.dv_));
        }
        if (vertices.size() >= stations.size() ||
            std::abs(stations[vertices.size()] - end) > kSnap) {
            return false;
        }
        if (!chain.empty()) {
            chain.emplace_back(vertices_[i + 1], circles_[i]);
            if (!cuts.emplace(edges_[i], std::move(chain)).second) {
                return false;
            }
        }
    }
    vertices.push_back(vertices_.back());
    vertices_.swap(vertices);
    edges_.swap(edges);
    return inserted == keys.size();
}

/**
 * @brief Applies planned subdivisions to both the spatial curve and opposite planar loop.
 * @param space Circle frame decoder.
 * @param cuts Nonempty per-edge subdivision plans.
 * @param points All shared vertices.
 * @param curves Complete spatial curve array.
 * @param faces Planar caps and wall charts.
 * @param ids Ordered edge identifiers for each face.
 * @return True after consuming every split on exactly one planar neighbor.
 */
bool ApplyRimCuts(
    const StepSpace&                 space,
    const RimCuts&                   cuts,
    std::span<const glm::dvec3>      points,
    std::vector<CurveEdge>&          curves,
    std::span<PlanarFace>            faces,
    std::span<std::vector<unsigned>> ids) {
    if (faces.size() != ids.size()) {
        return false;
    }
    std::size_t divided = 0, updated = 0;
    const auto  original = curves.size();
    for (std::size_t i = 0; i < original; ++i) {
        if (const auto it = cuts.find(curves[i].id_); it != cuts.end()) {
            if (!Divide(space, it->second, points, curves, i)) {
                return false;
            }
            ++divided;
        }
    }
    for (std::size_t i = 0; i < faces.size(); ++i) {
        auto& face = faces[i];
        if (!face.plane_ ||
            std::ranges::none_of(ids[i], [&](auto id) { return cuts.contains(id); })) {
            continue;
        }
        std::vector<unsigned> keys;
        std::size_t           offset = 0;
        for (std::size_t j = 0; j <= face.holes_.size(); ++j) {
            auto&                 ring = j ? face.holes_[j - 1] : face.outer_;
            std::vector<unsigned> vertices;
            for (const auto start : ring) {
                if (offset == ids[i].size()) {
                    return false;
                }
                const auto key = ids[i][offset++];
                const auto it  = cuts.find(key);
                if (it == cuts.end()) {
                    vertices.push_back(start);
                    keys.push_back(key);
                    continue;
                }
                const auto& chain   = it->second;
                const auto  last    = chain.size() - 1;
                const bool  forward = start == chain.front().x;
                if ((!forward && start != chain.back().x) || keys.size() + last > 4096) {
                    return false;
                }
                for (std::size_t k = 0; k < last; ++k) {
                    vertices.push_back(chain[forward ? k : last - k].x);
                    keys.push_back(chain[forward ? k : last - 1 - k].y);
                }
                ++updated;
            }
            ring.swap(vertices);
        }
        ids[i].swap(keys);
    }
    return divided == cuts.size() && updated == cuts.size();
}
}

}
