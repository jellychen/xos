/**
 * @file swept-sheet.cc
 * @brief Constructs and sews the two stations of an uncapped linear sweep.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "swept-sheet.h"

#include "held-kernel.h"
#include "plane-boundary.h"
#include "solid/affine/orthogonal.h"
#include "sweep-profile.h"
#include "solid/runtime/work-scope.h"
#include "solid/sketch/frame.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;
using Id    = HeldTopology::Id;
using Cycle = Detail::PlaneLoops::Cycle;

/**
 * @brief Reads one positive homogeneous pole.
 * @param pole Weighted coordinates.
 * @return Cartesian position.
 */
Point Position(glm::dvec4 pole) noexcept {
    return Point(pole) / pole.w;
}

/**
 * @brief Constructs the natural domain and both control rows in reference evaluation order.
 * @param curve One spatial generator at the initial station.
 * @param direction Normalized travel vector.
 * @param distance Positive travel length.
 * @return Bounded planar or rational tensor, empty if the basis is invalid.
 */
Surface Wall(const Curve& curve, Point direction, double distance) {
    const auto   poles = curve.Controls();
    const auto   a     = Position(poles.front());
    auto         axis  = Position(poles.back()) - a;
    const double width = glm::length(axis);
    const auto   delta = distance * direction;
    if (poles.size() == 2 && Detail::Unitize(axis) &&
        std::abs(glm::dot(axis, direction)) < 1.e-12) {
        const auto b      = a + width * axis;
        const auto linear = *Basis::Uniform(1);
        return Surface::Nurbs(Tensor{
            {linear, linear},
            {{a, 1.}, {b, 1.}, {a + delta, 1.}, {b + delta, 1.}}
        });
    }
    const auto vertical = Basis::Create(1, std::array{0., 0., distance, distance});
    if (!vertical) {
        return {};
    }
    Tensor net{
        {curve.Space(), *vertical},
        {}
    };
    net.controls_.reserve(poles.size() * 2);
    for (const auto shift : {Point(0.), delta}) {
        for (const auto p : poles) {
            net.controls_.emplace_back((Point(p) * (1. / p.w) + shift) * p.w, p.w);
        }
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Builds one free strip with consistently opposed uses of its interior generators.
 * @param input Pending shell and geometry ids.
 * @param count Number of faces in this chain.
 * @param first First vertex pair in the two station tables.
 * @param open True for two free terminal generators.
 */
void Connect(HeldTopology& input, Index count, Id first, bool open) {
    auto& shell = std::get<0>(input.regions_.front().shells_.emplace_back());
    shell.faces_.reserve(count);
    const Id begin = input.edges_.size();
    const Id size  = count + Id(open);
    for (Id i = 0; i < size; ++i) {
        const auto a = first + 2 * i;
        input.edges_.emplace_back(begin + i, std::array{a, a + 1});
    }
    for (Id i = 0; i < count; ++i) {
        const Id   next = i + 1 == size ? 0 : i + 1;
        const auto a = first + 2 * i, b = first + 2 * next;
        const Id   bottom = input.edges_.size(), top = bottom + 1;
        input.edges_.emplace_back(bottom, std::array{a, b});
        input.edges_.emplace_back(top, std::array{a + 1, b + 1});
        const Id face = input.faces_.size();
        shell.faces_.emplace_back(face, true);
        auto& record = input.faces_.emplace_back();
        record.first = face;
        record.second.emplace_back(Cycle{
            {   begin + i, false},
            {      bottom,  true},
            {begin + next,  true},
            {         top, false}
        });
    }
}
}

/**
 * @brief Creates the walls and one manifold strip per chain.
 * @param plane Initial sketch placement.
 * @param chains Directed profile chains.
 * @param direction Sweep direction.
 * @param length Positive displacement.
 * @return Complete candidate after incidence and separation checks.
 */
std::optional<SweptSheet> SweptSheet::Build(
    const PlaneForm&             plane,
    std::span<const SketchChain> chains,
    Point                        direction,
    double                       length) {
    auto normal = PlaneNormal(plane);
    if (WorkScope::Cancelled() || chains.empty() || chains.size() > 10000 || !(length >= 1.e-6) ||
        !std::isfinite(length) || !Detail::Unitize(normal) || !Detail::Unitize(direction)) {
        return {};
    }
    Detail::SweepProfile profile;
    if (!profile.Read(plane, chains)) {
        return {};
    }
    const auto&  chart     = profile.chart_;
    const double span      = glm::distance(chart.low_, chart.high_);
    const double magnitude = std::max(glm::length(chart.low_), glm::length(chart.high_)) + length;
    const double rounding  = 64. * std::numeric_limits<double>::epsilon() * magnitude;
    const double cosine    = std::abs(glm::dot(direction, normal));
    if (!(cosine * length > rounding && span > rounding)) {
        return {};
    }
    const double resolution = (rounding + profile.residual_) / cosine;
    if (!profile.Check(span / 1024., resolution) && !profile.Check(span / 65536., resolution)) {
        return {};
    }

    const auto   count = profile.curves_.size();
    HeldTopology input;
    input.regions_.emplace_back().shells_.reserve(chains.size());
    input.faces_.reserve(count);
    input.edges_.reserve(3 * count + chains.size());
    SweptSheet sheet;
    sheet.limit_  = profile.limit_ * cosine;
    sheet.origin_ = .5 * (chart.low_ + chart.high_ + length * direction);
    sheet.points_.reserve(2 * (count + chains.size()));
    sheet.faces_.reserve(count);
    sheet.sources_.reserve(count);
    const Point diagonal(1. / std::sqrt(3.));
    for (Index c = 0; c < chains.size(); ++c) {
        double      peak  = -std::numeric_limits<double>::infinity();
        const auto& chain = profile.chains_[c];
        const auto  first = sheet.points_.size();
        Connect(input, Index(chain.size()), first, profile.open_[c]);
        sheet.points_.resize(first + 2 * (chain.size() + profile.open_[c]));
        for (Index i = 0; i < chain.size(); ++i) {
            if (i % 64 == 0 && WorkScope::Cancelled()) {
                return {};
            }
            auto face = Wall(profile.curves_[chain[i].first], direction, length);
            if (!face) {
                return {};
            }
            const auto& poles = face.ControlNet()->controls_;
            const auto  width = poles.size() / 2;
            const auto  left  = first + 2 * i;
            const auto  right = i + 1 == chain.size() && !profile.open_[c] ? first : left + 2;
            const auto  a = Position(poles.front()), b = Position(poles[width - 1]);
            const auto  d = Position(poles[width]), end = Position(poles.back());
            const auto  corners =
                width == 2 ? Detail::PlaneBoundary(a, b, end, d) : std::array{a, b, end, d};
            /*
             * SmStitch orders equal-valence candidates by diagonal projection. A tie
             * at the running maximum appends, all other ties precede the earlier point.
             */
            const auto place = [&](std::size_t slot, Point candidate, bool joined) {
                const auto projected = glm::dot(diagonal, candidate);
                if (!joined) {
                    sheet.points_[slot] = candidate;
                } else {
                    auto& old         = sheet.points_[slot];
                    sheet.residual_   = std::max(sheet.residual_, glm::distance(old, candidate));
                    const auto before = glm::dot(diagonal, old);
                    if (projected < before || (projected == before && projected < peak)) {
                        old = candidate;
                    }
                }
                peak = std::max(peak, projected);
            };
            place(left + 1, corners[3], i != 0);
            place(left, corners[0], i != 0);
            place(right, corners[1], right == first);
            place(right + 1, corners[2], right == first);
            for (const auto side : {0u, 1u}) {
                sheet.residual_ = std::max(
                    {sheet.residual_,
                     glm::distance(sheet.points_[left + side], Position(poles[side * width])),
                     glm::distance(
                         sheet.points_[right + side], Position(poles[(side + 1) * width - 1]))});
            }
            sheet.faces_.push_back(std::move(face));
            sheet.sources_.emplace_back(c, chains[c].size() == 1 ? 0 : i);
        }
    }
    auto topology = Topology::Canonical(input);
    if (!topology || !topology->CheckStructure() || topology->LoopPlaces() != 4 * count ||
        topology->Vertices().Ids().size() != sheet.points_.size() ||
        !(sheet.residual_ <= rounding + profile.residual_ && sheet.residual_ < sheet.limit_)) {
        return {};
    }
    if (WorkScope::Cancelled()) {
        return {};
    }
    sheet.topology_ = std::move(*topology);
    return sheet;
}

/**
 * @brief Returns the common point of all incident walls.
 * @param vertex Local vertex number.
 * @return Its position or no value for a missing vertex.
 */
std::optional<Point> SweptSheet::VertexPoint(std::size_t vertex) const noexcept {
    const auto ids = topology_.Vertices().Ids();
    if (vertex >= ids.size()) {
        return {};
    }
    return points_[ids[vertex]];
}

/**
 * @brief Recovers the exact boundary spline in the stored direction.
 * @param edge Canonical edge number.
 * @return Spatial curve or no value for an invalid edge.
 */
std::optional<Curve> SweptSheet::EdgeCurve(std::size_t edge) const {
    const auto uses = topology_.EdgeUses(edge);
    if (!uses || uses->empty()) {
        return {};
    }
    const auto  use = uses->front();
    const auto& net = *faces_[use.x].ControlNet();
    if (!layout_.empty()) {
        const auto fixed = use.z % 2;
        const auto range = net.basis_[fixed].Range();
        return faces_[use.x].IsoCurve(fixed, use.z < 2 ? range.x : range.y);
    }
    if (use.z == 0 || use.z == 2) {
        const auto pair = *topology_.EdgeVertices(edge);
        return Curve::LineChecked(*VertexPoint(pair[0]), *VertexPoint(pair[1]));
    }
    const auto width = net.basis_[0].Count();
    return Curve::Create(
        net.basis_[0], std::span(net.controls_).subspan(use.z == 1 ? 0 : width, width));
}

/**
 * @brief Orders the extrusion levels before placing the base sketch.
 * @param plane Orthonormal source frame.
 * @param chains Open or closed chains.
 * @param start Signed initial offset.
 * @param end Signed terminal offset.
 * @return Independent strip set or no value on failure.
 */
std::optional<SweptSheet> HeldKernel::ExtrudeSheet(
    const PlaneForm&             plane,
    std::span<const SketchChain> chains,
    double                       start,
    double                       end) {
    auto direction = PlaneNormal(plane);
    if (!(std::abs(start) < 1.e7 && std::abs(end) < 1.e7) || !Detail::Unitize(direction)) {
        return {};
    }
    if (start > end) {
        std::swap(start, end);
    }
    auto base = plane;
    base.origin_ += start * direction;
    return SweptSheet::Build(base, chains, direction, end - start);
}

}
