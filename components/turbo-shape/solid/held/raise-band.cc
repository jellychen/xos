/**
 * @file raise-band.cc
 * @brief Raises a planar rim with independent wall ancestry and a reversible overhang.
 * @details Adapted from SolidCraft feature-plastic. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "band-rim.h"
#include "held-kernel.h"

#include "solid/construct/patch.h"
#include "solid/runtime/work-scope.h"
#include "solid/sketch/profile.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Detail::BandRim;
using Change  = FaceEditHistory::Change;
using Point   = glm::dvec3;
using Profile = std::vector<SketchSegment>;

/**
 * @brief Maps the signed sketch intervals back to world coordinates.
 * @param plane Orthonormal support.
 * @param uv In-plane coordinates.
 * @return World position.
 */
Point World(const PlaneForm& plane, glm::dvec2 uv) noexcept {
    return plane.origin_ + plane.du_ * uv.x + plane.dv_ * uv.y;
}

/**
 * @brief Builds an independent candidate using one edge namespace for old and new curves.
 */
struct BandAssembly {
    /** @brief Retained incidence and selected frame. */
    const Boundary& shell_;
    PlaneForm       frame_;
    /** @brief Outward displacement and next unassigned curve identity. */
    Point    up_;
    unsigned next_;
    /** @brief Staged topology, exact spatial trims and face ancestry. */
    std::vector<Point>       points_;
    std::vector<TrimmedFace> faces_;
    std::vector<CurveEdge>   curves_;
    FaceEditHistory          history_;

    /**
     * @brief Copies every unchanged support and reserves three new rings.
     * @param shell Input snapshot.
     * @param plane Outward support of the lip.
     * @param height Positive displacement.
     * @param face Index of the face to replace.
     * @param count Number of segments per wall cycle.
     */
    BandAssembly(
        const Boundary&  shell,
        const PlaneForm& plane,
        double           height,
        unsigned         face,
        unsigned         count)
        : shell_(shell),
          frame_(plane),
          up_(glm::cross(plane.du_, plane.dv_) * height),
          next_(static_cast<unsigned>(shell.edges_.size() + 1)) {
        const auto& g = shell.geometry_;
        points_.reserve(shell.vertices_.size() + 3 * count);
        points_.assign(shell.vertices_.begin(), shell.vertices_.end());
        faces_.reserve(shell.faces_.size() + 2 * count + 1);
        history_.faces_.reserve(shell.faces_.size() + 2 * count + 1);

        for (unsigned i = 0; i < shell.faces_.size(); ++i) {
            if (i == face) {
                continue;
            }
            const auto& source = shell.faces_[i];
            auto&       kept   = faces_.emplace_back();
            kept.surface_      = g ? g->surfaces_[i] : Surface::Plane(source.plane_);
            kept.reversed_     = g && g->reversed_[i];
            kept.uncertainty_  = g ? g->uncertainty_ : 0.;
            for (unsigned j = 0; j < source.size_; ++j) {
                const auto& loop = shell.loops_[source.first_ + j];
                auto&       ring = j ? kept.holes_.emplace_back() : kept.outer_;
                ring.reserve(loop.size_);
                for (unsigned k = 0; k < loop.size_; ++k) {
                    const auto& use = shell.uses_[loop.first_ + k];
                    ring.push_back(use.vertex_);
                    kept.edge_ids_.push_back(use.edge_ + 1);
                }
            }
            history_.faces_.emplace_back(Change::KEPT, i);
        }
        if (g) {
            for (unsigned i = 0; i < shell.edges_.size(); ++i) {
                const auto pair = shell.edges_[i];
                if (g->curves_[i]) {
                    curves_.push_back({
                        {shell.uses_[pair.x].vertex_, shell.uses_[pair.y].vertex_},
                        *g->curves_[i],
                        i + 1
                    });
                }
            }
        }
    }

    /**
     * @brief Allocates offset vertices once and assigns their outgoing edge identities.
     * @param profile Directed shifted profile.
     * @return New lower rim or no value if a circle cannot be represented.
     */
    std::optional<BandRim> Shifted(const Profile& profile) {
        BandRim rim;
        rim.vertices_.reserve(profile.size());
        rim.edges_.reserve(profile.size());
        for (const auto& seg : profile) {
            const auto p = SegmentPoint(seg, 0.);
            if (!p) {
                return {};
            }
            rim.vertices_.push_back(static_cast<unsigned>(points_.size()));
            rim.edges_.push_back(next_++);
            points_.push_back(World(frame_, *p));
        }
        return rim;
    }

