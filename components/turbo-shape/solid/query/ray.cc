/**
 * @file ray.cc
 * @brief Intersects rays, locates nearby faces and classifies material.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-query.h"

#include "face-index.h"

#include "solid/datum/points.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

using Point = glm::dvec3;

/**
 * @brief Solves a cone or cylinder in a frame translated along the ray.
 * @param a Linear generator support.
 * @param origin Ray origin.
 * @param d Unit ray direction.
 * @param emit Receives each distinct solution on the extended support.
 * @return False if the coefficients cannot be represented.
 */
template <class Emit>
bool IntersectWall(const AxialForm& a, Point origin, Point d, const Emit& emit) {
    const auto   delta  = origin - a.origin_;
    const double shift  = -glm::dot(delta, d);
    const auto   local  = delta + shift * d;
    const double height = glm::dot(local, a.z_), dz = glm::dot(d, a.z_);
    const auto   w = local - height * a.z_, v = d - dz * a.z_;
    const double slope = (a.end_radius_ - a.radius_) / a.height_, r = a.radius_ + height * slope,
                 dr = dz * slope;
    const double aa = glm::dot(v, v) - dr * dr, half = glm::dot(v, w) - r * dr,
                 c = glm::dot(w, w) - r * r;
    if (!std::isfinite(aa) || !std::isfinite(half) || !std::isfinite(c)) {
        return false;
    }
    if (aa == 0.) {
        if (half != 0.) {
            emit(shift - .5 * c / half);
        }
        return true;
    }
    /*
     * Evaluate the discriminant with the residual of the rounded product.
     * The second root uses Vieta's relation to avoid cancellation.
     */
    const double product = aa * c;
    const double disc    = std::fma(half, half, -product) - std::fma(aa, c, -product);
    if (!std::isfinite(disc)) {
        return false;
    }
    if (disc < 0.) {
        return true;
    }
    if (disc == 0.) {
        emit(shift - half / aa);
        return true;
    }
    const double q     = -half - std::copysign(std::sqrt(disc), half);
    const double first = shift + q / aa, second = shift + c / q;
    if (first == second) {
        return false;
    }
    emit(first);
    emit(second);
    return true;
}

/**
 * @brief Visits isolated meetings without allocating for a nearest-only analytic query.
 * @param query Query retaining the snapshot and trim classifiers.
 * @param index Prepared plane and axial data.
 * @param face Native analytic face.
 * @param through Origin on the line.
 * @param d Unit direction.
 * @param emit Accepts a signed parameter and the corresponding point.
 * @return False for invalid arithmetic, unresolved trim or a coincident plane.
 */
template <class Emit>
bool AnalyticLine(
    const BodyQuery&         query,
    const Detail::FaceIndex& index,
    std::size_t              face,
    Point                    through,
    Point                    d,
    const Emit&              emit) {
    const double tol      = query.ZoneTolerance();
    bool         resolved = true;
    const auto   consider = [&](double t) {
        const auto   p = through + t * d;
        const double scale =
            std::max({std::abs(t), std::abs(through.x), std::abs(through.y), std::abs(through.z)});
        if (!Detail::Finite(p) || 16. * std::numeric_limits<double>::epsilon() * scale > tol) {
            resolved = false;
            return;
        }
        const auto inside = query.Contains(face, p, tol);
        if (!inside || (*inside && !emit(t, p))) {
            resolved = false;
        }
    };
    if (const auto* plane = index.Plane(face)) {
        const auto n     = index.normals_[face];
        const auto den   = glm::dot(n, d);
        const auto level = glm::dot(plane->origin_ - through, n);
        if (den == 0.) {
            return std::abs(level) > tol;
        }
        consider(level / den);
        return resolved;
    }
    const auto* wall = index.RoundSlot(face) >= 4 ? index.round_->inner_ : index.round_->outer_;
    return IntersectWall(*wall, through, d, consider) && resolved;
}

}

