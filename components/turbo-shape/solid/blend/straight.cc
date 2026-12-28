/**
 * @file straight.cc
 * @brief Builds shared rails, mitres and corners by traversing original vertex fans.
 * @details Adapted from SolidCore geometry and SMLib SmFilletCorner. See solid/NOTICE.
 */

#include "section.h"
#include "fillet-mitre.h"
#include "roll.h"
#include "rail-box.h"
#include "roll-trace.h"
#include "solid/topo/axis-box.h"
#include "solid/runtime/work-scope.h"
#include "solid/affine/orthogonal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Ring  = std::vector<unsigned>;

/**
 * @brief Solves two independent unit-normal constraints in their common span.
 * @param a First row.
 * @param b Second row.
 * @param x Signed first offset.
 * @param y Signed second offset.
 * @return Minimum norm intersection or zero for an ambiguous system.
 */
Point Crossings(Point a, Point b, double x, double y) {
    const double c = glm::dot(a, b), det = 1. - c * c;
    if (!(det > 1e-14)) {
        return {};
    }
    return ((x - c * y) * a + (y - c * x) * b) / det;
}

/**
 * @brief One transactional rebuild using original face and halfedge indices.
 */
class Builder {
public:

    /**
     * @brief Prepares one pair of incident corner indices for every directed edge.
     * @param shell Immutable source preserved through publication.
     */
    explicit Builder(const Boundary& shell)
        : shell_(shell),
          points_(shell.vertices_),
          sizes_(shell.uses_.size()),
          planes_(shell.uses_.size()),
          ends_(shell.uses_.size()) {
        for (unsigned i = 0; i < ends_.size(); ++i) {
            ends_[i] = glm::uvec2(shell.uses_[i].vertex_);
        }
    }

    /**
     * @brief Stages the selected rails before modifying any corner.
     * @param edits One normal section law per edge.
     * @return Verified edited solid or a failure handle.
     */
    Body Run(std::span<const EdgeBlend> edits) {
        const auto count = shell_.edges_.size();
        points_.reserve(points_.size() + 4 * edits.size());
        faces_.reserve(shell_.faces_.size() + edits.size() * 2);
        for (const auto& edit : edits) {
            if (edit.edge_ >= count) {
                return {};
            }
            const auto edge = shell_.edges_[edit.edge_];
            if (Selected(edge.x) || Curved(edge.x) || !Flat(edge.x) || !Flat(edge.y)) {
                return {};
            }
            const auto a = Normal(edge.x), b = Normal(edge.y);
            const auto section = Setbacks(edit, -glm::dot(a, b), a.z >= b.z);
            if (!(section.x > 0. && section.y > 0.)) {
                return {};
            }
            sizes_[edge.x] = section;
            sizes_[edge.y] = {section.y, section.x, section.z};
            rounded_ |= section.z > 0.;
        }

        /*
         * Use the cyclic fan at each vertex only once, independent of pick order.
         * A second edge incident to the same point shares the first edge's trim.
         */
        std::vector<bool> visited(points_.size());
        for (const auto& edit : edits) {
            const auto edge = shell_.edges_[edit.edge_];
            for (auto h : {edge.x, edge.y}) {
                const auto v = Use(h).vertex_;
                if (!visited[v] && !Corner(h, edits)) {
                    return {};
                }
                visited[v] = true;
            }
        }
        if (!Originals()) {
            return {};
        }
        for (const auto& edit : edits) {
            if (!Strip(shell_.edges_[edit.edge_])) {
                return {};
            }
        }
        if (!rounded_ && !shell_.geometry_) {
            std::vector<PlanarFace> planes;
            planes.reserve(faces_.size());
            for (auto& face : faces_) {
                auto& plane = planes.emplace_back(
                    std::move(face.outer_), std::move(face.holes_), std::nullopt);
                if (face.surface_) {
                    plane.plane_ = std::get<PlaneForm>(*face.surface_.Form());
                }
            }
            return Body::FromFaces(points_, planes);
        }
        return Body::FromPatches(points_, faces_, curves_);
    }

private:

