/**
 * @file revolved-sheet.cc
 * @brief Connects rational rotational faces through shared parallels, meridians and poles.
 * @details Adapted from SolidCraft surfaces.rs and NVIDIA SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "held-kernel.h"
#include "turn-profile.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Index = std::uint32_t;
using Point = glm::dvec3;
using Id    = HeldTopology::Id;

/**
 * @brief One shared profile node, with a collapsed circle at an axis endpoint.
 */
struct Station {
    /**
     * @brief Vertices at the first and second meridians, and their connecting arcs.
     */
    glm::uvec2 vertices_{}, arcs_{UINT32_MAX};
};

/**
 * @brief Places the original sketch at the first meridian of a directed sweep.
 * @param plane Source placement.
 * @param origin Axis base.
 * @param axis Unit turning direction selected from the chain side.
 * @param start Initial rotation in radians.
 * @return Rotated orthonormal sketch placement.
 */
PlaneForm RotateFrame(const PlaneForm& plane, Point origin, Point axis, double start) {
    const auto c = std::cos(start), s = std::sin(start);
    const auto rotate = [&](Point p, Point center) {
        const auto v = p - center;
        return center + v * c + glm::cross(axis, v) * s + axis * (glm::dot(axis, v) * (1. - c));
    };
    return {
        rotate(plane.origin_, origin), rotate(plane.du_, Point(0.)), rotate(plane.dv_, Point(0.))};
}

/**
 * @brief Obtains the four clamped corners, starting at the angular origin.
 * @param face One rectangular tensor support.
 * @return Bottom left, bottom right, top right and top left positions.
 */
std::array<Point, 4> Corners(const Surface& face) {
    const auto& net   = *face.ControlNet();
    const auto& p     = net.controls_;
    const auto  width = net.basis_[0].Count();
    const auto  point = [](glm::dvec4 q) { return Point(q) / q.w; };
    return {point(p.front()), point(p[width - 1]), point(p.back()), point(p[p.size() - width])};
}
}

namespace Detail {
/**
 * @brief Builds private boundary tables before publishing an immutable rotational sheet.
 */
struct TurningBuilder {
    /**
     * @brief Validated sketch, prospective region graph and independently owned geometry.
     */
    const TurnProfile& profile_;
    HeldTopology       input_;
    RevolvedSheet      result_;
    /**
     * @brief Right-handed rotation axis of the current connected chain.
     */
    Point direction_{};

    /**
     * @brief Preallocates the tables for the number of meridians and angular charts.
     * @param profile Classified source, borrowed for the duration of construction.
     */
    explicit TurningBuilder(const TurnProfile& profile) : profile_(profile) {
        auto& sheet      = result_;
        sheet.origin_    = profile.center_;
        sheet.radius_    = profile.radius_;
        sheet.limit_     = profile.sketch_.limit_;
        sheet.panels_    = profile.full_ ? 2u : 1u;
        sheet.angle_     = profile.degrees_ * std::numbers::pi / (180. * sheet.panels_);
        sheet.closed_    = true;
        const auto count = profile.sketch_.curves_.size() * sheet.panels_;
        input_.regions_.resize(profile.regions_);
        /*
         * Reserve the outer shell of each bounded region before handling
         * its children. A nested sketch can precede its container.
         */
        for (unsigned i = 1; i < profile.regions_; ++i) {
            input_.regions_[i].shells_.emplace_back();
        }
        input_.faces_.reserve(count);
        input_.edges_.reserve(count * 3 + profile.meridians_.size());
        sheet.faces_.reserve(count);
        sheet.walls_.reserve(count);
        sheet.sources_.reserve(count);
        sheet.points_.reserve(2 * (profile.sketch_.curves_.size() + profile.meridians_.size()));
    }

    /**
     * @brief Appends a directed edge following an increasing chart coordinate.
     * @param start Lower parameter vertex.
     * @param end Upper parameter vertex.
     * @return Native edge identifier.
     */
    Index Edge(Index start, Index end) {
        const Index id = Index(input_.edges_.size());
        input_.edges_.emplace_back(id, std::array<Id, 2>{start, end});
        return id;
    }

    /**
     * @brief Shares pole positions across meridians and avoids zero-length rim edges.
     * @param a First meridian endpoint.
     * @param b Second meridian endpoint.
     * @param pole Whether this endpoint lies on the axis.
     * @return Shared vertex and rim references.
     */
    Station AddStation(Point a, Point b, bool pole) {
        Station node;
        auto&   points = result_.points_;
        node.vertices_ = glm::uvec2(Index(points.size()));
        points.push_back(a);
        if (!pole) {
            node.vertices_.y = Index(points.size());
            points.push_back(b);
            node.arcs_.x = Edge(node.vertices_.x, node.vertices_.y);
            if (profile_.full_) {
                node.arcs_.y = Edge(node.vertices_.y, node.vertices_.x);
            }
        }
        return node;
    }

