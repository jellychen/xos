/**
 * @file carried-face.cc
 * @brief Constructs the bounded material added by a planar concave bevel.
 * @details Adapted from SolidCraft carried_face, carry_on and chamfer_side. See solid/NOTICE.
 */

#include "carried-face.h"
#include "carry-rim.h"

#include "solid/blend/section.h"
#include "solid/boolean/boolean.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/edge-pick.h"

#include <algorithm>
#include <array>
#include <cmath>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point = glm::dvec3;

/**
 * @brief Cosine threshold for squared-up supports in the original slab construction.
 */
constexpr double kSquare = 1.e-9;

/**
 * @brief Reads the oriented unit normal of a planar face.
 * @param source Checked planar boundary.
 * @param face Index in this boundary.
 * @return Unit outward normal.
 */
[[nodiscard]] Point Normal(const Boundary& source, unsigned face) {
    const auto& p = source.faces_[face].plane_;
    return glm::normalize(glm::cross(p.du_, p.dv_));
}

/**
 * @brief Selects the most nearly square end plane through one end of the generator.
 * @param source Planar input shell.
 * @param vertex Source end vertex.
 * @param own Faces supporting the bevel.
 * @param frame Origin, along and across directions of the slab.
 * @param normal Unit outward normal of the extended face.
 * @return Slope of the end trace, absent without a suitable end plane.
 */
[[nodiscard]] std::optional<double> Trace(
    const Boundary&  source,
    unsigned         vertex,
    glm::uvec2       own,
    const PlaneForm& frame,
    Point            normal) {
    std::optional<double> best;
    for (const auto& use : source.uses_) {
        if (use.vertex_ != vertex) {
            continue;
        }
        const auto face = source.loops_[use.loop_].face_;
        if (face == own.x || face == own.y) {
            continue;
        }
        const auto   n    = Normal(source, face);
        const double lean = glm::dot(n, frame.du_);
        if (std::abs(lean) > 1. - kSquare) {
            return 0.;
        }
        if (std::abs(lean) < .5 || std::abs(glm::dot(n, normal)) > kSquare) {
            continue;
        }
        const double slope = -glm::dot(n, frame.dv_) / lean;
        if (!best || std::abs(slope) < std::abs(*best)) {
            best = slope;
        }
    }
    return best;
}

/**
 * @brief Requires one checked solid at every Boolean step.
 * @param a First operand.
 * @param b Second operand.
 * @param op Material selection rule.
 * @return Single component or an empty handle.
 */
[[nodiscard]] Body Combine(const Body& a, const Body& b, BoolOp op) {
    if (!a || !b || WorkScope::Cancelled()) {
        return {};
    }
    auto pieces = Boolean(a, b, op);
    if (!pieces || pieces->size() != 1 || !pieces->front().Check()) {
        return {};
    }
    return std::move(pieces->front());
}

/**
 * @brief Preserves all loops of the source footprint in a two-sided retaining prism.
 * @param body Original stock.
 * @param id Trimmed source face.
 * @param frame Coordinates used by the extension slab.
 * @param normal Unit extrusion direction.
 * @param room Thickness on either side of the support.
 * @return Closed prism including holes, or an empty handle.
 */
[[nodiscard]] Body
Footprint(const Body& body, unsigned id, const PlaneForm& frame, Point normal, double room) {
    Region region;
    region.frame_ = frame;
    region.frame_.origin_ -= room * normal;
    const auto& source = body.Shell();
    const auto& face   = source.faces_[id];
    for (unsigned i = 0; i < face.size_; ++i) {
        const auto uses = body.LoopEdges(face.first_ + i);
        auto&      ring = i ? region.holes_.emplace_back() : region.outer_;
        ring.reserve(uses.size());
        for (const auto& use : uses) {
            const auto delta = source.vertices_[use.vertex_] - frame.origin_;
            ring.emplace_back(glm::dot(delta, frame.du_), glm::dot(delta, frame.dv_));
        }
    }
    return Extrude(region, 2. * room);
}

/**
 * @brief Finds the picked generator again and keeps the original outward normal first.
 * @param body Stock with the extension slab attached.
 * @param edge Original edge selection.
 * @return Blended carried stock or an empty handle on ambiguous support identity.
 */
