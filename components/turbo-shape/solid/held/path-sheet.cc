/**
 * @file path-sheet.cc
 * @brief Builds connected uncapped walls from a placed sketch and a spatial trajectory.
 * @details Adapted from SMLib CreateCurveSweep and SolidCraft surfaces.rs. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "held-kernel.h"
#include "loft-walls.h"
#include "sheet-route.h"

#include "solid/nurbs/homogeneous.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;
using Id    = HeldTopology::Id;

/**
 * @brief Indexes one open strip or a tube modulo the number of section vertices.
 */
struct Strip {
    /**
     * @brief First vertex, first edge, section width, station count and closure.
     */
    Id   base_, edges_, width_, rows_;
    bool open_;

    /**
     * @brief Finds the two section edges and two rails in natural chart order.
     * @param i Generator within the chain.
     * @param j Path span.
     * @param follow Whether the path runs along U.
     * @return Edges on U min, V min, U max and V max.
     */
    std::array<Id, 4> Sides(Id i, Id j, bool follow) const {
        const auto n   = width_ + open_;
        const auto low = edges_ + j * width_ + i, high = low + width_;
        const auto rails = edges_ + rows_ * width_ + j * n;
        const auto left = rails + i, right = rails + (i + 1) % n;
        return follow ? std::array{low, left, high, right} : std::array{left, low, right, high};
    }

    /**
     * @brief Allocates every edge once, oriented along its increasing parameter.
     * @param input Candidate topology containing any earlier chains.
     */
    void Connect(HeldTopology& input) const {
        const auto n = width_ + open_;
        for (Id row = 0; row < rows_; ++row) {
            const auto start = base_ + row * n;
            for (Id i = 0; i < width_; ++i) {
                input.edges_.emplace_back(
                    input.edges_.size(), std::array{start + i, start + (i + 1) % n});
            }
        }
        for (Id i = 0; i < (rows_ - 1) * n; ++i) {
            input.edges_.emplace_back(input.edges_.size(), std::array{base_ + i, base_ + i + n});
        }
    }
};

/**
 * @brief Reconciles four clamped corner positions against already accepted incident walls.
 * @param surface Tensor in original parameter order.
 * @param sides Edges starting on the lower U side.
 * @param input Candidate spatial incidence.
 * @param points Native point table, with uninitialized slots marked by a nonfinite X.
 * @param gap Receives the maximum joining residual.
 * @param maximum Running largest diagonal projection for closed loft stitching.
 * @return True for finite corners and noncollapsed edges.
 */