/**
 * @brief Intersects a ray against all supported exact faces in reach.
 * @param origin Ray start in model space.
 * @param direction Finite nonzero vector normalized internally.
 * @param accept Nonnegative distance tolerance in model units.
 * @param reach Inclusive maximum distance beyond the tolerance, possibly infinite.
 * @return Sorted hits and first unresolved candidate or no value for invalid input.
 */
std::optional<KnownHits>
BodyQuery::RayKnown(glm::dvec3 origin, glm::dvec3 direction, double accept, double reach) const {
    KnownHits result;
    if (!TraceRay(origin, direction, accept, reach, false, result)) {
        return {};
    }
    return result;
}

/**
 * @brief Shares the conservative face traversal across picking and inclusive probe rays.
 * @param origin Starting location.
 * @param direction Ray vector normalized internally.
 * @param accept Model tolerance for trim tests.
 * @param reach Inclusive upper distance.
 * @param probe Include the start of a wall probe.
 * @param result Cleared and refilled with ordered intersections and unresolved status.
 * @return True when the input ray is valid.
 */
bool BodyQuery::TraceRay(
    glm::dvec3 origin,
    glm::dvec3 direction,
    double     accept,
    double     reach,
    bool       probe,
    KnownHits& result) const {
    result.first.clear();
    result.second.reset();
    if (!index_ || !Detail::Finite(origin) || !Detail::Finite(direction) ||
        !(accept >= 0. && std::isfinite(accept)) || std::isnan(reach)) {
        return false;
    }
    const auto scale =
        std::max({std::abs(direction.x), std::abs(direction.y), std::abs(direction.z)});
    if (scale == 0.) {
        return false;
    }
    if (!probe && reach <= accept) {
        return true;
    }
    const auto d           = glm::normalize(direction / scale);
    auto& [hits, unknown]  = result;
    const auto        test = [&](const auto& box) { return box.Reached(origin, d, accept, reach); };
    LineIntersections meetings;
    index_->Walk(test, [&](std::size_t f) {
        const auto unresolved = [&]() { unknown = std::min(f, unknown.value_or(f)); };
        if (!index_->Exact(f)) {
            if (index_->Plane(f) || !UVBounds(f)) {
                unresolved();
                return;
            }
            if (!IntersectSurfaceLine(
                    FaceSurface(f), origin, direction, meetings, std::max(accept, 1.e-12)) ||
                !meetings.intervals_.empty()) {
                unresolved();
                return;
            }
            for (const auto& hit : meetings.points_) {
                const auto t = hit.parameter_;
                if ((probe ? t >= 0. : t > accept) && t <= reach) {
                    hits.push_back({t, f, hit.point_});
                }
            }
            return;
        }
        const auto emit = [&](double distance) {
            if (!std::isfinite(distance)) {
                unresolved();
                return;
            }
            if (!((probe ? distance >= 0. : distance > accept) && distance <= reach)) {
                return;
            }
            /*
             * A constructed intersection can round off its own plane after
             * translation. Keep the ray interval strict and allow this rounding
             * only when rechecking the constructed point against its support.
             */
            const auto p = origin + distance * d;
            const auto floor =
                16. * std::numeric_limits<double>::epsilon() *
                std::max({std::abs(origin.x), std::abs(origin.y), std::abs(origin.z), distance});
            /*
             * A remote origin can exhaust every significant digit near the
             * body. Never grow the test band to the scale of the ray origin.
             */
            const auto local = std::max({1., std::abs(p.x), std::abs(p.y), std::abs(p.z)});
            if (!Detail::Finite(p) || floor > std::max(accept, 1.e-12 * local)) {
                unresolved();
                return;
            }
            const auto inside = Contains(f, p, std::max(accept, floor));
            if (!inside) {
                unresolved();
            } else if (*inside) {
                hits.push_back({distance, f, p});
            }
        };
        if (const auto* plane = index_->Plane(f)) {
            const auto   n   = index_->normals_[f];
            const double den = glm::dot(d, n);
            if (den != 0.) {
                emit(glm::dot(plane->origin_ - origin, n) / den);
            }
            return;
        }
        const auto* wall =
            index_->RoundSlot(f) >= 4 ? index_->round_->inner_ : index_->round_->outer_;
        if (!IntersectWall(*wall, origin, d, emit)) {
            unresolved();
        }
    });
    std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) {
        return a.distance_ == b.distance_ ? a.face_ < b.face_ : a.distance_ < b.distance_;
    });
    return true;
}

