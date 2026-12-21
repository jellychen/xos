/**
 * @file step-sheet.cc
 * @brief Resolves planar circular loops with independently oriented STEP edges and bounds.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "step-sheet.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Ids    = std::unordered_set<unsigned>;
using Vector = glm::dvec3;

/**
 * @brief Oriented analytic circle recovered from one closed, single-edge bound.
 */
struct RimRecord {
    /**
     * @brief Support center, unit seam direction and radius in millimeters.
     */
    Vector center_{}, radial_{};
    double radius_ = 0.;

    /**
     * @brief Loop sense relative to the oriented face and explicit exterior tag.
     */
    bool positive_ = false, exterior_ = false;
};

/**
 * @brief Reads a singleton aggregate without dropping any additional references.
 * @param fields Cursor at the entity label.
 * @param id Sole entity in the list.
 * @return True for exactly one referenced item.
 */
bool Single(StepCursor fields, unsigned& id) noexcept {
    return fields.Label() && fields.Take("(") && fields.Reference(id) && fields.Take(")") &&
           fields.Done();
}

/**
 * @brief Resolves circular trims in a single representation's length context.
 */
class SheetReader {
public:

    /**
     * @brief Borrows shared records and tracks topology identities across roots.
     * @param model Borrowed exchange.
     * @param scale Millimeters per length unit.
     * @param used Topological IDs already consumed.
     */
    SheetReader(const StepModel& model, double scale, Ids& used)
        : model_(model), space_(model, scale), used_(used) {
    }

    /**
     * @brief Resolves one single-face surface model, including optional shell reversal.
     * @param id Root identifier.
     * @param sheet Private candidate.
     * @return Diagnostic for the complete sheet.
     */
    ReadStatus Read(unsigned id, CircularSheet& sheet) {
        unsigned shell, face;
        if (!Single(model_.Args(id, "SHELL_BASED_SURFACE_MODEL"), shell) ||
            !used_.insert(shell).second) {
            return ReadStatus::UNSUPPORTED;
        }
        bool forward = true;
        if (model_.Get(shell).type_ == "ORIENTED_OPEN_SHELL") {
            auto wrapper = model_.Args(shell, "ORIENTED_OPEN_SHELL");
            if (!wrapper.Label() || !wrapper.Take("*") || !wrapper.Link(shell) ||
                !wrapper.Take(",") || !wrapper.Flag(forward) || !wrapper.Done() ||
                !used_.insert(shell).second) {
                return ReadStatus::INVALID;
            }
        }
        if (!Single(model_.Args(shell, "OPEN_SHELL"), face) || !used_.insert(face).second) {
            return ReadStatus::UNSUPPORTED;
        }
        auto record = model_.Get(face);
        if (record.type_ != "ADVANCED_FACE" && record.type_ != "FACE_SURFACE") {
            return ReadStatus::UNSUPPORTED;
        }
        StepCursor       fields(record.fields_);
        std::string_view bounds;
        PlaneForm        plane;
        unsigned         support;
        bool             same;
        if (!fields.Label() || !fields.Group(bounds) || !fields.Link(support) ||
            !fields.Take(",") || !fields.Flag(same) || !fields.Done() ||
            !space_.Plane(support, plane)) {
            return ReadStatus::INVALID;
        }
        const auto normal = glm::cross(plane.du_, plane.dv_) * (same ? 1. : -1.);
        StepCursor list(bounds);
        RimRecord  outer, inner;
        do {
            unsigned  bound;
            RimRecord rim;
            if (!list.Reference(bound) || !used_.insert(bound).second ||
                !Bound(bound, plane.origin_, normal, rim)) {
                return ReadStatus::INVALID;
            }
            auto& target = rim.positive_ ? outer : inner;
            if (target.radius_ > 0. || (rim.exterior_ && !rim.positive_)) {
                return ReadStatus::INVALID;
            }
            target = rim;
        } while (list.Take(","));
        if (!list.Done() || !(outer.radius_ > inner.radius_)) {
            return ReadStatus::INVALID;
        }

        /*
         * Preserve both topological seam vertices. Shell reversal changes the face
         * normal and the positive angular direction together.
         */
        sheet.plane_ = {
            outer.center_, outer.radial_, glm::cross(forward ? normal : -normal, outer.radial_)};
        sheet.radius_ = outer.radius_;
        if (inner.radius_ > 0.) {
            const double error = 64. * std::numeric_limits<double>::epsilon() *
                                 (glm::length(outer.center_) + outer.radius_);
            if (!(glm::length(outer.center_ - inner.center_) <= error)) {
                return ReadStatus::UNSUPPORTED;
            }
            sheet.inner_radius_ = inner.radius_;
            sheet.inner_angle_  = std::atan2(
                glm::dot(inner.radial_, sheet.plane_.dv_),
                glm::dot(inner.radial_, sheet.plane_.du_));
        }
        return sheet ? ReadStatus::SUCCESS : ReadStatus::INVALID;
    }

private:

