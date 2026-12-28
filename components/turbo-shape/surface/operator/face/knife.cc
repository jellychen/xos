/**
 * @file knife.cc
 * @brief Clips strokes in barycentric coordinates and resolves visibility before editing.
 */

#include "knife.h"

#include "knife-plan.h"

#include "base/math/spatial/aabb/box-tree.h"
#include "surface/algorithms/normals.h"
#include "surface/doctor/options.h"
#include "surface/scoped-recycler.h"
#include "surface/topology-exception.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::TS::Surface::FaceOps {

namespace {

using namespace Detail;
using Surface::Detail::ContactIndex;
using XOS::TS::Detail::Bounds;
using Vector                = glm::dvec3;
constexpr double kTolerance = 1.e-9;

/**
 * @brief A clipped interval of a stroke with its two lifted endpoints.
 */
struct Hit {
    /**
     * @brief Parameter interval along the original stroke segment.
     */
    double first_ = 0, last_ = 1;

    /**
     * @brief Owning polygon before any split.
     */
    Face face_;

    /**
     * @brief Point at parameter zero and derivative in the triangle plane.
     */
    Vector origin_, delta_;

    /**
     * @brief Linear homogeneous denominator. Parallel rays use a constant weight of one.
     */
    double weight_ = 1, slope_ = 0;