/**
 * @brief Requires a complete ray result with no unknown candidates.
 * @param origin Ray start in model space.
 * @param direction Finite nonzero vector normalized internally.
 * @param accept Nonnegative distance tolerance in model units.
 * @param reach Inclusive maximum distance beyond the tolerance, possibly infinite.
 * @return All hits by distance or no value on any failure.
 */
std::optional<std::vector<FaceHit>>
BodyQuery::Ray(glm::dvec3 origin, glm::dvec3 direction, double accept, double reach) const {
    auto result = RayKnown(origin, direction, accept, reach);
    if (!result || result->second) {
        return {};
    }
    return std::move(result->first);
}

/**
 * @brief Returns sorted finite solutions on an analytic or complete tensor face.
 * @param face Native face index.
 * @param through Line origin.
 * @param direction Nonzero world vector.
 * @return All isolated meetings, absent if the support or trim cannot be resolved.
 */
std::optional<std::vector<LineHit>>
BodyQuery::FaceLineHits(std::size_t face, Point through, Point direction) const {
    const auto d = UnitDirection(direction);
    if (!index_ || face >= index_->normals_.size() || !Detail::Finite(through) || !d) {
        return {};
    }
    const auto tol = ZoneTolerance();
    if (!index_->Exact(face)) {
        if (index_->Plane(face) || !UVBounds(face)) {
            return {};
        }
        auto result = IntersectSurfaceLine(FaceSurface(face), through, direction, tol);
        if (!result) {
            return {};
        }
        return std::move(result->points_);
    }
    std::vector<LineHit> hits;
    const auto           emit = [&](double t, Point p) {
        const auto uv = FaceUV(face, p, tol);
        if (!uv) {
            return false;
        }
        hits.push_back({t, *uv, p, 0.});
        return true;
    };
    if (!AnalyticLine(*this, *index_, face, through, *d, emit)) {
        return {};
    }
    if (hits.size() == 2) {
        if (hits[0].parameter_ > hits[1].parameter_) {
            std::swap(hits[0], hits[1]);
        }
        if (hits[1].parameter_ - hits[0].parameter_ <= tol) {
            hits.pop_back();
        }
    }
    return hits;
}

/**
 * @brief Meets one trimmed face in either direction without testing unrelated faces.
 * @param face Native face index.
 * @param through World-space line origin.
 * @param direction Nonzero line vector.
 * @param tie Distance band that favors a forward meeting.
 * @return Closest meeting or no result for an invalid, missing or coincident line.
 */