    /**
     * @brief Retains the original bilinear plane when a partial sweep has a radial generator.
     * @param corners Four ordered corners of the bounded rational chart.
     * @param wall Pending wall, receiving the plane index.
     * @param flip Receives the orientation change relative to the angular chart.
     * @return False for a singular radial sector.
     */
    bool Sector(const std::array<Point, 4>& corners, RevolvedSheet::Wall& wall, bool& flip) {
        const auto axis   = profile_.axis_;
        const auto line   = corners[3] - corners[0];
        const auto height = glm::dot(axis, line);
        if (std::abs(height) >= std::sin(std::numbers::pi / 180. * 1.e-4) * glm::length(line)) {
            return true;
        }
        /*
         * Do not replace a resolved taper by a flat support outside the
         * reference sweep's absolute distance tolerance.
         */
        if (std::abs(height) > 1.e-5) {
            return false;
        }
        const auto foot = [&](Point p) {
            return profile_.origin_ + glm::dot(p - profile_.origin_, axis) * axis;
        };
        const auto a = foot(corners[0]), b = foot(corners[3]);
        const auto center = .5 * (a + b);
        const auto ra = corners[0] - a, rb = corners[3] - b;
        flip         = glm::length(ra) > glm::length(rb);
        const auto x = flip ? ra : rb;
        const auto u = 1.1 * glm::cross(direction_, x), v = 1.1 * x;
        const auto space = *Basis::Uniform(1);
        auto       plane = Surface::Nurbs(Tensor{
                  {space, space},
                  {{center - v - u, 1.},
                   {center - v + u, 1.},
                   {center + v - u, 1.},
                   {center + v + u, 1.}}
        });
        if (!plane) {
            return false;
        }
        wall.plane_ = Index(result_.planes_.size());
        result_.planes_.push_back(std::move(plane));
        return true;
    }

    /**
     * @brief Adds one wall with two distinct meridians and one or two parallels.
     * @param surface Angular tensor to transfer.
     * @param wall Native corner and edge references.
     * @param source Original chain and segment.
     * @param shell Owning connected component.
     * @return True for a valid loop with an admissible geometric seam residual.
     */
    bool
    AddWall(Surface&& surface, RevolvedSheet::Wall wall, glm::uvec2 source, FaceShell<Id>& shell) {
        const auto          corners = Corners(surface);
        SweepProfile::Cycle loop;
        loop.reserve(4);
        for (unsigned j = 0; j < 4; ++j) {
            const auto a = wall.corners_[j], b = wall.corners_[(j + 1) % 4];
            const auto gap = glm::distance(result_.points_[a], corners[j]);
            if (!(gap <= profile_.sketch_.residual_ + 8. * profile_.rounding_)) {
                return false;
            }
            result_.residual_ = std::max(result_.residual_, gap);
            const auto edge   = wall.edges_[j];
            if (edge == UINT32_MAX) {
                if (a != b || j % 2) {
                    return false;
                }
                continue;
            }
            if (a == b ||
                !(glm::distance(result_.points_[a], result_.points_[b]) > profile_.rounding_)) {
                return false;
            }
            loop.emplace_back(edge, j < 2);
        }
        if (loop.size() < 3) {
            return false;
        }
        bool flip = false;
        if (!profile_.full_ && surface.ControlNet()->basis_[1].Count() == 2 &&
            !Sector(corners, wall, flip)) {
            return false;
        }
        /*
         * The original sweep starts its trimming loop at the initial
         * meridian. The plane of an inward radial span reverses the use order.
         */
        std::rotate(loop.begin(), loop.end() - 1, loop.end());
        if (flip) {
            std::reverse(loop.begin() + 1, loop.end());
            for (auto& use : loop) {
                use.second = !use.second;
            }
        }
        const auto id = input_.faces_.size();
        shell.faces_.emplace_back(id, wall.reversed_ == flip);
        auto& record = input_.faces_.emplace_back();
        record.first = id;
        record.second.emplace_back(std::move(loop));
        result_.faces_.push_back(std::move(surface));
        result_.walls_.push_back(wall);
        result_.sources_.push_back(source);
        return true;
    }