    /**
     * @brief Builds an oriented wall and its exact upper trim.
     * @param face New wall with base and upper endpoints already allocated.
     * @param segment Oriented lower sketch edge.
     * @param shifted True for the far edge of the band.
     * @return True for a valid surface and shared trim definitions.
     */
    bool SurfaceFor(TrimmedFace& face, const SketchSegment& segment, bool shifted) {
        const auto  a = face.outer_[0], b = face.outer_[1];
        const auto* arc = std::get_if<CircularArc>(&segment);
        if (!arc) {
            face.surface_ = Surface::Plane({points_[a], points_[b] - points_[a], up_});
            return bool(face.surface_);
        }
        // Preserve the native quarter-turn parameterization of semicircular walls.
        // Matching shared trims is still required by the patch assembler.
        const double quarters = std::abs(arc->sweep_) * 2. / std::numbers::pi;
        const double count    = std::round(quarters);
        if (count >= 1. && count <= 2. && std::abs(quarters - count) < 1.e-13) {
            const bool reverse = arc->sweep_ < 0.;
            const auto center  = World(frame_, arc->center_);
            const auto x       = glm::normalize(points_[reverse ? b : a] - center);
            const auto y       = glm::cross(glm::normalize(up_), x);
            const auto height  = glm::length(up_);
            face.surface_ =
                Surface::CylinderPatch({center, x, y}, arc->radius_, {0., count}, {0., height});
            if (!face.surface_) {
                return false;
            }
            face.reversed_ = reverse;
            for (unsigned row = shifted ? 0 : 1; row < 2; ++row) {
                auto curve = face.surface_.IsoCurveChecked(1, row ? height : 0.);
                if (!curve) {
                    return false;
                }
                glm::uvec2 ends =
                    row ? glm::uvec2(face.outer_[3], face.outer_[2]) : glm::uvec2(a, b);
                if (reverse) {
                    std::swap(ends.x, ends.y);
                }
                curves_.push_back({ends, std::move(*curve), face.edge_ids_[row * 2]});
            }
            return true;
        }
        std::optional<Curve> base;
        if (shifted) {
            const auto     center = World(frame_, arc->center_);
            const unsigned spans  = std::clamp(
                unsigned(std::ceil(std::abs(arc->sweep_) * 2. / std::numbers::pi)), 1u, 4u);
            base = Curve::Arc(
                center,
                points_[a] - center,
                glm::cross(frame_.du_, frame_.dv_),
                arc->sweep_,
                spans);
            if (!base) {
                return false;
            }
            curves_.push_back({
                {a, b},
                *base, face.edge_ids_[0]
            });
        } else {
            const auto  e     = face.edge_ids_[0] - 1;
            const auto& saved = shell_.geometry_->curves_[e];
            base = shell_.uses_[shell_.edges_[e].x].vertex_ == a ? saved : saved->ReversedChecked();
            if (!base) {
                return false;
            }
        }
        face.surface_ = Extrude(*base, up_);
        if (!face.surface_) {
            return false;
        }
        auto upper = face.surface_.IsoCurveChecked(1, 1.);
        if (!upper) {
            return false;
        }
        curves_.push_back({
            {face.outer_[3], face.outer_[2]},
            std::move(*upper), face.edge_ids_[2]
        });
        return true;
    }

    /**
     * @brief Sweeps one rim, sharing adjacent generators and reversing the far walls.
     * @param lower Directed bottom edges.
     * @param profile Exact line and circle intervals.
     * @param source Original edge ids used by both sets of walls.
     * @param shifted Whether to expose the wall on the left side of the cycle.
     * @return Upper trim ring or no value if a wall fails.
     */
    std::optional<BandRim>
    Walls(const BandRim& lower, const Profile& profile, const BandRim& source, bool shifted) {
        BandRim    top;
        const auto n     = static_cast<unsigned>(profile.size());
        const auto first = next_;
        next_ += n;
        top.vertices_.reserve(n);
        top.edges_.reserve(n);
        for (auto id : lower.vertices_) {
            top.vertices_.push_back(static_cast<unsigned>(points_.size()));
            top.edges_.push_back(next_++);
            points_.push_back(points_[id] + up_);
        }
        for (unsigned i = 0; i < n; ++i) {
            const auto j    = (i + 1) % n;
            auto&      face = faces_.emplace_back();
            face.outer_     = {
                lower.vertices_[i], lower.vertices_[j], top.vertices_[j], top.vertices_[i]};
            face.edge_ids_ = {lower.edges_[i], first + j, top.edges_[i], first + i};
            if (!SurfaceFor(face, profile[i], shifted)) {
                return {};
            }
            if (shifted) {
                face.reversed_ = !face.reversed_;
                std::reverse(face.outer_.begin() + 1, face.outer_.end());
                std::reverse(face.edge_ids_.begin(), face.edge_ids_.end());
            }
            history_.faces_.emplace_back(Change::WALL, source.edges_[i] - 1);
        }
        return top;
    }

