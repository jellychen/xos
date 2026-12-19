/**
 * @file face-index.cc
 * @brief Classifies polygon regions by plane orientation and accelerated ray winding.
 */

#include "face-index.h"

#include "tessellation/ear-clipper.h"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::TS::Detail {
using Vec = glm::dvec3;

/**
 * @brief Initializes the face index from the supplied parameters.
 * @param source Source geometry or buffer.
 * @param tolerance Maximum accepted geometric error.
 * @throws std::domain_error Collapsed CSG face.
 */
FaceIndex::FaceIndex(const Boundary& source, double tolerance)
    : points_(source.points_), tolerance_(tolerance) {
    EarClipper clipper;
    indices_.reserve(source.corners_.size());
    faces_.reserve(source.Count());
    boxes_.reserve(source.Count());
    std::vector<Projected> ring;
    for (size_t f = 0; f < source.Count(); ++f) {
        const auto  ids = source.Loop(f);
        Vec         normal(0);
        const auto& origin = Point(ids[0]);
        for (size_t i = 2; i < ids.size(); ++i) {
            normal += glm::cross(Point(ids[i - 1]) - origin, Point(ids[i]) - origin);
        }
        if (glm::length(normal) <= tolerance * tolerance) {
            throw std::domain_error("Collapsed CSG face");
        }
        normal      = glm::normalize(normal);
        bool planar = true;
        bool convex = true;
        for (size_t i = 0; ids.size() > 3 && i < ids.size(); ++i) {
            const Vec a = Point(ids[i]), b = Point(ids[(i + 1) % ids.size()]),
                      c = Point(ids[(i + 2) % ids.size()]);
            if (std::abs(glm::dot(a - origin, normal)) > tolerance) {
                planar = false;
                convex = false;
                break;
            }
            if (glm::dot(glm::cross(b - a, c - b), normal) < -tolerance * glm::length(b - a)) {
                convex = false;
            }
        }
        if (convex) {
            Append(ids, normal, f);
            continue;
        }
        const int axis = ProjectionAxis(normal);
        ring.clear();
        ring.reserve(ids.size());
        for (auto id : ids) {
            ring.push_back(Project2D(Point(id), axis));
        }
        const auto parent = static_cast<unsigned>(faces_.size());
        if (planar) {
            outlines_.emplace(parent, ids);
        }
        const auto triangles = clipper.Clip(ring);
        if (triangles.empty()) {
            throw std::domain_error("Unusable CSG contour");
        }

        for (size_t i = 0; i < triangles.size(); i += 3) {
            std::array tri{ids[triangles[i]], ids[triangles[i + 1]], ids[triangles[i + 2]]};
            Vec        n = glm::cross(Point(tri[1]) - Point(tri[0]), Point(tri[2]) - Point(tri[0]));
            if (glm::dot(n, normal) < 0) {
                std::swap(tri[1], tri[2]);
                n = -n;
            }
            if (glm::length(n) > tolerance * tolerance) {
                Append(tri, planar ? normal : glm::normalize(n), f);
                if (planar) {
                    faces_.back().parent_ = parent;
                }
            }
        }
    }
    tree_.BuildForOverlap(boxes_);
}

/**
 * @brief Adds the supplied elements after the existing data.
 * @param loop Boundary indices in cyclic order.
 * @param normal Normal direction in model space.
 * @param source Original input polygon index.
 */
void FaceIndex::Append(std::span<const int> loop, const Vec& normal, size_t source) {
    Bounds box;
    for (auto id : loop) {
        box.Extend(Point(id));
    }
    boxes_.push_back(box);
    faces_.push_back(
        {normal,
         static_cast<unsigned>(indices_.size()),
         static_cast<unsigned>(loop.size()),
         static_cast<unsigned>(faces_.size()),
         static_cast<unsigned>(source)});
    indices_.insert(indices_.end(), loop.begin(), loop.end());
}

/**
 * @brief Finds the element containing the query position.
 * @param face Face to process.
 * @param sample Sample index.
 * @return Locate.
 */
int FaceIndex::Locate(size_t face, const Vec& sample) const {
    const auto ids    = Loop(face);
    auto       prev   = Point(ids.back());
    int        result = 1;
    for (int id : ids) {
        const auto   next = Point(id);
        const Vec    edge = next - prev;
        const double side = glm::dot(glm::cross(edge, sample - prev), Normal(face));
        const auto   band = tolerance_ * glm::length(edge);
        if (side < -band) {
            return -1;
        }
        if (side <= band) {
            result = 0;
        }
        prev = next;
    }

    return result;
}