[[nodiscard]] Body Bevel(const Body& body, const CarriedFace& edge) {
    const auto middle = edge.origin_ + .5 * edge.length_ * edge.along_;
    const auto found  = NearestEdge(body, middle);
    if (!found || found->distance_ > kSquare * std::max(1., edge.size_)) {
        return {};
    }
    const auto faces = body.EdgeFaces(found->edge_);
    if (!faces) {
        return {};
    }
    const auto a = Normal(body.Shell(), faces->x), b = Normal(body.Shell(), faces->y);
    const bool direct = glm::dot(a, edge.normals_[0]) > 1. - kSquare &&
                        glm::dot(b, edge.normals_[1]) > 1. - kSquare;
    const bool reverse = glm::dot(a, edge.normals_[1]) > 1. - kSquare &&
                         glm::dot(b, edge.normals_[0]) > 1. - kSquare;
    if (direct == reverse) {
        return {};
    }
    auto edit        = edge.edit_;
    edit.edge_       = found->edge_;
    const bool first = (edge.normals_[0].z >= edge.normals_[1].z) != edit.flip_;
    edit.flip_       = (a.z >= b.z) != (first != reverse);
    return BlendEdges(body, {&edit, 1});
}

}

std::optional<CarriedFace> CarriedFace::Read(const Body& body, Point pick, EdgeBlend law) {
    const auto& source = body.Shell();
    if (source.geometry_ || WorkScope::Cancelled()) {
        return {};
    }
    const auto hit    = NearestEdge(body, pick);
    const auto bounds = body.Bounds();
    if (!hit || !bounds) {
        return {};
    }
    const double size = glm::length(bounds->second - bounds->first);
    if (hit->distance_ > .05 * size + 1.e-3) {
        return {};
    }
    const auto faces = body.EdgeFaces(hit->edge_);
    if (!faces || faces->x == faces->y) {
        return {};
    }
    const auto   edge = source.edges_[hit->edge_];
    const auto   a    = source.vertices_[source.uses_[edge.x].vertex_];
    const auto   b    = source.vertices_[source.uses_[edge.y].vertex_];
    const auto   n = Normal(source, faces->x), m = Normal(source, faces->y);
    const double length = glm::length(b - a);
    if (!(length > 0.)) {
        return {};
    }
    const auto along = (b - a) / length;
    if (!(glm::dot(glm::cross(n, along), m) > kSquare)) {
        return {};
    }

    /* The swept support owning the use towards the sketch is GetBlendEdgeuse's first face. */
    law.edge_ = hit->edge_;
    if (law.kind_ != BlendKind::CHAMFER && n.z != m.z && std::abs(n.z - m.z) <= kSquare) {
        return {};
    }
    if (n.z == m.z && law.kind_ != BlendKind::CHAMFER) {
        const auto sketch = body.SketchFace();
        if (sketch && glm::dot(along, Normal(source, *sketch)) < kSquare - 1.) {
            law.flip_ = !law.flip_;
        }
    }
    return CarriedFace{
        law, *faces, {n, m},
          a, along, length, size
    };
}

Body CarriedFace::Section(const Body& body) const {
    const auto& source  = body.Shell();
    const auto& n       = normals_[0];
    const auto& m       = normals_[1];
    const auto  offsets = Setbacks(edit_, -glm::dot(n, m), n.z >= m.z);
    if (!(offsets.x > 0. && offsets.y > 0.)) {
        return {};
    }

    /* The carrying strip has two straight end traces and a square outer rim.
       Identify both corners on that rim in generator order, also for a reversed use. */
    const auto       edge = source.edges_[edit_.edge_];
    const glm::uvec2 ends{source.uses_[edge.x].vertex_, source.uses_[edge.y].vertex_};
    const auto dir      = [&](unsigned i) { return glm::cross(normals_[i], i ? -along_ : along_); };
    const auto opposite = [&](unsigned i) -> const EdgeUse& {
        const auto next = source.uses_[edge[i]].next_;
        return source.uses_[source.uses_[next].next_];
    };
    const auto width = [&](unsigned i) {
        const auto& far  = opposite(i);
        const auto& last = source.uses_[far.next_];
        return std::min(
            glm::dot(source.vertices_[far.vertex_] - origin_, dir(i)),
            glm::dot(source.vertices_[last.vertex_] - origin_, dir(i)));
    };
    for (unsigned i : {0u, 1u}) {
        if (body.FaceEdges(faces_[i]).size() != 4 || source.faces_[faces_[i]].size_ != 1) {
            return {};
        }
    }
    const unsigned side   = offsets.x >= width(0) ? 0 : 1;
    const auto&    far    = opposite(side);
    const auto     wall   = source.loops_[source.uses_[far.twin_].loop_].face_;
    const auto     across = dir(side), normal = normals_[side];
    const double   extent = width(side);
    if (!(extent > 0. && offsets[side] >= extent && offsets[1 - side] < width(1 - side)) ||
        glm::length(Normal(source, wall) - across) > kSquare) {
        return {};
    }
    glm::uvec2 rim{far.vertex_, source.uses_[far.next_].vertex_};
    if (!side) {
        std::swap(rim.x, rim.y);
    }
    std::array<unsigned, 4> degree{};
    for (const auto& use : source.uses_) {
        for (unsigned i = 0; i < 2; ++i) {
            degree[i] += use.vertex_ == ends[i];
            degree[i + 2] += use.vertex_ == rim[i];
        }
    }
    if (std::ranges::any_of(degree, [](unsigned v) { return v != 3; })) {
        return {};
    }

    /* The added triangle ends on the plane through the rim. Its other leg can
       extend beyond the generator's line. Preserve that part in full. */
    const auto   contact = offsets[1 - side] * dir(1 - side);
    const double start   = glm::dot(contact, across);
    if (!(start < extent)) {
        return {};
    }
    const double rise =
        glm::dot(contact, normal) * (offsets[side] - extent) / (offsets[side] - start);
    const PlaneForm frame{origin_, along_, across};
    auto            points = source.vertices_;
    for (unsigned i = 0; i < 2; ++i) {
        const auto slope = Trace(source, ends[i], faces_, frame, normal);
        if (!slope) {
            return {};
        }
        const Point corner = points[ends[i]] + extent * (across + *slope * along_);
        if (glm::length(corner - points[rim[i]]) > kSquare * std::max(1., size_)) {
            return {};
        }
        points[ends[i]] += contact + *slope * start * along_;
        points[rim[i]] += rise * normal;
    }
    if (glm::dot(points[ends.y] - points[ends.x], along_) <= 0. || WorkScope::Cancelled()) {
        return {};
    }
    return RebuildRim(body, points);
}