    /**
     * @brief Evaluates a clipped point without interpolating perspective depth linearly.
     * @param t Fraction of the original wire or distance along a side-wall ray.
     * @return Intersection in model coordinates.
     */
    [[nodiscard]] Vector At(double t) const {
        return (origin_ + t * delta_) / (weight_ + t * slope_);
    }
};

/**
 * @brief Clips a parameter interval against one linear half-space.
 * @param hit Running wire interval.
 * @param value Signed value of the constraint at zero.
 * @param rate Linear coefficient of the constraint.
 * @param error Allowance for a line coincident with a triangle boundary.
 * @return True if a positive-length interval remains.
 */
bool Trim(Hit& hit, double value, double rate, double error) {
    if (rate == 0) {
        return value >= -error;
    }
    const double t = -value / rate;
    if (rate > 0) {
        hit.first_ = std::max(hit.first_, t);
    } else {
        hit.last_ = std::min(hit.last_, t);
    }
    return hit.last_ - hit.first_ > kTolerance;
}

/**
 * @brief Intersects a spatial or projected segment with one source triangle.
 * @param mesh Source of the triangle coordinates.
 * @param triangle Indexed original corners.
 * @param line Unclipped model-space segment.
 * @param ray Unit projection direction or zero for a stroke lying on the surface.
 * @param eye Perspective center, null for parallel or surface strokes.
 * @param through Include side walls parallel to the projection ray.
 * @param hit Output lifted interval.
 * @return True for a nonempty interval with positive length.
 */
bool Clip(
    const Mesh&     mesh,
    const Triangle& triangle,
    const Segment&  line,
    Vector          ray,
    const Vector*   eye,
    bool            through,
    Hit&            hit) {
    const auto [i, j, k] = triangle.vertices_;
    const Vector a = Position(mesh, i), b = Position(mesh, j), c = Position(mesh, k);
    const Vector normal = glm::normalize(glm::cross(b - a, c - a));
    const double cosine = glm::dot(normal, ray);
    const double p = glm::dot(normal, line[0] - a), q = glm::dot(normal, line[1] - a);
    hit.face_ = triangle.owner_;
    if (eye) {
        /*
         * For a wire direction v(t) the plane intersection is eye + v(t)/w(t).
         * Keeping w positive clips behind the eye. Multiplying each edge
         * constraint by w then yields an ordinary linear inequality.
         */
        const auto   u = line[0] - *eye, d = line[1] - line[0];
        const double height = glm::dot(normal, a - *eye);
        if (std::abs(height) <= 1.e-13 * glm::length(a - *eye)) {
            if (!through || p == q) {
                return false;
            }
            const double t = p / (p - q);
            if (t < 0 || t > 1) {
                return false;
            }
            hit.origin_ = *eye;
            hit.delta_  = glm::normalize(u + t * d);
            hit.last_   = std::numeric_limits<double>::infinity();
        } else {
            hit.weight_ = glm::dot(normal, u) / height;
            hit.slope_  = glm::dot(normal, d) / height;
            if (!Trim(hit, hit.weight_, hit.slope_, 0)) {
                return false;
            }
            hit.origin_ = u + *eye * hit.weight_;
            hit.delta_  = d + *eye * hit.slope_;
        }
    } else if (ray == Vector(0)) {
        const double scale = std::max(glm::length(b - a), glm::length(c - a));
        if (std::max(std::abs(p), std::abs(q)) > scale * 2.e-6) {
            return false;
        }
        hit.origin_ = line[0] - p * normal;
        hit.delta_  = line[1] - q * normal - hit.origin_;
    } else if (std::abs(cosine) < 1.e-12) {
        /*
         * The projection of a side wall is a line. A through-cut crossing it
         * must split the entire depth interval, including the vertical link
         * between the visible and hidden parts of the outline.
         */
        if (!through || p == q) {
            return false;
        }
        const double t = p / (p - q);
        if (t < 0 || t > 1) {
            return false;
        }
        hit.origin_ = glm::mix(line[0], line[1], t);
        hit.delta_  = ray;
        hit.first_  = -std::numeric_limits<double>::infinity();
        hit.last_   = std::numeric_limits<double>::infinity();
    } else {
        hit.origin_ = line[0] - (p / cosine) * ray;
        hit.delta_  = line[1] - (q / cosine) * ray - hit.origin_;
    }
    const auto trim = [&](Vector start, Vector end) {
        const auto   axis = glm::cross(normal, end - start);
        const double x    = glm::dot(hit.origin_ - start * hit.weight_, axis);
        const double y    = glm::dot(hit.delta_ - start * hit.slope_, axis);
        return Trim(hit, x, y, kTolerance * glm::dot(axis, axis) * std::abs(hit.weight_));
    };
    if (!trim(a, b) || !trim(b, c) || !trim(c, a) || !std::isfinite(hit.first_) ||
        !std::isfinite(hit.last_)) {
        return false;
    }
    return hit.weight_ + hit.slope_ * hit.first_ > 0 && hit.weight_ + hit.slope_ * hit.last_ > 0;
}

/**
 * @brief Keeps the nearest layer between successive projected crossings.
 * @param hits Triangles clipped to a common segment.
 * @param ray Unit orthographic direction.
 * @param eye Optional perspective center.
 * @return Visible intervals in path order.
 */
std::vector<Hit> Visible(std::span<const Hit> hits, Vector ray, const Vector* eye) {
    std::vector<std::pair<double, size_t>> events;
    events.reserve(hits.size() * 2);
    for (size_t i = 0; i < hits.size(); ++i) {
        events.emplace_back(hits[i].first_, 2 * i);
        events.emplace_back(hits[i].last_, 2 * i + 1);
    }
    std::sort(events.begin(), events.end());
    std::vector<Hit>    visible;
    std::vector<size_t> active;
    double              first = 0;
    for (const auto& [last, index] : events) {
        if (!active.empty() && last - first > kTolerance) {
            const auto depth = [&](size_t i) {
                const auto point = hits[i].At(std::midpoint(first, last));
                return eye ? glm::dot(point - *eye, point - *eye) : glm::dot(ray, point);
            };
            const auto best =
                std::min_element(active.begin(), active.end(), [&](size_t a, size_t b) {
                    return depth(a) < depth(b);
                });
            auto hit   = hits[*best];
            hit.first_ = first;
            hit.last_  = last;
            visible.push_back(hit);
        }
        if (index % 2) {
            std::erase(active, index / 2);
        } else {
            active.push_back(index / 2);
        }
        first = last;
    }
    return visible;
}

/**
 * @brief Merges intervals split only by internal tessellation edges.
 * @param hits Visible or through-cut fragments from the same stroke segment.
 * @param plan Per-polygon cut graph retaining original handles.
 */
void Collect(std::vector<Hit>& hits, Plan& plan) {
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
        return a.face_ == b.face_ ? a.first_ < b.first_ : a.face_.Index() < b.face_.Index();
    });
    for (size_t i = 0; i < hits.size();) {
        const auto& hit = hits[i++];
        double      end = hit.last_;
        while (i < hits.size() && hits[i].face_ == hit.face_ &&
               hits[i].first_ <= end + kTolerance) {
            end = std::max(end, hits[i++].last_);
        }
        plan[hit.face_.Index()].push_back({hit.At(hit.first_), hit.At(end)});
    }
}

/**
 * @brief Traverses the inspected hierarchy with a segment, parallel strip or perspective wedge.
 * @param index Immutable triangle runs and model-space node bounds.
 * @param line One wire segment.
 * @param ray Orthographic direction, zero for surface or perspective cuts.
 * @param eye Optional eye defining the two bounding rays.
 * @param visit Callback for the original triangle indices in overlapping leaves.
 */