    /**
     * @brief Builds a complete chain in parameter order, including a second chart on full turns.
     * @param c Original chain index.
     * @param plane Orthonormal sketch placement.
     * @param chain Borrowed sketch segments.
     * @param start Initial rotation in radians.
     * @param sweep Signed travel in radians.
     * @return True after joining the final meridian and placing the shell into its regions.
     */
    bool BuildChain(
        Index              c,
        const PlaneForm&   plane,
        const SketchChain& chain,
        double             start,
        double             sweep) {
        const auto& config = profile_.meridians_[c];
        const auto  axis   = config.negative_ ? -profile_.axis_ : profile_.axis_;
        direction_         = sweep < 0. ? -axis : axis;
        const bool   open  = profile_.sketch_.open_[c];
        const auto&  parts = profile_.sketch_.chains_[c];
        SweepProfile turned;
        if (start != 0. &&
            !turned.Read(RotateFrame(plane, profile_.origin_, axis, start), std::span(&chain, 1))) {
            return false;
        }
        if (start != 0. && turned.chains_.front().size() != parts.size()) {
            return false;
        }
        const bool split = parts.size() == 1 && config.first_pole_ && config.last_pole_;
        const auto count = split ? 2 : parts.size();
        const auto curve = [&](std::size_t i) -> const Curve& {
            return start == 0. ? profile_.sketch_.curves_[parts[i].first] : turned.curves_[i];
        };
        std::optional<std::pair<Curve, Curve>> halves;
        if (split) {
            const auto range = curve(0).Space().Range();
            halves           = curve(0).Split(std::midpoint(range.x, range.y));
            if (!halves) {
                return false;
            }
        }

        FaceShell<Id> shell;
        shell.faces_.reserve(count * result_.panels_);
        Station first, low;
        for (Index i = 0; i < count; ++i) {
            if (WorkScope::Cancelled()) {
                return false;
            }
            /*
             * A closed wire passes through the planar face constructor,
             * whose final collected edge opens the sweep traversal.
             */
            const auto  index     = !open && !profile_.full_ ? (i + count - 1) % count : i;
            const auto& generator = split ? (i ? halves->second : halves->first) : curve(index);
            /*
             * For a single cylinder or cone, sm_CreateAnalyticRotationalSweep
             * points the local Z axis from the foot of the first endpoint
             * to the second. At an initial apex the frame is singular and
             * the ordinary revolution branch retains the supplied direction.
             */
            bool flip = false;
            if (profile_.full_ && count == 1 && !config.first_pole_ &&
                generator.Controls().size() == 2) {
                const auto poles = generator.Controls();
                const auto line =
                    Point(poles.back()) / poles.back().w - Point(poles.front()) / poles.front().w;
                flip = glm::dot(line, direction_) < -profile_.rounding_;
            }
            auto net = Surface::RevolveNurbs(
                generator, profile_.origin_, flip ? -direction_ : direction_, profile_.degrees_);
            if (!net) {
                return false;
            }
            /*
             * Split the original tensor at a doubled knot. No new circle is
             * fitted and neither chart uses an edge twice in the same loop.
             */
            auto pair = profile_.full_ ? net.Split(0, .5) : std::pair{std::move(net), Surface{}};
            if (!pair.first || (profile_.full_ && !pair.second)) {
                return false;
            }
            const auto corners = Corners(pair.first);
            if (!i) {
                first = low = AddStation(corners[0], corners[1], config.first_pole_);
            }
            const bool       last = i + 1 == count;
            const auto       high = last && !open
                                        ? first
                                        : AddStation(corners[3], corners[2], last && config.last_pole_);
            const glm::uvec2 rails{
                Edge(low.vertices_.x, high.vertices_.x), Edge(low.vertices_.y, high.vertices_.y)};
            const auto source = glm::uvec2(c, chain.size() == 1 ? 0 : index);
            for (unsigned j = 0; j < result_.panels_; ++j) {
                const auto          k = 1 - j;
                RevolvedSheet::Wall wall{
                    {    low.arcs_[j],         rails[k],     high.arcs_[j],          rails[j]},
                    {low.vertices_[j], low.vertices_[k], high.vertices_[k], high.vertices_[j]},
                    config.reversed_ != flip
                };
                if (!AddWall(std::move(j ? pair.second : pair.first), wall, source, shell)) {
                    return false;
                }
            }
            low = high;
        }
        result_.closed_ &= config.closed_;
        if (config.closed_) {
            auto& region           = input_.regions_[config.inside_];
            region.void_           = config.cavity_;
            region.shells_.front() = shell;
        }
        input_.regions_[config.outside_].shells_.emplace_back(std::move(shell));
        return true;
    }