    /**
     * @brief Gets an original use.
     * @param h Halfedge index.
     * @return Borrowed incidence.
     */
    const EdgeUse& Use(unsigned h) const {
        return shell_.uses_[h];
    }

    /**
     * @brief Advances around the start vertex.
     * @param h Outgoing halfedge.
     * @return Next outgoing halfedge.
     */
    unsigned Turn(unsigned h) const {
        return Use(Use(h).twin_).next_;
    }

    /**
     * @brief Checks if an edge has a section.
     * @param h Halfedge.
     * @return True for either use of a pick.
     */
    bool Selected(unsigned h) const {
        return sizes_[h].x > 0.;
    }

    /**
     * @brief Returns the incident face index.
     * @param h Halfedge.
     * @return Owner in the original shell.
     */
    unsigned FaceOf(unsigned h) const {
        return shell_.loops_[Use(h).loop_].face_;
    }

    /**
     * @brief Excludes curved supporting surfaces from the local plane solve.
     * @param h Incident halfedge.
     * @return True for a planar face.
     */
    bool Flat(unsigned h) const {
        return !shell_.geometry_ ||
               std::get_if<PlaneForm>(shell_.geometry_->surfaces_[FaceOf(h)].Form());
    }

    /**
     * @brief Checks for an explicit space curve.
     * @param h Incident halfedge.
     * @return True if the edge has a spline.
     */
    bool Curved(unsigned h) const {
        return shell_.geometry_ && shell_.geometry_->curves_[Use(h).edge_].has_value();
    }

    /**
     * @brief Reads an outward unit normal.
     * @param h Halfedge of a planar face.
     * @return Oriented plane normal.
     */
    Point Normal(unsigned h) const {
        const auto& p = shell_.faces_[FaceOf(h)].plane_;
        return glm::normalize(glm::cross(p.du_, p.dv_));
    }

    /**
     * @brief Gets the original unit edge direction.
     * @param h Directed halfedge.
     * @return Tangent leaving its vertex.
     */
    Point Along(unsigned h) const {
        return glm::normalize(
            shell_.vertices_[Use(Use(h).twin_).vertex_] - shell_.vertices_[Use(h).vertex_]);
    }

    /**
     * @brief Computes the setback direction within a face.
     * @param h Oriented use of the selected edge.
     * @return Inward unit vector perpendicular to that edge.
     */
    Point Inward(unsigned h) const {
        return glm::cross(Normal(h), Along(h));
    }

    /**
     * @brief Adds a unique rail endpoint.
     * @param p New position.
     * @return Position index in the candidate.
     */
    unsigned Add(Point p) {
        points_.push_back(p);
        return unsigned(points_.size() - 1);
    }

    /**
     * @brief Finds the two-rail crossing on the intervening plane.
     * @param h Incoming selected edge expressed as an outgoing halfedge.
     * @param g Next edge in the same fan.
     * @return Displacement from the old corner.
     */
    Point Crossing(unsigned h, unsigned g) const {
        return Crossings(Inward(Use(h).twin_), Inward(g), sizes_[h].y, sizes_[g].x);
    }

