/**
 * @file straight.cc
 * @brief Builds shared rails, mitres and corners by traversing original vertex fans.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "section.h"
#include "roll.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point             = glm::dvec3;
using Ring              = std::vector<unsigned>;
constexpr auto kMissing = std::numeric_limits<unsigned>::max();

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
          tips_(shell.vertices_.size(), kMissing),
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
                if (!visited[v] && !Corner(h)) {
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
                planes.push_back({std::move(face.outer_), std::move(face.holes_), std::nullopt});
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
     * @return True if both ends of each original sector have a valid replacement.
     */
    bool Corner(unsigned h) {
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
     * @brief Intersects three bevel planes or constructs the common ball of a trihedral round.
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
            const auto bevel = [&](unsigned i) {
                const auto delta = sizes_[i].x * Inward(i) - sizes_[i].y * Inward(Use(i).twin_);
                return glm::normalize(glm::cross(Along(i), delta));
            };
            const auto x = bevel(h), y = bevel(g), z = bevel(k);
            const auto det = glm::dot(x, glm::cross(y, z));
            if (!(std::abs(det) > 1e-12)) {
                return false;
            }
            const auto tip =
                (glm::dot(x, a) * glm::cross(y, z) + glm::dot(y, b) * glm::cross(z, x) +
                 glm::dot(z, c) * glm::cross(x, y)) /
                det;
            tips_[v] = Add(p + tip);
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
     * @brief Joins both corner solutions along one original edge.
     * @param edge Opposite original halfedges.
     * @return True if the new supporting plane or cylinder and its trims are regular.
     */
    bool Strip(glm::uvec2 edge) {
        const auto h = edge.x, g = edge.y;
        const auto a = ends_[h].y, b = ends_[Use(g).next_].x;
        const auto c = ends_[g].y, e = ends_[Use(h).next_].x;
        const auto start = tips_[Use(h).vertex_], finish = tips_[Use(g).vertex_];
        auto&      face = faces_.emplace_back();
        face.outer_.reserve(4 + (start != kMissing) + (finish != kMissing));
        face.outer_.push_back(a);
        if (start != kMissing) {
            face.outer_.push_back(start);
        }
        face.outer_.push_back(b);
        face.outer_.push_back(c);
        if (finish != kMissing) {
            face.outer_.push_back(finish);
        }
        face.outer_.push_back(e);
        if (sizes_[h].z == 0.) {
            if (!rounded_ && !shell_.geometry_) {
                return true;
            }
            face.surface_ =
                Surface::Plane({points_[a], points_[b] - points_[a], points_[e] - points_[a]});
            return bool(face.surface_);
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
     * @brief Optional mitre index by vertex and entering and leaving indices by use.
     */
    std::vector<unsigned>   tips_;
    std::vector<glm::uvec2> ends_;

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
