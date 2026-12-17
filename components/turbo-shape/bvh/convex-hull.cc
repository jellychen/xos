/**
 * @file convex-hull.cc
 * @brief Expands an oriented tetrahedron through visible face regions and their horizons.
 */

#include "convex-hull.h"

#include "bounds.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <unordered_map>

namespace XOS::TS {
namespace {
using Vec      = glm::dvec3;
using Triangle = std::array<size_t, 3>;

/**
 * @brief Each exterior point belongs to one visible facet until that facet is replaced.
 */
struct Facet {
    /**
     * @brief Corner indices in polygon order.
     */
    Triangle corners_;

    /**
     * @brief Normal direction in model space.
     */
    Vec normal_;

    /**
     * @brief Outside in storage order.
     */
    std::vector<size_t> outside_;

    /**
     * @brief Flag controlling visible.
     */
    bool visible_ = false;
};

/**
 * @brief Computes the norm squared result for spatial queries.
 * @param v Second parameter coordinate.
 * @return Norm squared.
 */
double NormSquared(const Vec& v) {
    return glm::dot(v, v);
}

/**
 * @brief Computes the planar result for spatial queries.
 * @param points Points in model coordinates.
 * @param normal Normal direction in model space.
 * @param tolerance Maximum accepted geometric error.
 * @return Planar.
 */
std::vector<size_t> Planar(std::span<const Vec> points, const Vec& normal, double tolerance) {
    auto                n = glm::abs(normal);
    const int           k = n.x >= n.y && n.x >= n.z ? 0 : (n.y >= n.z ? 1 : 2);
    const int           u = (k + 1) % 3, v = (k + 2) % 3;
    std::vector<size_t> order(points.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](auto a, auto b) {
        return points[a][u] != points[b][u] ? points[a][u] < points[b][u]
                                            : points[a][v] < points[b][v];
    });
    std::vector<size_t> result;
    auto                append = [&](size_t id, size_t base) {
        while (result.size() >= base + 2) {
            const auto& p = points[result[result.size() - 2]];
            const auto  a = points[result.back()] - p, b = points[id] - p;
            if (a[u] * b[v] - a[v] * b[u] > tolerance) {
                break;
            }
            result.pop_back();
        }
        result.push_back(id);
    };
    for (auto id : order) {
        append(id, 0);
    }
    auto base = result.size() - 1;
    for (size_t i = order.size() - 1; i > 0; --i) {
        append(order[i - 1], base);
    }
    result.pop_back();
    return result;
}

/**
 * @brief Tracks directed edge ownership to locate the one-ring of the visible patch.
 * @param points Finite coordinates in input order.
 * @param seed Non-coplanar extreme point indices.
 * @param epsilon Signed distance tolerance in model units.
 * @return Consistently oriented hull triangles using input indices.
 * @throws std::domain_error Degenerate hull horizon.
 */
std::vector<Triangle>
Expand(std::span<const Vec> points, std::array<size_t, 4> seed, double epsilon) {
    const auto [a, b, c, d]      = seed;
    const auto          interior = (points[a] + points[b] + points[c] + points[d]) * 0.25;
    std::vector<Facet>  facets;
    std::vector<size_t> freeSlots, work;
    std::unordered_map<std::uint64_t, size_t> owner;
    auto key = [](size_t from, size_t to) { return (std::uint64_t(from) << 32) | to; };
    auto add = [&](size_t i, size_t j, size_t k) {
        Vec normal = glm::cross(points[j] - points[i], points[k] - points[i]);
        if (glm::dot(normal, interior - points[i]) > 0) {
            std::swap(i, j);
            normal = -normal;
        }
        if (NormSquared(normal) == 0) {
            throw std::domain_error("Degenerate hull horizon");
        }
        const size_t id = freeSlots.empty() ? facets.size() : freeSlots.back();
        if (freeSlots.empty()) {
            facets.emplace_back();
        } else {
            freeSlots.pop_back();
        }
        facets[id] = {
            {i, j, k},
            glm::normalize(normal), {},
            false
        };
        owner[key(i, j)] = id;
        owner[key(j, k)] = id;
        owner[key(k, i)] = id;
        return id;
    };
    auto distance = [&](size_t face, size_t point) {
        auto& f = facets[face];
        return glm::dot(f.normal_, points[point] - points[f.corners_[0]]);
    };
    auto assign = [&](size_t point, std::span<const size_t> candidates) {
        double best   = epsilon;
        size_t chosen = facets.size();
        for (auto f : candidates) {
            const auto value = distance(f, point);
            if (value > best) {
                chosen = f;
                best   = value;
            }
        }
        if (chosen < facets.size()) {
            auto& outside = facets[chosen].outside_;
            if (outside.empty()) {
                work.push_back(chosen);
            }
            outside.push_back(point);
        }
    };
    std::array start{add(a, b, c), add(a, d, b), add(b, d, c), add(c, d, a)};
    for (size_t p = 0; p < points.size(); ++p) {
        assign(p, start);
    }

    std::vector<size_t>                    visible, orphaned, fresh;
    std::vector<std::pair<size_t, size_t>> horizon;
    while (!work.empty()) {
        const auto id = work.back();
        work.pop_back();
        auto& outside = facets[id].outside_;
        if (outside.empty()) {
            continue;
        }
        const auto apex =
            *std::max_element(outside.begin(), outside.end(), [&](size_t x, size_t y) {
                return distance(id, x) < distance(id, y);
            });
        visible.clear();
        orphaned.clear();
        fresh.clear();
        horizon.clear();
        visible.push_back(id);
        facets[id].visible_ = true;

        /*
         * The visible region of a convex solid is connected. Only its boundary edges
         * need replacement triangles. Interior points can never become exterior again.
         */
        for (size_t i = 0; i < visible.size(); ++i) {
            auto& f = facets[visible[i]];
            for (int e = 0; e < 3; ++e) {
                const auto from = f.corners_[e], to = f.corners_[(e + 1) % 3];
                const auto neighbor = owner.at(key(to, from));
                if (facets[neighbor].visible_) {
                    continue;
                }
                if (distance(neighbor, apex) > epsilon) {
                    facets[neighbor].visible_ = true;
                    visible.push_back(neighbor);
                } else {
                    horizon.emplace_back(from, to);
                }
            }
            orphaned.insert(orphaned.end(), f.outside_.begin(), f.outside_.end());
        }

        for (auto f : visible) {
            const auto& t = facets[f].corners_;
            for (int e = 0; e < 3; ++e) {
                owner.erase(key(t[e], t[(e + 1) % 3]));
            }
            facets[f].outside_.clear();
            freeSlots.push_back(f);
        }

        for (auto [from, to] : horizon) {
            fresh.push_back(add(from, to, apex));
        }

        for (auto p : orphaned) {
            if (p != apex) {
                assign(p, fresh);
            }
        }
    }
    std::vector<Triangle> result;
    for (const auto& f : facets) {
        if (!f.visible_) {
            result.push_back(f.corners_);
        }
    }

    return result;
}
}