template <class Visit>
void Query(
    const ContactIndex& index,
    const Segment&      line,
    Vector              ray,
    const Vector*       eye,
    Visit&&             visit) {
    const auto delta = line[1] - line[0];
    if (!eye && ray == Vector(0)) {
        Bounds box;
        box.Extend(line[0]);
        box.Extend(line[1]);
        index.tree_.Overlap(box, 2.e-6 * glm::length(delta), visit);
        return;
    }

    /*
     * A projected wire sweeps a planar patch without a depth bound. The
     * three separating planes bound its plane and its two finite ends.
     */
    const auto   origin  = eye ? *eye : line[0];
    const auto   left    = eye ? line[0] - origin : ray;
    const auto   right   = eye ? line[1] - origin : delta;
    const auto   normal  = glm::normalize(glm::cross(left, right));
    const auto   start   = glm::normalize(glm::cross(normal, left));
    const auto   finish  = eye ? glm::normalize(glm::cross(right, normal)) : -start;
    const auto   last    = eye ? origin : line[1];
    const double padding = 2.e-9 * glm::length(delta);
    const auto   score   = [&](const Bounds& bounds) {
        const auto center = (bounds.high_ + bounds.low_) * .5;
        const auto half   = (bounds.high_ - bounds.low_) * .5;
        const auto radius = [&](Vector axis) { return glm::dot(glm::abs(axis), half) + padding; };
        return std::abs(glm::dot(normal, center - origin)) <= radius(normal) &&
                       glm::dot(start, center - origin) >= -radius(start) &&
                       glm::dot(finish, center - last) >= -radius(finish)
                       ? 0.
                       : 1.;
    };
    double limit = 0;
    index.tree_.Search(limit, score, visit);
}

/**
 * @brief Groups the visible intervals of a wire in original face order.
 * @param index Checked active triangulation.
 * @param path Ordered wire points.
 * @param ray View direction or zero for surface and perspective strokes.
 * @param eye Optional projection center.
 * @param options Wire closure and occlusion policy.
 * @return Interior segments by face slot.
 */
Plan Trace(
    const ContactIndex&        index,
    std::span<const glm::vec3> path,
    Vector                     ray,
    const Vector*              eye,
    KnifeOptions               options) {
    const auto&      mesh  = *index.source_;
    const size_t     count = path.size() - !options.closed_;
    Plan             plan;
    std::vector<Hit> hits;
    for (size_t i = 0; i < count; ++i) {
        const Segment line{Vector(path[i]), Vector(path[(i + 1) % path.size()])};
        hits.clear();
        Query(index, line, ray, eye, [&](size_t id) {
            Hit hit;
            if (Clip(mesh, index.triangles_[id], line, ray, eye, options.through_, hit)) {
                hits.push_back(hit);
            }
        });
        if (!options.through_ && hits.size() > 1) {
            hits = Visible(hits, ray, eye);
        }
        Collect(hits, plan);
    }
    return plan;
}

/**
 * @brief Rejects degenerate segments before accessing a source or a projected bound.
 * @param path Ordered path in model space.
 * @param ray Unit orthographic direction, zero for other projections.
 * @param eye Optional perspective eye.
 * @param options Closure and depth policy.
 * @return True if every segment has finite, nonzero projected extent.
 */