    /**
     * @brief Resolves one incident fan before constructing any of its edge strips.
     * @param h A selected edge directed away from the corner.
     * @param edits Sections in original pick order.
     * @return True if both ends of each original sector have a valid replacement.
     */
    bool Corner(unsigned h, std::span<const EdgeBlend> edits) {
        auto g = Turn(h), k = Turn(g);
        if (Turn(k) != h || !Flat(g) || !Flat(k) || Curved(g) || Curved(k)) {
            return false;
        }
        if (Selected(g) && Selected(k)) {
            return Triple(h, g, k);
        }
        if (Selected(k)) {
            g = h;
            h = k;
            k = Turn(g);
        }

        const auto v     = Use(h).vertex_;
        const auto p     = shell_.vertices_[v];
        const auto scale = glm::dot(Along(k), Inward(h));
        if (!(scale > 1e-12)) {
            return false;
        }
        const auto a = p + Along(k) * (sizes_[h].x / scale);
        points_[v]   = a;
        if (!Selected(g)) {
            const double opposite = glm::dot(Along(g), Inward(Use(h).twin_));
            if (!(opposite > 1e-12)) {
                return false;
            }
            const auto b = Add(p + Along(g) * (sizes_[h].y / opposite));
            ends_[g]     = glm::uvec2(b);
            ends_[k]     = {b, v};
            planes_[h]   = Normal(k);
            return true;
        }

        /*
         * Two selected edges meet on the shared face and on the third edge.
         * Their common section is the bisector plane of the other two faces.
         */
        if (sizes_[h].z > 0. && sizes_[g].z > 0. && sizes_[h].z != sizes_[g].z) {
            return Unequal(h, g, k, edits);
        }
        const auto offset = Crossing(h, g);
        const auto along  = glm::dot(a - p, Inward(Use(g).twin_));
        if (!(std::abs(along - sizes_[g].y) <= 1e-11 * std::max(sizes_[g].y, sizes_[h].x) &&
              glm::length(offset) > 0. && sizes_[g].z == sizes_[h].z)) {
            return false;
        }
        ends_[g]   = glm::uvec2(Add(p + offset));
        planes_[h] = planes_[g] = glm::normalize(Normal(h) - Normal(k));
        return true;
    }

    /**
     * @brief Builds the paired supports in stock coordinates when the original block is available.
     * @param joint Orthogonal frame and exact topological endpoints.
     * @param edits Sections in pick order, before walking the directed vertex fan.
     * @return Shared trim or no value when a required solve fails.
     */
    std::optional<Curve> Intersection(const FilletMitre& joint, std::span<const EdgeBlend> edits) {
        if (edits.size() != 2 || shell_.vertices_.size() != 8) {
            return joint.Trace();
        }
        Point size(0.);
        for (const auto& point : shell_.vertices_) {
            size = glm::max(size, point);
        }
        if (!IsAxisBox(shell_, {Point(0.), size}) ||
            joint.large_ >= std::min({size.x, size.y, size.z})) {
            return joint.Trace();
        }
        if (WorkScope::Cancelled()) {
            return {};
        }
        std::array<Point, 2>  picks;
        std::array<double, 2> radii;
        for (unsigned i = 0; i < 2; ++i) {
            const auto  edge = shell_.edges_[edits[i].edge_];
            const auto& a    = shell_.vertices_[Use(edge.x).vertex_];
            const auto& b    = shell_.vertices_[Use(edge.y).vertex_];
            picks[i]         = (a + b) * .5;
            radii[i]         = sizes_[edge.x].z;
        }
        const auto rails = RailBox::Solve(size, picks, radii);
        if (!rails) {
            return {};
        }
        const auto support = [&](unsigned i) {
            const auto& rail = (*rails)[i];
            return FilletRoll::Create(rail.centers_, rail.first_, rail.second_);
        };
        const unsigned first = radii[0] > radii[1] ? 0 : 1;
        const auto     large = support(first), small = support(1 - first);
        if (!large || !small) {
            return {};
        }
        rolls_.emplace(std::array{large->chart_, small->chart_});
        return TraceRolls(joint, *large, *small);
    }