    /**
     * @brief Validates shell ownership, use counts and boundary degrees.
     * @return Independent candidate only when every wall and terminal can be published.
     */
    std::optional<RevolvedSheet> Finish() {
        auto top = Topology::Canonical(input_);
        if (!top || !top->CheckStructure() ||
            top->Vertices().Ids().size() != result_.points_.size() ||
            !(result_.residual_ < result_.limit_)) {
            return {};
        }
        std::vector<unsigned char> boundary(result_.points_.size());
        bool                       closed = true;
        for (Index e = 0; e < top->Edges().Ids().size(); ++e) {
            const auto uses = *top->EdgeUses(e);
            if (uses.size() == 1) {
                closed          = false;
                const auto ends = *top->EdgeVertices(e);
                for (auto v : ends) {
                    if (++boundary[v] > 2) {
                        return {};
                    }
                }
            } else if (uses.size() != 2 || uses[0].x == uses[1].x) {
                return {};
            }
        }
        if (closed != result_.closed_ || std::ranges::find(boundary, 1) != boundary.end()) {
            return {};
        }
        const auto order = top->Faces().Ids();
        if (!std::ranges::is_sorted(order)) {
            const auto reorder = [&](auto& data) {
                auto previous = std::move(data);
                data.reserve(order.size());
                for (const auto id : order) {
                    data.push_back(std::move(previous[id]));
                }
            };
            reorder(result_.faces_);
            reorder(result_.sources_);
            reorder(result_.walls_);
        }
        if (WorkScope::Cancelled()) {
            return {};
        }
        result_.topology_ = std::move(*top);
        return std::move(result_);
    }
};
}

/**
 * @brief Builds a checked rotational sweep of open or closed planar chains.
 * @param plane Input sketch placement.
 * @param chains Ordered source chains.
 * @param axisOrigin Local point on the axis.
 * @param axisDir Axis direction in the sketch plane.
 * @param start Signed initial angle in radians.
 * @param sweep Signed travel in radians.
 * @return Complete rotational result, or no value for invalid geometry or cancellation.
 */
std::optional<RevolvedSheet> HeldKernel::RevolveSheet(
    const PlaneForm&             plane,
    std::span<const SketchChain> chains,
    glm::dvec2                   axisOrigin,
    glm::dvec2                   axisDir,
    double                       start,
    double                       sweep) {
    Detail::TurnProfile profile;
    if (!profile.Read(plane, chains, axisOrigin, axisDir, start, sweep)) {
        return {};
    }
    Detail::TurningBuilder build(profile);
    for (Index c = 0; c < chains.size(); ++c) {
        if (!build.BuildChain(c, plane, chains[c], start, sweep)) {
            return {};
        }
    }
    return build.Finish();
}

/**
 * @brief Returns the pre-trim support of a rotational wall.
 * @param face Canonical face index.
 * @return Original plane, angular tensor, or an empty handle outside the sheet.
 */
Surface RevolvedSheet::Support(std::size_t face) const noexcept {
    if (face >= walls_.size()) {
        return {};
    }
    const auto id = walls_[face].plane_;
    return id == UINT32_MAX ? faces_[face] : planes_[id];
}

/**
 * @brief Determines the face orientation relative to its tensor.
 * @param face Canonical face index.
 * @return Whether to reverse the normal or no value outside the face table.
 */
std::optional<bool> RevolvedSheet::Reversed(std::size_t face) const noexcept {
    if (face >= walls_.size()) {
        return {};
    }
    return walls_[face].reversed_;
}

/**
 * @brief Reads a shared world-space point.
 * @param vertex Canonical vertex number.
 * @return Exact position or no value if the vertex is absent.
 */
std::optional<Point> RevolvedSheet::VertexPoint(std::size_t vertex) const noexcept {
    const auto ids = topology_.Vertices().Ids();
    if (vertex >= ids.size()) {
        return {};
    }
    return points_[ids[vertex]];
}

/**
 * @brief Extracts the exact chart edge from its first incident wall.
 * @param edge Canonical edge index.
 * @return Independent curve oriented from the first endpoint toward the second.
 */
std::optional<Curve> RevolvedSheet::EdgeCurve(std::size_t edge) const {
    const auto uses = topology_.EdgeUses(edge);
    if (!uses || uses->empty()) {
        return {};
    }
    const auto f  = uses->front().x;
    const auto id = topology_.Edges().Ids()[edge];
    for (unsigned i = 0; i < 4; ++i) {
        if (walls_[f].edges_[i] == id) {
            const auto fixed = 1 - i % 2;
            const auto range = faces_[f].ControlNet()->basis_[fixed].Range();
            return faces_[f].IsoCurve(fixed, i == 1 || i == 2 ? range.y : range.x);
        }
    }
    return {};
}

}
