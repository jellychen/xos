/**
 * @file step-contact.cc
 * @brief Preserves complete periodic STEP trims and their oriented incidence.
 * @details See solid/NOTICE for cylinder parameter conventions.
 */

#include "step-contact.h"
#include "solid/topo/periodic-turn.h"
#include "solid/topo/trim-geometry.h"

#include <algorithm>
#include <array>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Expresses both PCURVEs in the direction of their common edge.
 * @param shell Verified cylinder.
 * @param use Directed boundary index.
 * @return Spline with metric plane coordinates and native tensor coordinates.
 */
std::optional<Curve> StepContact(const Boundary& shell, unsigned use) {
    const auto& g = shell.geometry_;
    if (!g || !g->turn_ || use >= g->turn_->Trims().size() || use >= shell.uses_.size()) {
        return {};
    }
    const auto& u    = shell.uses_[use];
    const auto& trim = g->turn_->Trims()[use];
    auto        curve =
        shell.edges_[u.edge_].x == use ? std::optional<Curve>(trim) : trim.ReversedChecked();
    if (!curve) {
        return {};
    }
    const auto& support = g->surfaces_[shell.loops_[u.loop_].face_];
    if (const auto* plane = std::get_if<PlaneForm>(support.Form())) {
        const glm::dvec4        scale{glm::length(plane->du_), glm::length(plane->dv_), 1., 1.};
        std::vector<glm::dvec4> points;
        points.reserve(curve->Controls().size());
        for (const auto& p : curve->Controls()) {
            points.push_back(p * scale);
        }
        return Curve::Adopt(Basis(curve->Space()), std::move(points));
    }
    return curve;
}