    /**
     * @brief Splits the farther rail from the point where the smaller fillet terminates.
     * @details A single common vertex works only at equal setbacks. The large roll keeps
     * a short section against the third plane, then follows the mutual intersection.
     * @param h First selected outgoing use.
     * @param g Other selected use, sharing the face of g with h.
     * @param k Unselected outgoing use closing this original fan.
     * @param edits Sections in original pick order.
     * @return True after staging both curves and the updated directed face corners.
     */
    bool Unequal(unsigned h, unsigned g, unsigned k, std::span<const EdgeBlend> edits) {
        const auto        v     = Use(h).vertex_;
        const bool        first = sizes_[h].z > sizes_[g].z;
        const auto        big = first ? h : g, small = first ? g : h;
        const FilletMitre joint{
            shell_.vertices_[v],
            Normal(first ? h : k),
            Normal(first ? k : h),
            Normal(g),
            sizes_[big].z,
            sizes_[small].z,
            glm::distance(shell_.vertices_[v], shell_.vertices_[Use(Use(small).twin_).vertex_]),
            glm::distance(shell_.vertices_[v], shell_.vertices_[Use(Use(big).twin_).vertex_])};

        /*
         * The analytic branch uses the three orthogonal face normals, each directed
         * opposite the remaining edge. Reject concave or skew fans before modifying a loop.
         */
        if (glm::length(Along(k) + joint.common_) > 1.e-13 ||
            glm::length(Along(big) + joint.inner_) > 1.e-13 ||
            glm::length(Along(small) + joint.outer_) > 1.e-13) {
            return false;
        }
        auto side  = joint.SideArc();
        auto trace = Intersection(joint, edits);
        if (!side || !trace) {
            return false;
        }

        /*
         * The side arc belongs to the larger roll and the original opposite face.
         * The shared edge must be stored exactly once for the two new rolls.
         */
        points_[v]       = joint.corner_ - joint.large_ * joint.common_;
        const auto split = Add(joint.SplitPoint()), contact = Add(joint.Contact());
        ends_[g] = glm::uvec2(contact);
        if (first) {
            ends_[k] = {split, v};
        } else {
            ends_[h] = {v, split};
        }
        curves_.push_back({
            {v, split},
            std::move(*side)
        });
        curves_.push_back({
            {split, contact},
            std::move(*trace)
        });
        if (mitres_.empty()) {
            mitres_.resize(ends_.size());
        }
        mitres_[big]   = split + 1;
        mitres_[small] = std::numeric_limits<unsigned>::max();
        return true;
    }

    /**
     * @brief Closes three chamfers with a plane or three rolling strips with a ball.
     * @param h First outgoing edge.
     * @param g Second outgoing edge.
     * @param k Last outgoing edge.
     * @return True for a complete, nondegenerate corner.
     */
    bool Triple(unsigned h, unsigned g, unsigned k) {
        const auto   v = Use(h).vertex_;
        const auto   p = shell_.vertices_[v];
        const auto   a = Crossing(k, h), b = Crossing(h, g), c = Crossing(g, k);
        const double r = sizes_[h].z;
        if (sizes_[g].z != r || sizes_[k].z != r ||
            !(glm::length(a) > 0. && glm::length(b) > 0. && glm::length(c) > 0.)) {
            return false;
        }
        points_[v] = p + a;
        ends_[g]   = glm::uvec2(Add(p + b));
        ends_[k]   = glm::uvec2(Add(p + c));
        if (r == 0.) {
            /*
             * SmFilletCorner uses the three start points in cyclic order.
             * The support origin is their centroid, with the normal taken
             * from the oriented triangle before building the plane axes.
             */
            const auto& first  = points_[v];
            const auto& second = points_[ends_[k].x];
            const auto& third  = points_[ends_[g].x];
            auto        normal = glm::cross(second - first, third - first);
            Point       u{}, w{};
            if (!Unitize(normal) || !OrthogonalFrame(normal, u, w)) {
                return false;
            }
            auto patch = Surface::Plane({(first + second + third) / 3., u, w});
            if (!patch) {
                return false;
            }
            faces_.push_back({
                std::move(patch), false, {v, ends_[k].x, ends_[g].x},
                  {}
            });
            return true;
        }

        /*
         * For orthogonal trihedra the three ball contacts and the three axial
         * section planes determine a spherical octant, including its pole.
         */
        const auto x = Normal(h), y = Normal(k), z = Normal(g);
        if (std::max(
                {std::abs(glm::dot(x, y)), std::abs(glm::dot(y, z)), std::abs(glm::dot(z, x))}) >
            1e-13) {
            return false;
        }
        const auto center = p + a - r * x;
        if (glm::distance(center, p + b - r * z) > r * 1e-10 ||
            glm::distance(center, p + c - r * y) > r * 1e-10 ||
            glm::dot(glm::cross(x, y), z) < 0.) {
            return false;
        }
        for (auto i : {h, g, k}) {
            planes_[i] = Along(i);
        }
        auto patch = Octant(center, {r * x, r * y, r * z});
        if (!patch) {
            return false;
        }
        faces_.push_back({
            std::move(patch), false, {v, ends_[k].x, ends_[g].x},
              {}
        });
        return true;
    }