namespace {

/**
 * @brief Resolves repeated ray ties by integrating the signed solid angle of a closed shell.
 * @param surface Oriented convex primitives including the triangles of decomposed faces.
 * @param sample Query away from the boundary.
 * @return One for nonzero integer winding, zero for the exterior or a cavity.
 * @throws std::domain_error When the query cannot be separated from the boundary.
 */
int SolidWinding(const FaceIndex& surface, const Vec& sample) {
    const auto direction = [&](int id) {
        const auto delta  = surface.Point(id) - sample;
        const auto length = glm::length(delta);
        if (!(length > surface.Tolerance())) {
            throw std::domain_error("Winding sample coincides with a vertex");
        }
        return delta / length;
    };
    double sum = 0, correction = 0;
    for (size_t face = 0; face < surface.Count(); ++face) {
        if (std::abs(surface.Distance(face, sample)) <= surface.Tolerance() &&
            surface.Locate(face, sample) >= 0) {
            throw std::domain_error("Unresolved winding on the boundary");
        }
        const auto ids = surface.Loop(face);
        const auto a   = direction(ids[0]);
        auto       b   = direction(ids[1]);
        for (size_t i = 2; i < ids.size(); ++i) {
            const auto   c           = direction(ids[i]);
            const auto   numerator   = glm::dot(a, glm::cross(b, c));
            const auto   denominator = 1 + glm::dot(a, b) + glm::dot(b, c) + glm::dot(c, a);
            const double angle       = std::atan2(numerator, denominator) - correction;
            const double next        = sum + angle;
            correction               = (next - sum) - angle;
            sum                      = next;
            b                        = c;
        }
    }

    /*
     * Each term is half a solid angle. Accept only a value close to an
     * integer winding, never a half vote from an unresolved boundary.
     */
    const double winding = sum / (2 * std::numbers::pi);
    const double nearest = std::round(winding);
    if (!(std::abs(winding - nearest) <= 1e-7)) {
        throw std::domain_error("Uncertain solid angle in Boolean classification");
    }
    return nearest != 0;
}

}

/**
 * @brief Evaluates the other solid at an interior sample of a divided face.
 * @param sample A point strictly inside the current fragment.
 * @param normal Outward normal of the fragment.
 * @return Zero outside, one inside, two for aligned contact and minus two for opposed contact.
 * @throws std::domain_error Neither the rays nor solid angle can certify this sample.
 */
int FaceIndex::Classify(const Vec& sample, const Vec& normal) const {
    /*
     * Retry edge and vertex hits along independent directions. The solid
     * angle fallback is linear in the input and only needed after four ties.
     */
    constexpr std::array<Vec, 4> kRays{
        Vec(1, 0.3198231, 0.178936),
        Vec(-0.19375, 1, 0.6624617),
        Vec(0.092728, -0.319157, 1),
        Vec(1, -0.59951, -0.41329)};
    for (const Vec& direction : kRays) {
        bool   ambiguous = false;
        int    winding = 0, contact = 0;
        double limit = std::numeric_limits<double>::infinity();
        tree_.Search(
            limit,
            [&](const Bounds& box) {
                if (box.DistanceSquared(sample) <= tolerance_ * tolerance_) {
                    return 0.0;
                }

                return box.Entry(sample, direction);
            },
            [&](unsigned f) {
                const auto divisor  = glm::dot(direction, Normal(f));
                const auto distance = Distance(f, sample);
                if (std::abs(distance) <= tolerance_) {
                    if (Locate(f, sample) >= 0 &&
                        std::abs(glm::dot(normal, Normal(f))) > 1 - 1e-10) {
                        contact = glm::dot(normal, Normal(f)) > 0 ? 2 : -2;
                    }

                    return;
                }
                if (std::abs(divisor) < 1e-14) {
                    return;
                }
                const double t = -distance / divisor;
                if (t < 0) {
                    return;
                }
                auto location = Locate(f, sample + direction * t);
                if (location == 0) {
                    ambiguous = true;
                }
                if (location > 0) {
                    winding += divisor > 0 ? 1 : -1;
                }
            });
        if (contact) {
            return contact;
        }
        if (!ambiguous) {
            return winding == 0 ? 0 : 1;
        }
    }

    return SolidWinding(*this, sample);
}
}