std::optional<glm::dvec3> BodyQuery::FaceLineHit(
    std::size_t face,
    Point       through,
    Point       direction,
    double      tie) const noexcept {
    const auto d = UnitDirection(direction);
    if (!index_ || face >= index_->normals_.size() || !Detail::Finite(through) || !d ||
        !(std::isfinite(tie) && tie >= 0.)) {
        return {};
    }
    if (!index_->Exact(face)) {
        try {
            const auto hits = FaceLineHits(face, through, direction);
            if (!hits || hits->empty()) {
                return {};
            }
            const auto nearest =
                std::min_element(hits->begin(), hits->end(), [](const auto& a, const auto& b) {
                    return std::abs(a.parameter_) < std::abs(b.parameter_);
                });
            if (nearest->parameter_ < 0.) {
                for (const auto& hit : *hits) {
                    if (hit.parameter_ >= 0. && hit.parameter_ <= tie - nearest->parameter_) {
                        return hit.point_;
                    }
                }
            }
            return nearest->point_;
        } catch (const std::bad_alloc&) {
            return {};
        }
    }
    std::optional<double> best;
    const auto            consider = [&](double t, Point) {
        if (!best ||
            (std::abs(std::abs(t) - std::abs(*best)) <= tie ? t > *best
                                                                       : std::abs(t) < std::abs(*best))) {
            best = t;
        }
        return true;
    };
    if (!AnalyticLine(*this, *index_, face, through, *d, consider) || !best) {
        return {};
    }
    return through + *best * (*d);
}

/**
 * @brief Finds the nearest bounded face strictly inside a ball.
 * @param point Finite world position.
 * @param radius Positive finite search radius.
 * @param accept Nonnegative distance tolerance in model units.
 * @return Best resolved hit and sorted unresolved candidates, absent for invalid input.
 */
std::optional<KnownClosest>
BodyQuery::ClosestInBallKnown(glm::dvec3 point, double radius, double accept) const {
    if (!index_ || !Detail::Finite(point) ||
        !(accept >= 0. && std::isfinite(accept) && radius > 0. && std::isfinite(radius))) {
        return {};
    }
    KnownClosest result;
    auto& [best, unknown] = result;
    index_->Walk(
        [&](const auto& box) { return box.Near(point, radius + accept); },
        [&](std::size_t f) {
            if (!index_->Exact(f)) {
                unknown.push_back(f);
                return;
            }
            const auto   foot     = index_->Foot(f, point);
            const double distance = glm::distance(point, foot);
            if (!std::isfinite(distance)) {
                unknown.push_back(f);
                return;
            }
            if (distance < radius && (!best || distance < best->distance_ ||
                                      (distance == best->distance_ && f < best->face_))) {
                best = FaceHit{distance, f, foot};
            }
        });
    std::sort(unknown.begin(), unknown.end());
    return result;
}

/**
 * @brief Classifies a point using the oriented shell and boundary distance.
 * @param point Finite world position.
 * @param accept Nonnegative distance tolerance in model units.
 * @return True inside material, false in a void or outside, absent on the boundary or on failure.
 */
std::optional<bool> BodyQuery::MaterialAt(glm::dvec3 point, double accept) const {
    KnownHits  ray;
    const auto result = Locate(point, accept, ray);
    if (!result || result->location_ == PointClass::ON_BOUNDARY) {
        return {};
    }
    return result->location_ == PointClass::INSIDE;
}

/**
 * @brief Classifies a single point and returns a face on the boundary.
 * @param point World position.
 * @return Classified location or no result for invalid or unresolved geometry.
 */
std::optional<ClassifiedPoint> BodyQuery::Classify(Point point) const {
    KnownHits ray;
    return Locate(point, ZoneTolerance(), ray);
}

/**
 * @brief Reuses the hit buffer across the entire input range.
 * @param points Finite world positions.
 * @return Classes in input order, absent if any point was unresolved.
 */
std::optional<std::vector<PointClass>> BodyQuery::PointClasses(
    std::span<const Point> points) const {
    if (!index_) {
        return {};
    }
    KnownHits               ray;
    std::vector<PointClass> classes;
    classes.reserve(points.size());
    for (const auto p : points) {
        const auto result = Locate(p, ZoneTolerance(), ray);
        if (!result) {
            return {};
        }
        classes.push_back(result->location_);
    }
    return classes;
}

/**
 * @brief Finds the closest boundary face before counting signed ray crossings.
 * @param point World position.
 * @param accept Nonnegative tolerance in model units.
 * @param ray Ray storage shared across successive points.
 * @return Material class or no result if the crossing count is not reliable.
 */