    /**
     * @brief Replaces the affected corners in the original oriented loops.
     * @return True when old straight edges retain positive length and curve identities survive.
     */
    bool Originals() {
        const auto& geo = shell_.geometry_;
        for (unsigned i = 0; i < shell_.faces_.size(); ++i) {
            auto&       face = faces_.emplace_back();
            const auto& old  = shell_.faces_[i];
            if (geo) {
                face.surface_     = geo->surfaces_[i];
                face.reversed_    = geo->reversed_[i];
                face.uncertainty_ = geo->uncertainty_;
            } else if (rounded_) {
                face.surface_ = Surface::Plane(old.plane_);
            }
            for (unsigned j = 0; j < old.size_; ++j) {
                const auto& loop = shell_.loops_[old.first_ + j];
                auto&       ring = j ? face.holes_.emplace_back() : face.outer_;
                ring.reserve(loop.size_);
                for (unsigned m = 0; m < loop.size_; ++m) {
                    const auto h   = loop.first_ + m;
                    const auto ids = ends_[h];
                    if (ids.x != ids.y) {
                        ring.push_back(ids.x);
                    }
                    ring.push_back(ids.y);
                    const auto end = ends_[Use(h).next_].x;
                    if (!Curved(h) && !(glm::dot(points_[end] - points_[ids.y], Along(h)) > 0.)) {
                        return false;
                    }
                    if (geo) {
                        if (ids.x != ids.y) {
                            face.edge_ids_.push_back(0);
                        }
                        const auto index = Use(h).edge_;
                        const auto key   = Curved(h) ? index + 1 : 0;
                        face.edge_ids_.push_back(key);
                        if (key && shell_.edges_[index].x == h) {
                            curves_.push_back({
                                {ids.y, end},
                                *geo->curves_[index], key
                            });
                        }
                    }
                }
            }
        }
        return true;
    }

    /**
     * @brief Appends the shared trim of a cylinder with a cap, corner or second round.
     * @param h Outgoing selected use.
     * @param surface Cylindrical strip.
     * @param last Whether this is the far end.
     * @param a First rail vertex.
     * @param b Second rail vertex.
     * @return True if the edge was already shared or its curve was generated.
     */
    bool Arc(unsigned h, const Surface& surface, bool last, unsigned a, unsigned b) {
        const auto g = Turn(h), k = Turn(g);
        if (Selected(g) != Selected(k) && h > (Selected(g) ? g : k)) {
            return true;
        }
        auto arc = surface.IsoCurveChecked(1, (*surface.Domain().range_[1])[last ? 1 : 0]);
        if (!arc) {
            return false;
        }
        curves_.push_back({
            {a, b},
            std::move(*arc)
        });
        return true;
    }