    /**
     * @brief Seals the residual face and raised lip with separate overhang orientation.
     * @param index Original planar face.
     * @param along Selected lower cycle.
     * @param other Untouched boundary.
     * @param original Directed original trims.
     * @param offset New contour.
     * @param outside True for an exterior lip.
     * @param past True if the entire new contour has passed the other loop.
     * @return Complete inspected shell or no value.
     */
    std::optional<HeldBody> Finish(
        unsigned       index,
        const BandRim& along,
        const BandRim& other,
        const Profile& original,
        const Profile& offset,
        bool           outside,
        bool           past) {
        const auto far = Shifted(offset);
        if (!far) {
            return {};
        }
        auto& rest     = faces_.emplace_back();
        rest.surface_  = Surface::Plane(frame_);
        rest.reversed_ = past;
        (outside != past ? *far : other).Append(rest);
        (outside != past ? other : *far).Append(rest);
        history_.faces_.emplace_back(Change::MODIFIED, index);

        const auto above = Walls(along, original, along, false);
        const auto inner = Walls(*far, offset, along, true);
        if (!above || !inner) {
            return {};
        }
        auto& top    = faces_.emplace_back();
        top.surface_ = Surface::Plane({points_[above->vertices_[0]], frame_.du_, frame_.dv_});
        (outside ? *above : *inner).Append(top, !outside);
        (outside ? *inner : *above).Append(top, outside);
        history_.faces_.emplace_back(Change::OFFSET, index);

        if (shell_.geometry_) {
            return HeldKernel::Hold(Body::FromPatches(points_, faces_, curves_));
        }
        std::vector<PlanarFace> planes;
        planes.reserve(faces_.size());
        for (auto& f : faces_) {
            if (!f.surface_) {
                return {};
            }
            planes.push_back(
                {std::move(f.outer_),
                 std::move(f.holes_),
                 std::get<PlaneForm>(*f.surface_.Form()),
                 f.reversed_});
        }
        return HeldKernel::Hold(Body::FromFaces(points_, planes));
    }
};
}

/**
 * @brief Resolves the picked planar rim and checks its offset before committing an edit.
 * @param body Source retained solid.
 * @param at Point on or near the rim.
 * @param width Positive distance into the picked face.
 * @param height Positive outward displacement.
 * @param outside Whether to follow the exterior.
 * @param history Optional output-only ancestry.
 * @return Closed result or no value on unsupported or invalid geometry.
 */
std::optional<HeldBody> HeldKernel::RaiseBand(
    const HeldBody&  body,
    Point            at,
    double           width,
    double           height,
    bool             outside,
    FaceEditHistory* history) {
    if (WorkScope::Cancelled() ||
        !(width > 1.e-6 && height > 1.e-6 && std::isfinite(width) && std::isfinite(height))) {
        return {};
    }
    const auto&     shell = body.Native().Shell();
    const BodyQuery query(body.Native());
    const double    size = query.PickSize();
    const auto      hits = query.FacesAt(at, std::max(size * 1.e-3, 1.e-3));
    if (!hits || hits->empty() || shell.seams_) {
        return {};
    }
    const auto tol = std::max(size * 1.e-7, 1.e-9);
    for (const auto& [distance, id] : *hits) {
        if (distance > hits->front().first + tol) {
            break;
        }
        const auto frame = query.FacePlane(id);
        if (!frame) {
            continue;
        }
        const auto& face = shell.faces_[id];
        if (face.size_ != 2) {
            return {};
        }
        const auto along    = BandRim::Read(shell, shell.loops_[face.first_ + !outside]);
        const auto other    = BandRim::Read(shell, shell.loops_[face.first_ + outside]);
        const auto original = along.Profile(shell, query, *frame);
        const auto fixed    = other.Profile(shell, query, *frame);
        if (!original || !fixed) {
            return {};
        }
        const auto moved = BandRim::Inset(*original, width, tol * 100.);
        if (!moved) {
            return {};
        }
        const auto place = LoopPlacement(*moved, *fixed, tol * 100.);
        if (!place || *place == LoopRelation::COINCIDENT || *place == LoopRelation::CROSSING) {
            return {};
        }
        const bool   past  = (*place == LoopRelation::INSIDE) == outside;
        const auto   index = static_cast<unsigned>(id);
        BandAssembly candidate(shell, *frame, height, index, static_cast<unsigned>(moved->size()));
        auto result = candidate.Finish(index, along, other, *original, *moved, outside, past);
        if (!result || WorkScope::Cancelled()) {
            return {};
        }
        if (history) {
            *history = std::move(candidate.history_);
        }
        return result;
    }
    return {};
}

}