namespace {
using Ids  = std::unordered_set<unsigned>;
using View = std::string_view;

/**
 * @brief A bounded STEP use before matching the two incident surfaces.
 */
struct ContactUse {
    /**
     * @brief Entity IDs and traversal sense in a one-loop face.
     */
    unsigned id_, edge_, start_, end_, carrier_;
    bool     forward_;
};

/**
 * @brief Source face with a single ring or a four-sided parameter rectangle.
 */
struct ContactFace {
    /**
     * @brief Original identities and the bounded list of directed uses.
     */
    unsigned                  id_, bound_, loop_, support_, size_ = 0;
    std::array<ContactUse, 4> uses_{};
};

/**
 * @brief Probes the explicit contact representation without consuming document IDs.
 * @param m STEP record table.
 * @param face Face ID on entry and all references on success.
 * @return False for ordinary faces handled by the general reader.
 */
bool Probe(const StepModel& m, ContactFace& face) {
    auto fields = m.Args(face.id_, "ADVANCED_FACE");
    if (!fields.Label() || !fields.Take("(") || !fields.Reference(face.bound_) ||
        !fields.Take(")") || !fields.Link(face.support_) || !fields.Take(",") ||
        !fields.Take(".T.") || !fields.Done()) {
        return false;
    }
    auto bound = m.Args(face.bound_, "FACE_OUTER_BOUND");
    if (!bound.Label() || !bound.Reference(face.loop_) || !bound.Take(",") || !bound.Take(".T.") ||
        !bound.Done()) {
        return false;
    }
    auto loop = m.Args(face.loop_, "EDGE_LOOP");
    if (!loop.Label() || !loop.Take("(")) {
        return false;
    }
    do {
        if (face.size_ == face.uses_.size()) {
            return false;
        }
        auto& use = face.uses_[face.size_++];
        if (!loop.Reference(use.id_)) {
            return false;
        }
        auto row = m.Args(use.id_, "ORIENTED_EDGE");
        if (!row.Label() || !row.Take("*") || !row.Take(",") || !row.Take("*") ||
            !row.Link(use.edge_) || !row.Take(",") || !row.Flag(use.forward_) || !row.Done()) {
            return false;
        }
        auto edge = m.Args(use.edge_, "EDGE_CURVE");
        if (!edge.Label() || !edge.Reference(use.start_) || !edge.Link(use.end_) ||
            !edge.Link(use.carrier_) || !edge.Take(",") || !edge.Take(".T.") || !edge.Done()) {
            return false;
        }
        const auto type = m.Get(use.carrier_).type_;
        if (type != (use.start_ == use.end_ ? "SURFACE_CURVE" : "SEAM_CURVE")) {
            return false;
        }
    } while (loop.Take(","));
    return loop.Take(")") && loop.Done() && (face.size_ == 1 || face.size_ == 4);
}

/**
 * @brief The single meridian vertex of each closed contour.
 */
struct StationPoint {
    /**
     * @brief Original vertex ID and decoded position.
     */
    unsigned   id_;
    glm::dvec3 point_;
};

/**
 * @brief Recovers a possible stock from the seam vertices without trusting the file's labels.
 * @details The two rounded differences for the upper setback may differ. Only an
 * exact match to both the axial level and cap radius can proceed to full verification.
 * @param m Record table.
 * @param space Coordinate decoder.
 * @param faces Complete face references.
 * @param stations Receives distinct original vertex IDs in ascending axial order.
 * @return Candidate geometry. No caller may publish it before checking all curves and faces.
 */
Body Candidate(
    const StepModel&             m,
    const StepSpace&             space,
    std::span<const ContactFace> faces,
    std::span<StationPoint>      stations) {
    std::size_t count = 0;
    for (const auto& face : faces) {
        for (const auto& u : std::span(face.uses_).first(face.size_)) {
            for (const auto id : {u.start_, u.end_}) {
                const auto seen = stations.first(count);
                if (std::ranges::find(seen, id, &StationPoint::id_) != seen.end()) {
                    continue;
                }
                if (count == stations.size()) {
                    return {};
                }
                auto& s = stations[count++];
                s.id_   = id;
                unsigned point;
                auto     vertex = m.Args(id, "VERTEX_POINT");
                if (!vertex.Label() || !vertex.Reference(point) || !vertex.Done() ||
                    !space.Point(point, s.point_) || !(s.point_.x > 0.) || s.point_.y != 0.) {
                    return {};
                }
            }
        }
    }
    if (count != stations.size()) {
        return {};
    }
    std::ranges::sort(stations, {}, [](const StationPoint& p) { return p.point_.z; });
    if (stations.front().point_.z != 0.) {
        return {};
    }
    for (std::size_t i = 1; i < count; ++i) {
        if (!(stations[i].point_.z > stations[i - 1].point_.z)) {
            return {};
        }
    }
    const double radius = stations[1].point_.x;
    const auto&  top    = stations.back().point_;
    const double lower  = stations.front().point_.x == radius ? 0. : stations[1].point_.z;
    const double level  = top.x == radius ? top.z : stations[count - 2].point_.z;
    // Both differences are rounded. Search the overlap of the two rounding
    // intervals without accepting any change to either original coordinate.
    const auto radial = radius - top.x;
    const auto axial  = top.z - level;
    double     lo = std::min(radial, axial), hi = std::max(radial, axial);
    if (lo < 0.) {
        return {};
    }
    double upper = lo;
    while (top.z - upper != level || radius - upper != top.x) {
        if (top.z - upper > level || radius - upper > top.x) {
            lo = upper;
        } else {
            hi = upper;
        }
        const double middle = std::midpoint(lo, hi);
        if (middle == lo || middle == hi) {
            upper = hi;
            break;
        }
        upper = middle;
    }
    if (top.z - upper != level || radius - upper != top.x) {
        return {};
    }
    auto body = PeriodicTurn::Chamfer(radius, top.z, lower, upper);
    if (!body || !std::ranges::equal(stations, body.Shell().vertices_, {}, &StationPoint::point_)) {
        return {};
    }
    return body;
}

/**
 * @brief Compares a decoded control net with the exact decimal STEP representation.
 * @details The writer stores Cartesian coordinates and weights separately. Recreate
 * only that division and multiplication, with no global geometry tolerance.
 * @param decoded Reweighted STEP data.
 * @param source Homogeneous candidate data.
 * @return True if no control or weight changed in transit.
 */
bool SamePoles(std::span<const glm::dvec4> decoded, std::span<const glm::dvec4> source) {
    return std::ranges::equal(decoded, source, [](const auto& a, const auto& b) {
        return a == glm::dvec4(glm::dvec3(b) / b.w, 1.) * b.w;
    });
}

/**
 * @brief Checks the complete tensor or the native plane's oriented unit placement.
 * @param space Coordinate decoder.
 * @param id Support record.
 * @param source Verified candidate support.
 * @param budget Remaining number of control points.
 * @return True if the support is exactly reproducible.
 */
bool SameSupport(const StepSpace& space, unsigned id, const Surface& source, std::size_t& budget) {
    if (const auto* plane = std::get_if<PlaneForm>(source.Form())) {
        PlaneForm actual;
        return space.Plane(id, actual) && actual.origin_ == plane->origin_ &&
               actual.du_ == plane->du_ / glm::length(plane->du_) &&
               actual.dv_ == plane->dv_ / glm::length(plane->dv_);
    }
    Geometry data;
    if (!space.SplineEntity(id, true, budget, data)) {
        return false;
    }
    const auto* a = data.surfaces_.front().ControlNet();
    const auto* b = source.ControlNet();
    return a && b && a->basis_ == b->basis_ && SamePoles(a->controls_, b->controls_);
}

/**
 * @brief Verifies every knot and control of a spatial or parameter curve.
 * @param space Coordinate decoder.
 * @param id Bounded spline record.
 * @param expected Required edge or parameter curve.
 * @param budget Remaining number of control points.
 * @param parameter Selects the two-dimensional parameter context.
 * @return True on a complete match.
 */
bool SameCurve(
    const StepSpace& space,
    unsigned         id,
    const Curve&     expected,
    std::size_t&     budget,
    bool             parameter) {
    Geometry data;
    if (!space.SplineEntity(id, false, budget, data, parameter)) {
        return false;
    }
    const auto& actual = data.curves_.front();
    return actual.Space() == expected.Space() && SamePoles(actual.Controls(), expected.Controls());
}

/**
 * @brief Resolves a PCURVE and its sole two-dimensional definition.
 * @param m STEP record table.
 * @param id PCURVE identifier.
 * @param support Required support.
 * @param spline Receives the parameter curve reference.
 * @return True for an explicit 2D parameter context.
 */
bool Definition(const StepModel& m, unsigned id, unsigned support, unsigned& spline) {
    unsigned target, representation, context;
    auto     p = m.Args(id, "PCURVE");
    if (!p.Label() || !p.Reference(target) || target != support || !p.Link(representation) ||
        !p.Done()) {
        return false;
    }
    auto row = m.Args(representation, "DEFINITIONAL_REPRESENTATION");
    if (!row.Label() || !row.Take("(") || !row.Reference(spline) || !row.Take(")") ||
        !row.Link(context) || !row.Done()) {
        return false;
    }
    const auto record = m.Get(context);
    View       geometry, parameters;
    if (!record.Part("GEOMETRIC_REPRESENTATION_CONTEXT", geometry) ||
        !record.Part("PARAMETRIC_REPRESENTATION_CONTEXT", parameters)) {
        return false;
    }
    StepCursor dimensions(geometry);
    return dimensions.Take("2") && dimensions.Done() && StepCursor(parameters).Done();
}

/**
 * @brief Matches a loop by the ordered vertex pairs and traversal senses of its edges.
 * @param shell Native incidence.
 * @param loop Candidate loop.
 * @param face Parsed face.
 * @param stations Source vertex IDs by candidate vertex.
 * @param rotation Cyclic shift of the first use in the file.
 * @return True if the directed sequences agree, including both uses of a seam.
 */
bool MatchesLoop(
    const Boundary&               shell,
    const Loop&                   loop,
    const ContactFace&            face,
    std::span<const StationPoint> stations,
    unsigned                      rotation) {
    if (loop.size_ != face.size_) {
        return false;
    }
    for (unsigned i = 0; i < loop.size_; ++i) {
        const auto& u     = face.uses_[(i + rotation) % loop.size_];
        const auto  index = loop.first_ + i;
        const auto  pair  = shell.edges_[shell.uses_[index].edge_];
        if (u.forward_ != (pair.x == index) ||
            u.start_ != stations[shell.uses_[pair.x].vertex_].id_ ||
            u.end_ != stations[shell.uses_[pair.y].vertex_].id_) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Checks a shared space curve, both surface associations and all UV controls.
 * @param m STEP model.
 * @param space Geometry decoder.
 * @param shell Verified candidate.
 * @param supports Source support references by face.
 * @param use Positive use from the file.
 * @param edge Candidate edge index.
 * @param budget Remaining control point budget.
 * @return True if the two partner curves share the expected carrier.
 */
bool SameContact(
    const StepModel&          m,
    const StepSpace&          space,
    const Boundary&           shell,
    std::span<const unsigned> supports,
    const ContactUse&         use,
    unsigned                  edge,
    std::size_t&              budget) {
    const auto              pair = shell.edges_[edge];
    const bool              seam = shell.uses_[pair.x].loop_ == shell.uses_[pair.y].loop_;
    auto                    row  = m.Args(use.carrier_, seam ? "SEAM_CURVE" : "SURFACE_CURVE");
    unsigned                spatial;
    std::array<unsigned, 2> trims;
    if (!row.Label() || !row.Reference(spatial) || !row.Take(",") || !row.Take("(") ||
        !row.Reference(trims[0]) || !row.Link(trims[1]) || trims[0] == trims[1] || !row.Take(")") ||
        !row.Take(",") || !row.Take(".CURVE_3D.") || !row.Done() ||
        !SameCurve(space, spatial, *shell.geometry_->curves_[edge], budget, false)) {
        return false;
    }
    for (int k = 0; k < 2; ++k) {
        unsigned   spline;
        const auto face     = shell.loops_[shell.uses_[pair[k]].loop_].face_;
        const auto expected = StepContact(shell, pair[k]);
        if (!expected || !Definition(m, trims[k], supports[face], spline) ||
            !SameCurve(space, spline, *expected, budget, true)) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Imports explicit spline contact shells without splitting periodic contours.
 * @param model Input entity table.
 * @param space Representation units.
 * @param ids Closed shell face list.
 * @param used Document identities already consumed.
 * @param budget Remaining number of spline controls.
 * @param bodies Output list receiving only fully verified solids.
 * @return Empty for unrelated representations, invalid for inconsistent contact data.
 */
ReadStatus ReadStepContacts(
    const StepModel&   model,
    const StepSpace&   space,
    View               ids,
    Ids&               used,
    std::size_t&       budget,
    std::vector<Body>& bodies) {
    std::array<ContactFace, 5> faces{};
    StepCursor                 list(ids);
    unsigned                   count = 0, planes = 0;
    do {
        if (count == faces.size() || !list.Reference(faces[count].id_) ||
            !Probe(model, faces[count])) {
            return ReadStatus::EMPTY;
        }
        planes += faces[count++].size_ == 1;
    } while (list.Take(","));
    if (!list.Done() || count < 4 || planes != 2) {
        return ReadStatus::EMPTY;
    }
    std::array<StationPoint, 4> points{};
    const auto                  stations = std::span(points).first(count - 1);
    const auto                  input    = std::span(faces).first(count);
    auto                        body     = Candidate(model, space, input, stations);
    if (!body) {
        return ReadStatus::EMPTY;
    }

    const auto&                       shell = body.Shell();
    std::array<unsigned, 5>           supports{};
    std::array<const ContactUse*, 14> uses{};
    for (const auto& source : input) {
        if (!used.insert(source.id_).second || !used.insert(source.bound_).second ||
            !used.insert(source.loop_).second || !used.insert(source.support_).second) {
            return ReadStatus::INVALID;
        }
        bool found = false;
        for (const auto& loop : shell.loops_) {
            if (supports[loop.face_]) {
                continue;
            }
            for (unsigned shift = 0; shift < source.size_; ++shift) {
                if (!MatchesLoop(shell, loop, source, stations, shift)) {
                    continue;
                }
                if (!SameSupport(
                        space, source.support_, shell.geometry_->surfaces_[loop.face_], budget)) {
                    return ReadStatus::INVALID;
                }
                supports[loop.face_] = source.support_;
                for (unsigned i = 0; i < loop.size_; ++i) {
                    const auto& u = source.uses_[(i + shift) % loop.size_];
                    if (!used.insert(u.id_).second) {
                        return ReadStatus::INVALID;
                    }
                    uses[loop.first_ + i] = &u;
                }
                found = true;
                break;
            }
            if (found) {
                break;
            }
        }
        if (!found) {
            return ReadStatus::INVALID;
        }
    }
    for (unsigned i = 0; i < shell.edges_.size(); ++i) {
        const auto  pair = shell.edges_[i];
        const auto* a    = uses[pair.x];
        const auto* b    = uses[pair.y];
        if (!a || !b || a->edge_ != b->edge_ || !used.insert(a->edge_).second ||
            !SameContact(model, space, shell, supports, *a, i, budget)) {
            return ReadStatus::INVALID;
        }
    }
    bodies.push_back(std::move(body));
    return ReadStatus::SUCCESS;
}

}