std::optional<ClassifiedPoint> BodyQuery::Locate(Point point, double accept, KnownHits& ray) const {
    if (!index_ || !Detail::Finite(point) || !(accept >= 0. && std::isfinite(accept))) {
        return {};
    }
    /*
     * Resolve the boundary before counting oriented crossings. Points too
     * close to distinguish at the translated origin remain unclassified.
     */
    const double floor = 32. * std::numeric_limits<double>::epsilon() *
                         std::max({1., std::abs(point.x), std::abs(point.y), std::abs(point.z)});
    const double band = std::max(accept, floor);
    if (const auto* sweep = index_->Sweep()) {
        return sweep->Locate(point, accept, band);
    }
    bool                       unresolved = false;
    std::optional<std::size_t> face;
    double                     best = band;
    index_->Walk(
        [&](const auto& box) { return !unresolved && box.Near(point, best); },
        [&](std::size_t f) {
            if (!index_->Exact(f)) {
                unresolved = true;
                return;
            }
            const double d = glm::distance(point, index_->Foot(f, point));
            if (!std::isfinite(d)) {
                unresolved = true;
            } else if (d < best || (d == best && (!face || f < *face))) {
                best = d;
                face = f;
            }
        });
    if (unresolved || (face && best > accept)) {
        return {};
    }
    if (face) {
        return ClassifiedPoint{PointClass::ON_BOUNDARY, face};
    }
    accept            = band;
    const auto region = [](bool inside) {
        return ClassifiedPoint{inside ? PointClass::INSIDE : PointClass::OUTSIDE, {}};
    };
    if (const auto& profile = index_->round_) {
        const auto&  a     = *profile->outer_;
        const auto   delta = point - a.origin_;
        const double z     = glm::dot(delta, a.z_);
        if (z <= 0. || z >= a.height_) {
            return region(false);
        }
        const double r = glm::length(delta - z * a.z_);
        return region(
            r < std::lerp(a.radius_, a.end_radius_, z / a.height_) &&
            (!profile->inner_ || r > profile->inner_->radius_));
    }

    /*
     * Count signed crossings of the oriented shell. A ray that grazes a
     * boundary or crosses several faces at the same distance must be retried.
     * Do not use parity on an incomplete list of intersections.
     */
    constexpr std::array<Point, 5> kDirections{
        Point{   1.,  .379, .173},
        Point{-.217,    1., .443},
        Point{ .193, -.337,   1.},
        Point{ .671,  .241,  -1.},
        Point{-.891,   -1., .731}
    };
    for (const auto d : kDirections) {
        if (!TraceRay(point, d, accept, std::numeric_limits<double>::infinity(), false, ray) ||
            ray.second) {
            continue;
        }
        bool   ambiguous = false;
        int    winding   = 0;
        double last      = -1.;
        for (const auto& h : ray.first) {
            const auto n   = index_->normals_[h.face_];
            const auto dot = glm::dot(n, d);
            if (std::abs(dot) < 1.e-10 || h.distance_ - last <= accept) {
                ambiguous = true;
                break;
            }
            const auto& shell = index_->body_.Shell();
            for (const auto& u : index_->body_.FaceEdges(h.face_)) {
                const auto a = shell.vertices_[u.vertex_],
                           v = shell.vertices_[shell.uses_[u.next_].vertex_] - a;
                const auto t = std::clamp(glm::dot(h.point_ - a, v) / glm::dot(v, v), 0., 1.);
                if (glm::distance(h.point_, a + t * v) <= accept) {
                    ambiguous = true;
                    break;
                }
            }
            if (ambiguous) {
                break;
            }
            last = h.distance_;
            winding += dot > 0. ? 1 : -1;
        }
        if (!ambiguous && (winding == 0 || winding == 1)) {
            return region(winding == 1);
        }
    }
    return {};
}

}