bool ValidPath(
    std::span<const glm::vec3> path,
    Vector                     ray,
    const Vector*              eye,
    KnifeOptions               options) {
    if (path.size() < (options.closed_ ? 3u : 2u)) {
        return false;
    }
    const size_t count = path.size() - !options.closed_;
    for (size_t i = 0; i < count; ++i) {
        const Vector a(path[i]), b(path[(i + 1) % path.size()]);
        const auto   d      = eye                ? glm::cross(a - *eye, b - *eye)
                              : ray == Vector(0) ? b - a
                                                 : glm::cross(ray, b - a);
        const double square = glm::dot(d, d);
        if (!(square > 0) || !std::isfinite(square)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Uses the input hierarchy and publishes the complete stroke atomically.
 * @param mesh Target mesh.
 * @param path Ordered spatial points.
 * @param ray Unit viewing direction or zero for surface and central projection.
 * @param eye Optional perspective center.
 * @param options Closure and layer selection.
 * @return True only on a shape-preserving subdivision of a clean input.
 */
bool Perform(
    Mesh&                      mesh,
    std::span<const glm::vec3> path,
    Vector                     ray,
    const Vector*              eye,
    KnifeOptions               options) {
    if (!mesh.FacesCount() || path.size() < (options.closed_ ? 3u : 2u)) {
        return false;
    }
    ContactIndex index;
    if (!Detail::PrepareCut(mesh, index)) {
        return false;
    }
    auto result = Detail::Stroke(index, path, ray, eye, options);
    if (!result) {
        return false;
    }
    mesh = *result;
    return true;
}

}

/**
 * @brief Clips the entire stroke into a single independent COW version.
 * @param index Clean snapshot and its contact hierarchy.
 * @param path Ordered wire samples.
 * @param ray Unit parallel projection direction or zero.
 * @param eye Optional center of projection.
 * @param options Closure and depth selection.
 * @return Checked result, or null without changing the snapshot.
 */
std::shared_ptr<Mesh> Detail::Stroke(
    const Surface::Detail::ContactIndex& index,
    std::span<const glm::vec3>           path,
    Vector                               ray,
    const Vector*                        eye,
    KnifeOptions                         options) {
    return Stroke(index, path, ray, eye, options, nullptr);
}

std::shared_ptr<Mesh> Detail::Stroke(
    const Surface::Detail::ContactIndex& index,
    std::span<const glm::vec3> path, Vector ray, const Vector* eye,
    KnifeOptions options, CutEdges* edges) {
    const auto& mesh = *index.source_;
    if (!ValidPath(path, ray, eye, options)) {
        return {};
    }
    auto plan = Trace(index, path, ray, eye, options);
    if (plan.empty()) {
        return {};
    }
    const Surface::Detail::ScopedRecycler isolated;
    std::shared_ptr<Mesh>                 candidate;
    try {
        /*
         * An internal diagonal on a folded quad changes depth. Restore
         * the actual triangles only there and clip again on their faces.
         * Planar polygons retain their original perimeter and attributes.
         */
        std::vector<Face> affected;
        affected.reserve(plan.size());
        for (const auto& entry : plan) {
            affected.emplace_back(entry.first);
        }
        std::shared_ptr<Mesh> refined;
        if (!RefineCutFaces(index, affected, {}, false, refined)) {
            return {};
        }
        ContactIndex split;
        if (refined) {
            if (!PrepareCut(*refined, split)) {
                return {};
            }
            plan = Trace(split, path, ray, eye, options);
        }
        const auto& reference = refined ? split : index;
        candidate             = reference.source_->MakeSnapshot();
        if (!Embed(*reference.source_, *candidate, plan, reference.triangles_, edges)) {
            return {};
        }
    } catch (const TopologyException&) {
        return {};
    }

    if (!SameEuler(mesh, *candidate) || !RefreshEditNormals(*candidate)) {
        return {};
    }
    return candidate;
}

/**
 * @brief Partitions triangles for cutter queries without running a contact search.
 * @param source Borrowed polygon mesh.
 * @param index Storage owned exclusively by the knife session.
 * @return False for missing geometry, malformed links or an unsupported decomposition.
 */
bool Detail::PrepareCut(const Mesh& source, Surface::Detail::ContactIndex& index) {
    std::vector<Bounds> boxes;
    if (!source.FacesCount() ||
        !Surface::Detail::ContactGeometry(source, index.triangles_, boxes)) {
        return false;
    }
    /*
     * Each decomposed n-gon contributes n - 2 triangles. The original
     * rings use both sides of every edge exactly when there is no boundary.
     */
    index.closed_ = index.triangles_.size() + 2 * source.FacesCount() == 2 * source.EdgesCount();
    glm::dvec3 low(std::numeric_limits<double>::infinity()), high(-low);
    for (const auto& box : boxes) {
        low  = glm::min(low, box.low_);
        high = glm::max(high, box.high_);
    }
    index.minimum_length_ = Doctor::Options{}.relative_tolerance_ * glm::length(high - low);
    index.tree_.BuildForOverlap(boxes);
    index.source_ = source.MakeSnapshot();
    return true;
}

/**
 * @brief Imprints segments drawn directly on the target.
 * @param mesh Editable surface.
 * @param path Ordered points on polygon planes.
 * @param closed Connect the endpoints.
 * @return True on a committed cut.
 */
bool Knife::Cut(Mesh& mesh, std::span<const glm::vec3> path, bool closed) {
    return Perform(mesh, path, Vector(0), nullptr, {closed, true});
}

/**
 * @brief Projects a wire with optional occlusion removal.
 * @param mesh Editable surface.
 * @param path Ordered points on the projection wire.
 * @param direction View direction in object space.
 * @param options Wire and depth settings.
 * @return True on a committed cut.
 */
bool Knife::Project(
    Mesh&                      mesh,
    std::span<const glm::vec3> path,
    glm::vec3                  direction,
    KnifeOptions               options) {
    const double length = glm::length(Vector(direction));
    return length > 0 && std::isfinite(length) &&
           Perform(mesh, path, Vector(direction) / length, nullptr, options);
}

/**
 * @brief Projects a wire through a finite viewpoint onto visible or all positive-depth layers.
 * @param mesh Editable input surface.
 * @param path Wire samples in model coordinates.
 * @param eye Perspective eye in model coordinates.
 * @param options Closure and depth selection.
 * @return True if the validated surface was changed.
 */
bool Knife::ProjectFrom(
    Mesh&                      mesh,
    std::span<const glm::vec3> path,
    glm::dvec3                 eye,
    KnifeOptions               options) {
    return Perform(mesh, path, Vector(0), &eye, options);
}

}