Body CarriedFace::Extend(const Body& body, unsigned side) const {
    if (side > 1 || WorkScope::Cancelled()) {
        return {};
    }
    const auto&     shell  = body.Shell();
    const auto      edge   = shell.edges_[edit_.edge_];
    const auto      normal = normals_[side], other = normals_[1 - side];
    const PlaneForm frame{origin_, along_, glm::cross(normal, along_)};
    const auto      begin = Trace(shell, shell.uses_[edge.x].vertex_, faces_, frame, normal);
    const auto      end   = Trace(shell, shell.uses_[edge.y].vertex_, faces_, frame, normal);
    if (!begin || !end) {
        return {};
    }

    const double reach =
        edit_.kind_ == BlendKind::DISTANCES ? std::max(edit_.size_, edit_.second_) : edit_.size_;
    const double depth = 4. * (size_ + reach);
    double       low = -depth, high = depth;
    const double closing = *end - *begin;
    if (closing != 0.) {
        const double cosine   = std::clamp(glm::dot(normal, other), -1., 1.);
        const double need     = reach * std::max(1., std::sqrt((1. - cosine) / (1. + cosine)));
        const double crossing = length_ / std::abs(closing);
        if (!(crossing > need)) {
            return {};
        }
        const double limit = std::min(depth, .5 * (need + crossing));
        if (closing < 0.) {
            high = limit;
        } else {
            low = -limit;
        }
    }
    const auto band = [&](double from, double to, double bottom, double top) {
        Region region;
        region.frame_ = frame;
        region.frame_.origin_ += bottom * normal;
        region.outer_ = {
            {        *begin * from, from},
            {length_ + *end * from, from},
            {  length_ + *end * to,   to},
            {          *begin * to,   to}
        };
        return Extrude(region, top - bottom);
    };
    const Body slab    = band(low, high, -depth, 0.);
    const Body carried = Combine(body, slab, BoolOp::UNION);
    if (!carried) {
        return {};
    }
    const Body beveled = Bevel(carried, *this);
    if (!beveled || !beveled.Check()) {
        return {};
    }
    const Body fill = Combine(beveled, carried, BoolOp::CUT);
    if (!fill) {
        return {};
    }
    const auto bounds = fill.Bounds();
    if (!bounds) {
        return {};
    }
    const double room     = glm::length(bounds->second - bounds->first) + size_ * 1.e-3 + 1.;
    const Body   prism    = Footprint(body, faces_[side], frame, normal, room);
    const bool   positive = glm::dot(other, frame.dv_) < 0.;
    const Body   beyond   = band(
        positive ? 0. : std::max(low, -room), positive ? std::min(high, room) : 0., -room, room);
    const Body keep = Combine(prism, beyond, BoolOp::UNION);
    const Body kept = Combine(fill, keep, BoolOp::INTERSECT);
    if (auto result = Combine(body, kept, BoolOp::UNION)) {
        return result;
    }

    /* Retry as a cut of the already blended body when a thin seam prevents the union. */
    const Point lo = bounds->first - room, hi = bounds->second + room;
    const Body  outside = Combine(Box(hi - lo, lo), keep, BoolOp::CUT);
    const Body  waste   = Combine(outside, slab, BoolOp::UNION);
    return Combine(beveled, Combine(waste, body, BoolOp::CUT), BoolOp::CUT);
}

}