/**
 * @brief Discards the current contents.
 */
void ConvexHull::Clear() noexcept {
    input_.clear();
    vertices_.clear();
    faces_.clear();
}

/**
 * @brief Adds the point.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 */
void ConvexHull::AddPoint(float x, float y, float z) {
    AddPoint(glm::vec3{x, y, z});
}

/**
 * @brief Adds the point XYZ.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 */
void ConvexHull::AddPointXYZ(float x, float y, float z) {
    AddPoint(x, y, z);
}

/**
 * @brief Adds the point.
 * @param point Point in model coordinates.
 * @throws std::invalid_argument Non-finite convex hull point.
 */
void ConvexHull::AddPoint(const glm::vec3& point) {
    if (glm::any(glm::isnan(point)) || glm::any(glm::isinf(point))) {
        throw std::invalid_argument("Non-finite convex hull point");
    }
    input_.push_back(point);
    vertices_.clear();
    faces_.clear();
}

/**
 * @brief Retrieves the calc of the convex hull.
 * @return True if the requested operation succeeds.
 */
bool ConvexHull::Calc() {
    vertices_.clear();
    faces_.clear();
    if (input_.empty() || input_.size() > std::numeric_limits<std::uint32_t>::max()) {
        return false;
    }
    std::vector<Vec> points(input_.begin(), input_.end());
    Detail::Bounds   box;
    for (const auto& point : points) {
        box.Extend(point);
    }
    const auto extent = box.high_ - box.low_;
    const auto k =
        extent.x >= extent.y && extent.x >= extent.z ? 0 : (extent.y >= extent.z ? 1 : 2);
    const double epsilon = extent[k] * 1e-11;
    if (epsilon == 0) {
        vertices_.push_back(input_[0]);
        return true;
    }
    const auto extremes = std::minmax_element(
        points.begin(), points.end(), [k](const Vec& a, const Vec& b) { return a[k] < b[k]; });
    const size_t a = extremes.first - points.begin(), b = extremes.second - points.begin();
    auto         farthest = [&](auto score) {
        size_t result = 0;
        double best   = -1;
        for (size_t i = 0; i < points.size(); ++i) {
            double value = score(points[i] - points[a]);
            if (value > best) {
                best   = value;
                result = i;
            }
        }

        return result;
    };
    const auto edge = points[b] - points[a];
    const auto c = farthest([&](const Vec& delta) { return NormSquared(glm::cross(edge, delta)); });
    const auto normal = glm::cross(edge, points[c] - points[a]);
    if (glm::length(normal) <= epsilon * glm::length(edge)) {
        vertices_ = {input_[a], input_[b]};
        return true;
    }
    const auto d = farthest([&](const Vec& delta) { return std::abs(glm::dot(normal, delta)); });
    if (std::abs(glm::dot(normal, points[d] - points[a])) <= epsilon * glm::length(normal)) {
        for (auto p : Planar(points, normal, epsilon * extent[k])) {
            vertices_.push_back(input_[p]);
        }

        for (size_t i = 2; i < vertices_.size(); ++i) {
            faces_.push_back({0, i - 1, i});
        }

        return true;
    }
    faces_ = Expand(points, {a, b, c, d}, epsilon);
    std::vector<size_t> remap(points.size(), points.size());
    for (auto& triangle : faces_) {
        for (auto& id : triangle) {
            if (remap[id] == points.size()) {
                remap[id] = vertices_.size();
                vertices_.push_back(input_[id]);
            }
            id = remap[id];
        }
    }

    return true;
}

/**
 * @brief Retrieves the hull vertex.
 * @param index Zero-based element index.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return True if a matching element was found.
 */
bool ConvexHull::GetHullVertex(size_t index, float* x, float* y, float* z) const noexcept {
    if (index >= vertices_.size()) {
        return false;
    }
    const auto& point = vertices_[index];
    if (x) {
        *x = point.x;
    }
    if (y) {
        *y = point.y;
    }
    if (z) {
        *z = point.z;
    }

    return true;
}

/**
 * @brief Retrieves the hull vertex.
 * @param index Zero-based element index.
 * @param position Position in model coordinates.
 * @return True if a matching element was found.
 */
bool ConvexHull::GetHullVertex(size_t index, float position[3]) const noexcept {
    return position && GetHullVertex(index, position, position + 1, position + 2);
}

/**
 * @brief Retrieves the hull face.
 * @param index Zero-based element index.
 * @param indices Ordered index buffer.
 * @return True if a matching element was found.
 */
bool ConvexHull::GetHullFace(size_t index, size_t indices[3]) const noexcept {
    if (!indices || index >= faces_.size()) {
        return false;
    }
    std::copy_n(faces_[index].begin(), 3, indices);
    return true;
}
}