    /**
     * @brief Composes face-bound, edge-use and curve senses for one directed full turn.
     * @param id Face bound.
     * @param origin Any point on the supporting plane.
     * @param normal Oriented unit face normal before shell reversal.
     * @param rim Checked seam and orientation.
     * @return True only for an unused closed trim on the support.
     */
    bool Bound(unsigned id, const Vector& origin, const Vector& normal, RimRecord& rim) {
        const auto row = model_.Get(id);
        StepCursor bound(row.fields_);
        unsigned   loop, use, edge, start, end, curve, point;
        bool       positive, oriented, same;
        rim.exterior_ = row.type_ == "FACE_OUTER_BOUND";
        if ((!rim.exterior_ && row.type_ != "FACE_BOUND") || !bound.Label() ||
            !bound.Reference(loop) || !bound.Take(",") || !bound.Flag(positive) || !bound.Done() ||
            !used_.insert(loop).second || !Single(model_.Args(loop, "EDGE_LOOP"), use) ||
            !used_.insert(use).second) {
            return false;
        }
        auto direction = model_.Args(use, "ORIENTED_EDGE");
        if (!direction.Label() || !direction.Take("*") || !direction.Take(",") ||
            !direction.Take("*") || !direction.Link(edge) || !direction.Take(",") ||
            !direction.Flag(oriented) || !direction.Done() || !used_.insert(edge).second) {
            return false;
        }
        auto fields = model_.Args(edge, "EDGE_CURVE");
        if (!fields.Label() || !fields.Reference(start) || !fields.Link(end) || start != end ||
            !fields.Link(curve) || !fields.Take(",") || !fields.Flag(same) || !fields.Done() ||
            !used_.insert(start).second) {
            return false;
        }
        auto      vertex = model_.Args(start, "VERTEX_POINT");
        Vector    seam;
        PlaneForm frame;
        if (!vertex.Label() || !vertex.Reference(point) || !vertex.Done() ||
            !space_.Point(point, seam) || !space_.Circle(curve, frame, rim.radius_)) {
            return false;
        }

        /*
         * Require the closed edge to lie entirely on the support. An endpoint
         * on the plane alone does not constrain the tilt of the circle.
         */
        const auto   axis      = glm::cross(frame.du_, frame.dv_);
        const auto   delta     = seam - frame.origin_;
        const double gap       = glm::dot(delta, normal);
        const auto   offset    = delta - gap * normal;
        const double length    = glm::length(offset);
        const double tolerance = 64. * std::numeric_limits<double>::epsilon() *
                                     (glm::length(frame.origin_) + rim.radius_) +
                                 1e-11 * rim.radius_;
        if (!(length > tolerance && std::abs(length - rim.radius_) <= tolerance &&
              std::abs(gap) <= tolerance && glm::length(glm::cross(axis, normal)) <= 1e-12 &&
              std::abs(glm::dot(frame.origin_ - origin, normal)) <= tolerance)) {
            return false;
        }
        rim.center_   = frame.origin_;
        rim.radial_   = offset / length;
        rim.positive_ = ((positive == oriented) == same) == (glm::dot(axis, normal) > 0.);
        return true;
    }

    /**
     * @brief Exchange, current unit context and document-wide topology ownership.
     */
    const StepModel& model_;
    StepSpace        space_;
    Ids&             used_;
};
}

/**
 * @brief Reads a single open circular sheet into the private document.
 * @param model Shared index.
 * @param id Surface model root.
 * @param scale Millimeters per source length unit.
 * @param used Previously visited topology.
 * @param sheet Empty candidate.
 * @return Status for the complete sheet.
 */
ReadStatus
ReadStepSheet(const StepModel& model, unsigned id, double scale, Ids& used, CircularSheet& sheet) {
    return SheetReader(model, scale, used).Read(id, sheet);
}
}

}
