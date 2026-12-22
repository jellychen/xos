/**
 * @file internal-point.cc
 * @brief Scans constant V then constant U for the first interior curve interval.
 * @details Adapted from USD BRep SmFace and SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "body-query.h"
#include "box-trim.h"
#include "contact-face.h"

#include <numeric>

namespace XOS::TS::Solid {

/**
 * @brief Samples at 45 percent of the first interval classified inside the face.
 * @param face Native face index.
 * @return Point in the trimmed face or no value for an unresolved scan.
 */
std::optional<glm::dvec3> BodyQuery::FaceInternalPoint(std::size_t face) const {
    if (!index_ || face >= index_->normals_.size()) {
        return {};
    }

    /*
     * Only full tensor charts may bypass planar trimming. Both chart edges
     * at the minimum coordinates are boundaries, so start at station one.
     */
    const auto trim = Detail::ContactFace::Read(*this, *index_, face);
    if (!trim) {
        const auto domain = UVBounds(face);
        if (!domain || index_->Plane(face)) {
            return {};
        }
        const auto [u, v]    = *domain;
        constexpr double t   = 1. / 21.;
        const auto       hit = Sample(face, {u.x + .45 * (u.y - u.x), (1. - t) * v.x + t * v.y});
        return hit ? std::optional(hit->point_) : std::nullopt;
    }

    /*
     * The native box has a single interval on every interior scan. Its UV
     * chart can exchange the world axes when the outward face is reversed.
     */
    if (const auto box = Detail::BoxTrim::Read(*trim)) {
        const auto& frame = box->chart_.frame_;
        const auto  uv    = glm::dvec2(.45, 1. / 21.) * box->domain_ * box->chart_.scale_;
        const auto  point = frame.origin_ + uv.x * frame.du_ + uv.y * frame.dv_;
        if (trim->Interior(point).value_or(false)) {
            return point;
        }
    }

    /*
     * For general trims keep the native scan order. A midpoint on a hole or
     * coincident edge cannot certify the interval as part of the face.
     */
    std::vector<double> cuts;
    const auto&         frame = trim->frame_;
    for (unsigned fixed : {1u, 0u}) {
        for (unsigned j = 0; j < 20; ++j) {
            const double t     = double(j) / 21.;
            const double level = (1. - t) * trim->low_[fixed] + t * trim->high_[fixed];
            if (!trim->Slice(fixed, level, cuts)) {
                continue;
            }
            const auto world = [&](double value) {
                return frame.origin_ + (fixed ? value : level) * frame.du_ +
                       (fixed ? level : value) * frame.dv_;
            };
            for (std::size_t i = 1; i < cuts.size(); i += 2) {
                const double a = cuts[i - 1], b = cuts[i];
                if (b > a && trim->Interior(world(std::midpoint(a, b))).value_or(false)) {
                    const auto point = world(a + .45 * (b - a));
                    if (trim->Interior(point).value_or(false)) {
                        return point;
                    }
                }
            }
        }
    }
    return {};
}

}