bool JoinWall(
    const Surface&           surface,
    const std::array<Id, 4>& sides,
    const HeldTopology&      input,
    std::vector<Point>&      points,
    double&                  gap,
    double*                  maximum = nullptr) {
    const auto&      net   = *surface.ControlNet();
    const auto&      poles = net.controls_;
    const auto       width = net.basis_[0].Count();
    const std::array offsets{poles.size() - width, std::size_t(0), width - 1, poles.size() - 1};
    for (unsigned i = 0; i < 4; ++i) {
        const auto h = poles[offsets[i]];
        const auto p = Point(h) / h.w;
        if (!Detail::Finite(p)) {
            return false;
        }
        auto& vertex = points[input.edges_[sides[i]].second[i == 0 || i == 3]];
        if (std::isfinite(vertex.x)) {
            gap = std::max(gap, glm::distance(vertex, p));
        } else {
            vertex = p;
        }
        if (maximum) {
            // SmStitch inserts ties before equal keys, except when appending at the maximum.
            const double scale = 1. / std::sqrt(3.);
            const auto   key   = [&](Point q) { return q.x * scale + q.y * scale + q.z * scale; };
            const double next  = key(p);
            if (next < key(vertex) || (next == key(vertex) && next < *maximum)) {
                vertex = p;
            }
            *maximum = std::max(*maximum, next);
        }
    }
    for (const auto id : sides) {
        const auto& pair = input.edges_[id].second;
        if (!(glm::distance(points[pair[0]], points[pair[1]]) > gap)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Confirms opposite uses on all shared edges and simple boundary cycles.
 * @param top Checked incidence table.
 * @return True when each boundary vertex has degree two and each shared use has a mate.
 */
bool StripBoundary(const Topology& top) {
    std::vector<unsigned char> degree(top.Vertices().Ids().size());
    for (Index i = 0; i < top.Edges().Ids().size(); ++i) {
        const auto uses = *top.EdgeUses(i);
        if (uses.size() == 1) {
            const auto ends = *top.EdgeVertices(i);
            for (auto v : ends) {
                if (++degree[v] > 2) {
                    return false;
                }
            }
        } else if (
            uses.size() != 2 || uses[0].x == uses[1].x ||
            std::get<0>(top.FaceLoops(uses[0].x)->front())[uses[0].z].second ==
                std::get<0>(top.FaceLoops(uses[1].x)->front())[uses[1].z].second) {
            return false;
        }
    }
    return std::ranges::find(degree, 1) == degree.end();
}
}

/**
 * @brief Interpolates corresponding sketch chains without adding end caps.
 * @param sections Two through fifty parallel, consistently ordered planar profiles.
 * @param degree Degree across the profiles, one through three, limited by their count.
 * @return Oriented sheet with shared edges or no value for ambiguous or folded walls.
 */
std::optional<SweptSheet> HeldKernel::LoftSheet(
    std::span<const LoftProfile> sections,
    unsigned                     degree) {
    Detail::LoftWalls walls;
    if (!walls.Build(sections, degree)) {
        return {};
    }
    const auto   width = walls.sources_.size();
    const auto   count = walls.faces_.size();
    const Strip  strip{0, 0, width, count / width + 1, !walls.closed_};
    HeldTopology input;
    input.faces_.reserve(count);
    input.edges_.reserve(strip.rows_ * width + (strip.rows_ - 1) * (width + strip.open_));
    strip.Connect(input);
    auto& shell = std::get<0>(input.regions_.emplace_back().shells_.emplace_back());
    shell.faces_.reserve(count);
    SweptSheet result;
    result.path_in_u_ = true;
    result.loft_      = true;
    result.limit_     = std::numeric_limits<double>::max();
    result.layout_.reserve(count);
    result.faces_ = std::move(walls.faces_);
    result.sources_.reserve(count);
    result.points_.resize(
        strip.rows_ * (width + strip.open_), Point(std::numeric_limits<double>::quiet_NaN()));
    Point  low(std::numeric_limits<double>::max()), high = -low;
    double maximum = -std::numeric_limits<double>::max();
    for (Index f = 0; f < count; ++f) {
        const auto  sides = strip.Sides(f % width, f / width, true);
        const auto& face  = result.faces_[f];
        if (WorkScope::Cancelled() ||
            !JoinWall(
                face,
                sides,
                input,
                result.points_,
                result.residual_,
                walls.closed_ ? &maximum : nullptr) ||
            result.residual_ > walls.tolerance_) {
            return {};
        }
        auto& entry = input.faces_.emplace_back();
        entry.first = f;
        entry.second.emplace_back(Detail::SweepProfile::Cycle{
            {sides[0], false},
            {sides[1],  true},
            {sides[2],  true},
            {sides[3], false}
        });
        shell.faces_.emplace_back(f, true);
        result.sources_.emplace_back(0, walls.sources_[f % width]);
        result.layout_.emplace_back(f / width, f % width);
        for (const auto h : face.ControlNet()->controls_) {
            const auto p = Point(h) / h.w;
            low          = glm::min(low, p);
            high         = glm::max(high, p);
        }
    }
    auto top = Topology::Canonical(input);
    if (!top || !top->IsSheet() || !top->CheckStructure() || top->LoopPlaces() != 4 * count ||
        top->Vertices().Ids().size() != result.points_.size() ||
        !std::ranges::is_sorted(top->Faces().Ids()) || !StripBoundary(*top) ||
        WorkScope::Cancelled()) {
        return {};
    }
    result.origin_   = .5 * low + .5 * high;
    result.topology_ = std::move(*top);
    return result;
}

/**
 * @brief Builds the shared station grid of each chain and publishes it after validation.
 * @param plane Initial profile frame.
 * @param chains Open or closed sketch chains.
 * @param path Clamped path curves.
 * @param frame Translation or following transport.
 * @return All checked walls or no value if a sweep cannot be certified.
 */
std::optional<SweptSheet> HeldKernel::SweepSheet(
    const PlaneForm&             plane,
    std::span<const SketchChain> chains,
    std::span<const Curve>       path,
    SweepFrame                   frame) {
    Detail::SweepProfile sketch;
    Detail::SheetRoute   route;
    if (path.empty() || path.size() > 1000 || !sketch.Read(plane, chains) ||
        !route.Read(sketch, path, frame)) {
        return {};
    }
    std::size_t width = 0;
    for (const auto& chain : sketch.chains_) {
        width += chain.size();
    }
    const auto   faces    = path.size() * width;
    const auto   rows     = path.size() + 1;
    const auto   vertices = width + std::ranges::count(sketch.open_, 1);
    HeldTopology input;
    auto&        shells = input.regions_.emplace_back().shells_;
    shells.reserve(chains.size());
    input.faces_.reserve(faces);
    input.edges_.reserve(rows * width + path.size() * vertices);
    SweptSheet result;
    result.path_in_u_ = route.follow_;
    result.limit_     = route.limit_;
    result.stretch_   = route.stretch_;
    result.faces_.reserve(faces);
    result.layout_.reserve(faces);
    result.sources_.reserve(faces);
    result.points_.reserve(rows * vertices);
    Point low(std::numeric_limits<double>::max()), high = -low;
    for (Index c = 0; c < chains.size(); ++c) {
        const auto& parts  = sketch.chains_[c];
        const auto  root   = sketch.curves_[parts.front().first].Controls().front();
        const auto  origin = Point(root) / root.w;
        const Strip strip{
            result.points_.size(), input.edges_.size(), parts.size(), rows, sketch.open_[c] != 0};
        result.points_.resize(
            strip.base_ + rows * (strip.width_ + strip.open_),
            Point(std::numeric_limits<double>::quiet_NaN()));
        strip.Connect(input);
        auto& shell = std::get<0>(shells.emplace_back());
        shell.faces_.reserve(parts.size() * path.size());
        for (Index j = 0; j < path.size(); ++j) {
            for (Index i = 0; i < parts.size(); ++i) {
                if (WorkScope::Cancelled()) {
                    return {};
                }
                const auto  generator = parts[i].first;
                const auto& source    = sketch.curves_[generator];
                auto        wall =
                    route.maps_.empty()
                               ? route.rails_[j].Wall(source, origin, path[j].Space(), route.follow_)
                               : route.Mitre(source, j);
                const auto sides = strip.Sides(i, j, route.follow_);
                if (!wall || !JoinWall(wall, sides, input, result.points_, result.residual_) ||
                    result.residual_ > route.tolerance_) {
                    return {};
                }
                for (const auto h : wall.ControlNet()->controls_) {
                    const auto p = Point(h) / h.w;
                    low          = glm::min(low, p);
                    high         = glm::max(high, p);
                }
                const Id id     = input.faces_.size();
                auto&    record = input.faces_.emplace_back();
                record.first    = id;
                record.second.emplace_back(Detail::SweepProfile::Cycle{
                    {sides[0], false},
                    {sides[1],  true},
                    {sides[2],  true},
                    {sides[3], false}
                });
                shell.faces_.emplace_back(id, true);
                result.faces_.push_back(std::move(wall));
                result.sources_.emplace_back(
                    c, chains[c].size() == 1 ? 0 : generator - parts.front().first);
                result.layout_.emplace_back(j, generator);
            }
        }
    }
    auto topology = Topology::Canonical(input);
    if (!topology || !topology->CheckStructure() || topology->LoopPlaces() != 4 * faces ||
        topology->Vertices().Ids().size() != result.points_.size() ||
        !std::ranges::is_sorted(topology->Faces().Ids()) || !StripBoundary(*topology) ||
        !(result.residual_ < result.limit_) || WorkScope::Cancelled()) {
        return {};
    }
    result.origin_   = .5 * low + .5 * high;
    result.topology_ = std::move(*topology);
    return result;
}

/**
 * @brief Converts a point path to exact spans and applies the selected transport.
 * @param plane Initial profile coordinates.
 * @param chains Sketch sources.
 * @param path Traversal-ordered explicit or interpolated spans.
 * @param frame Translation or following transport.
 * @return Candidate swept sheet or no value for an invalid path.
 */
std::optional<SweptSheet> HeldKernel::SweepSheet(
    const PlaneForm&             plane,
    std::span<const SketchChain> chains,
    std::span<const PointPiece>  path,
    SweepFrame                   frame) {
    if (path.empty() || path.size() > 1000 || WorkScope::Cancelled()) {
        return {};
    }
    const auto curves = PathCurves(path);
    return SweepSheet(plane, chains, curves, frame);
}

}
