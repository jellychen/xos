/**
 * @file face-index.cc
 * @brief Classifies polygon regions by plane orientation and accelerated ray winding.
 */

#include "face-index.h"

#include "tessellation/ear-clipper.h"

#include <stdexcept>

namespace XOS::TS::Detail {
using Vec = glm::dvec3;

/**
 * @brief Computes the projection axis result for boundary representation booleans.
 * @param normal Normal direction in model space.
 * @return Projection axis.
 */
int ProjectionAxis(const Vec& normal) {
    const auto n = glm::abs(normal);
    return n.x >= n.y && n.x >= n.z ? 0 : (n.y >= n.z ? 1 : 2);
}

/**
 * @brief Projects a position into the selected two-dimensional basis.
 * @param point Point in model coordinates.
 * @param axis Axis used for the operation.
 * @return Project2D.
 */
Projected Project2D(const Vec& point, int axis) {
    return {point[(axis + 1) % 3], point[(axis + 2) % 3]};
}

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
            Append(ids, normal);
            continue;
        }
        const int                             axis = ProjectionAxis(normal);
        std::array<std::vector<Projected>, 1> ring;
        for (auto id : ids) {
            ring[0].push_back(Project2D(Point(id), axis));
        }
        const auto parent = static_cast<unsigned>(faces_.size());
        if (planar) {
            outlines_.emplace(parent, ids);
        }
        const auto triangles = clipper.Clip(ring[0]);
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
                Append(tri, planar ? normal : glm::normalize(n));
                if (planar) {
                    faces_.back().parent_ = parent;
                }
            }
        }
    }
    tree_.Build(boxes_);
}

/**
 * @brief Adds the supplied elements after the existing data.
 * @param loop Boundary indices in cyclic order.
 * @param normal Normal direction in model space.
 */
void FaceIndex::Append(std::span<const int> loop, const Vec& normal) {
    Bounds box;
    for (auto id : loop) {
        box.Extend(Point(id));
    }
    boxes_.push_back(box);
    faces_.push_back(
        {normal,
         static_cast<unsigned>(indices_.size()),
         static_cast<unsigned>(loop.size()),
         static_cast<unsigned>(faces_.size())});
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

/**
 * @brief Evaluates the other solid at an interior sample of a divided face.
 * @param sample A point strictly inside the current fragment.
 * @param normal Outward normal of the fragment.
 * @return Zero outside, one inside, two for aligned contact and minus two for opposed contact.
 * @throws std::domain_error Ray lies on repeated CSG boundaries.
 */
int FaceIndex::Classify(const Vec& sample, const Vec& normal) const {
    /*
     * Rays.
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

    throw std::domain_error("Ray lies on repeated CSG boundaries");
}
}