    /**
     * @brief Bounds one cylinder by a flat end and the already traced mitre.
     * @param joint Outgoing use at the intersecting end.
     * @param face Staged oriented cylinder face, without the split vertex.
     * @return True for an unambiguous quarter cylinder with a free opposite end.
     */
    bool Profile(unsigned joint, TrimmedFace& face) {
        const auto other = Use(joint).twin_;
        const auto axis  = Along(other);
        const auto a = Normal(other), b = Normal(joint);
        const auto radius = sizes_[joint].z;
        if (mitres_[other] || Selected(Turn(other)) || Selected(Turn(Turn(other))) ||
            glm::length(glm::cross(a, b) - axis) > 1.e-13 ||
            glm::length(glm::cross(planes_[other], axis)) > 1.e-13) {
            return false;
        }

        /*
         * Orient the complete circular end from the opposite use. Only the larger
         * cylinder needs an additional point between the two rails at the mitre.
         */
        const auto left = ends_[other].y, right = ends_[Turn(other)].x;
        const auto center = points_[left] - radius * a;
        const auto height = std::max(
            glm::dot(points_[ends_[joint].y] - center, axis),
            glm::dot(points_[ends_[Turn(joint)].x] - center, axis));
        const auto mid = mitres_[joint];
        if (mid != std::numeric_limits<unsigned>::max()) {
            const auto index = shell_.edges_[Use(joint).edge_].x == joint ? 1 : 3;
            face.outer_.insert(face.outer_.begin() + index, mid - 1);
        }
        auto arc = Curve::Arc(center, radius * a, axis, .5 * std::numbers::pi);
        if (!arc) {
            return false;
        }
        curves_.push_back({
            {left, right},
            std::move(*arc)
        });
        const AxialForm wall{AxialKind::LINEAR, radius, radius, height, center, a, axis};
        const bool      small = mid == std::numeric_limits<unsigned>::max();
        face.surface_         = rolls_ ? (*rolls_)[small ? 1 : 0].Bind(wall) : Surface::Axial(wall);
        return bool(face.surface_);
    }

    /**
     * @brief Joins both corner solutions along one original edge.
     * @param edge Opposite original halfedges.
     * @return True if the new supporting plane or cylinder and its trims are regular.
     */
    bool Strip(glm::uvec2 edge) {
        const auto h = edge.x, g = edge.y;
        const auto a = ends_[h].y, b = ends_[Use(g).next_].x;
        const auto c = ends_[g].y, e = ends_[Use(h).next_].x;
        auto&      face = faces_.emplace_back();
        face.outer_     = {a, b, c, e};
        if (sizes_[h].z == 0.) {
            if (!rounded_ && !shell_.geometry_) {
                return true;
            }
            face.surface_ =
                Surface::Plane({points_[a], points_[b] - points_[a], points_[e] - points_[a]});
            return bool(face.surface_);
        }
        if (!mitres_.empty() && (mitres_[h] || mitres_[g])) {
            return Profile(mitres_[h] ? h : g, face);
        }
        const auto sign = glm::dot(Inward(h), Normal(g)) < 0. ? 1. : -1.;
        face.surface_   = Roll(
            {points_[a], points_[e]},
            {planes_[h], planes_[g]},
            sign * Normal(h),
            sign * Normal(g),
            sizes_[h].z);
        return face.surface_ && Arc(h, face.surface_, false, a, b) &&
               Arc(g, face.surface_, true, e, c);
    }

    /**
     * @brief Read-only source and positions of the independent candidate.
     */
    const Boundary&    shell_;
    std::vector<Point> points_;

    /**
     * @brief Per-use side distances, rolling radius and section plane normal.
     */
    std::vector<Point> sizes_, planes_;

    /**
     * @brief Entering and leaving corner indices by use.
     */
    std::vector<glm::uvec2> ends_;

    /**
     * @brief Lazy per-use mitre marks. Zero denotes a free use, the maximum a small roll,
     * and a one-based vertex index denotes a split on the large roll.
     */
    Ring mitres_;

    /**
     * @brief Fitted stock frames in descending radius order, independent of pick order.
     */
    std::optional<std::array<RollChart, 2>> rolls_;

    /**
     * @brief Oriented face loops and one exact curve per nonlinear boundary.
     */
    std::vector<TrimmedFace> faces_;
    std::vector<CurveEdge>   curves_;

    /**
     * @brief Selects the tensor shell builder for circular strips.
     */
    bool rounded_ = false;
};
}

/**
 * @brief Rebuilds the incident planes and adds edge strips and corner patches.
 * @param body Source snapshot.
 * @param edits Dimensions keyed to original edges.
 * @return A verified closed candidate or an invalid handle.
 */
Body BlendStraight(const Body& body, std::span<const EdgeBlend> edits) {
    return Builder(body.Shell()).Run(edits);
}

}
