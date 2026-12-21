/**
 * @file prism.cc
 * @brief Builds exact trimmed caps and wall planes from one validated polygonal sketch.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "section.h"
#include "solid/topo/body-data.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Index          = std::uint32_t;
constexpr auto kNone = std::numeric_limits<Index>::max();

/**
 * @brief Appends an edge occurrence to the active loop and pairs it with its opposite.
 * @param shell Candidate with all undirected edge slots allocated.
 * @param vertex Start vertex.
 * @param edge Undirected edge index.
 * @param uv Native coordinate on the supporting plane.
 */
void AddUse(Boundary& shell, Index vertex, Index edge, glm::dvec2 uv) {
    auto&       pair = shell.edges_[edge];
    const auto& loop = shell.loops_.back();
    const auto  id   = Index(shell.uses_.size());
    const auto  next = id + 1 == loop.first_ + loop.size_ ? loop.first_ : id + 1;
    shell.uses_.push_back({vertex, edge, Index(shell.loops_.size() - 1), next, pair.x, uv});
    if (pair.x == kNone) {
        pair.x = id;
    } else {
        pair.y                    = id;
        shell.uses_[pair.x].twin_ = id;
    }
}

/**
 * @brief Appends a cap preserving each hole as a distinct loop with opposite winding.
 * @param body Candidate with both vertex layers already placed.
 * @param origin Origin of the cap plane.
 * @param top Whether to use the positive sketch normal.
 */
void Cap(BodyData& body, const glm::dvec3& origin, bool top) {
    auto&           shell = body.shell_;
    const auto&     s     = *body.section_;
    const Index     base  = top ? Index(s.points_.size()) : 0;
    const auto      rings = Index(s.offsets_.size() - 1);
    const PlaneForm plane{origin, s.frame_.du_, top ? s.frame_.dv_ : -s.frame_.dv_};
    shell.faces_.push_back({plane, Index(shell.loops_.size()), rings});
    for (Index l = 0; l < rings; ++l) {
        const auto first = s.offsets_[l], end = s.offsets_[l + 1];
        shell.loops_.push_back({Index(top), Index(shell.uses_.size()), end - first});
        for (Index j = 0; j < end - first; ++j) {
            const auto edge = top ? first + j : end - j - 1;
            const auto v    = top ? edge : s.next_[edge];
            auto       uv   = s.points_[v];
            if (!top) {
                uv.y = -uv.y;
            }
            AddUse(shell, base + v, base + edge, uv);
        }
    }
    for (const auto t : s.fill_) {
        body.triangles_.push_back(top ? t + base : glm::uvec3(t.z, t.y, t.x));
        body.labels_.push_back(Index(top));
    }
}

/**
 * @brief Connects corresponding directed trim edges by outward-facing planar walls.
 * @param body Candidate with both oriented caps in place.
 */
void Walls(BodyData& body) {
    auto&       shell = body.shell_;
    const auto& s     = *body.section_;
    const auto  n     = Index(s.points_.size());
    const auto  rise  = s.normal_ * std::abs(body.height_);
    for (Index i = 0; i < n; ++i) {
        const auto j     = s.next_[i];
        const auto a     = shell.vertices_[i];
        const auto delta = s.points_[j] - s.points_[i];
        const auto run   = s.frame_.du_ * delta.x + s.frame_.dv_ * delta.y;
        shell.faces_.push_back({
            {a, run, rise},
            Index(shell.loops_.size()), 1
        });
        shell.loops_.push_back({i + 2, Index(shell.uses_.size()), 4});
        AddUse(shell, i, i, {0., 0.});
        AddUse(shell, j, 2 * n + j, {1., 0.});
        AddUse(shell, n + j, n + i, {1., 1.});
        AddUse(shell, n + i, 2 * n + i, {0., 1.});
        body.triangles_.emplace_back(i, j, n + j);
        body.triangles_.emplace_back(i, n + j, n + i);
        body.labels_.insert(body.labels_.end(), 2, i + 2);
    }
}

/**
 * @brief Checks the spatial accuracy of both layers against local shape clearance.
 * @param body Candidate with all world vertices.
 * @return True if recovered profile and height coordinates remain distinct and accurate.
 */
bool Resolved(const BodyData& body) noexcept {
    const auto&  s      = *body.section_;
    const auto&  frame  = s.frame_;
    const auto   n      = s.points_.size();
    const auto   height = std::abs(body.height_);
    const double limit  = std::min(
        .125 * std::min(s.clearance_, height),
        1e-10 * std::min(height, glm::length(s.high_ - s.low_)));
    for (std::size_t i = 0; i < n; ++i) {
        const auto a      = body.shell_.vertices_[i] - frame.origin_;
        const auto b      = body.shell_.vertices_[i + n] - frame.origin_;
        const auto coords = [&](const glm::dvec3& p, double z) {
            const glm::dvec3 r{
                glm::dot(p, frame.du_) - s.points_[i].x,
                glm::dot(p, frame.dv_) - s.points_[i].y,
                glm::dot(p, s.normal_) - z};
            return glm::length(r) <= limit;
        };
        if (!coords(a, std::min(0., body.height_)) || !coords(b, std::max(0., body.height_))) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Creates a single material shell for the signed perpendicular sweep.
 * @param data Candidate with prepared section data.
 * @param height Nonzero signed displacement.
 * @return Status after geometry, topology and characteristic checks.
 */
BodyStatus SweepSection(BodyData& data, double height) {
    if (!std::isfinite(height) || height == 0.) {
        return BodyStatus::INVALID_HEIGHT;
    }
    const auto& s     = *data.section_;
    const auto& frame = s.frame_;
    const auto  depth = std::abs(height);
    data.height_      = height;
    data.sketch_face_ = height > 0. ? 0 : 1;
    data.area_        = 2. * s.area_ + s.perimeter_ * depth;
    data.volume_      = s.area_ * depth;
    data.centroid_    = frame.origin_ + (frame.du_ * s.centroid_.x + frame.dv_ * s.centroid_.y +
                                      s.normal_ * (.5 * height));
    if (!(depth > s.epsilon_ && depth < 1e70 && std::isfinite(data.area_) &&
          std::isfinite(data.volume_) && std::isfinite(glm::length(data.centroid_)))) {
        return BodyStatus::PRECISION;
    }
    auto&      shell = data.shell_;
    const auto n = s.points_.size(), rings = s.offsets_.size() - 1;
    const auto low  = frame.origin_ + s.normal_ * std::min(height, 0.);
    const auto high = frame.origin_ + s.normal_ * std::max(height, 0.);
    shell.vertices_.resize(2 * n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto xy          = frame.du_ * s.points_[i].x + frame.dv_ * s.points_[i].y;
        shell.vertices_[i]     = low + xy;
        shell.vertices_[i + n] = high + xy;
    }
    if (!Resolved(data)) {
        return BodyStatus::PRECISION;
    }

    /*
     * All array sizes follow from ring and edge counts, including two uses for each edge.
     */
    shell.edges_.assign(3 * n, glm::uvec2(kNone));
    shell.uses_.reserve(6 * n);
    shell.loops_.reserve(2 * rings + n);
    shell.faces_.reserve(n + 2);
    data.triangles_.reserve(2 * (s.fill_.size() + n));
    data.labels_.reserve(2 * (s.fill_.size() + n));
    Cap(data, low, false);
    Cap(data, high, true);
    Walls(data);

    /*
     * A face with h holes contributes 1-h to the Euler characteristic.
     */
    if (!shell.IsClosedManifold() ||
        shell.vertices_.size() + 2 * shell.faces_.size() + 2 * (rings - 1) !=
            shell.edges_.size() + shell.loops_.size() + 2) {
        return BodyStatus::TOPOLOGY;
    }
    return BodyStatus::SUCCESS;
}
}

/**
 * @brief Validates and sweeps a sketch without borrowing input storage after return.
 * @param region Sketch with one exterior and optional holes.
 * @param height Signed perpendicular displacement.
 * @return A complete immutable body or a diagnostic.
 */
Body Extrude(const Region& region, double height) {
    if (!std::isfinite(height) || height == 0.) {
        return Body(BodyStatus::INVALID_HEIGHT);
    }
    auto       section = std::make_shared<Detail::Section>();
    const auto status  = Detail::PrepareSection(region, *section);
    if (status != BodyStatus::SUCCESS) {
        return Body(status);
    }
    auto body         = std::make_shared<Detail::BodyData>();
    body->section_    = std::move(section);
    const auto result = Detail::SweepSection(*body, height);
    return result == BodyStatus::SUCCESS ? Body(std::move(body)) : Body(result);
}

/**
 * @brief Constructs a rectangle and sweeps it from the supplied minimum corner.
 * @param size Finite positive dimensions.
 * @param origin Minimum world coordinates.
 * @return A closed box or failure.
 */
Body Box(const glm::dvec3& size, const glm::dvec3& origin) {
    if (!(size.x > 0. && size.y > 0. && size.z > 0.)) {
        return {};
    }
    Region sketch;
    sketch.outer_ = {
        {    0.,     0.},
        {size.x,     0.},
        {size.x, size.y},
        {    0., size.y}
    };
    sketch.frame_.origin_ = origin;
    return Extrude(sketch, size.z);
}

}
