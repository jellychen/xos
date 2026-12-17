/**
 * @file shell-projection.cc
 * @brief Projects exterior vertices under local orientation constraints and refines curved edges.
 */

#include "exterior-shell.h"
#include "base/math/nearest.h"
#include "boolean/shell-topology.h"

#include <algorithm>
#include <numeric>
#include <unordered_map>

namespace XOS::TS::Detail {
namespace {
using Vec  = glm::dvec3;
using Side = std::array<int, 2>;

/**
 * @brief Weights the unit normals of a vertex fan by the opening at its center.
 * @param points Points in model coordinates.
 * @param id Identifier in the owning collection.
 * @param fan Fan.
 * @param prior Prior.
 * @return Normal.
 */
Vec Normal(const std::vector<Vec>& points, int id, std::span<const Side> fan, Vec prior) {
    const Vec origin = points[id];
    Vec       sum(0);
    for (const auto& [a, b] : fan) {
        const Vec    u = points[a] - origin, v = points[b] - origin;
        const Vec    cross = glm::cross(u, v);
        const double area  = glm::length(cross);
        if (area > 0) {
            sum += cross * (std::atan2(area, std::abs(glm::dot(u, v))) / area);
        }
    }
    if (glm::length(sum) == 0) {
        return prior;
    }
    Vec        normal  = glm::normalize(sum);
    const bool initial = prior == Vec(0);
    for (const auto& [a, b] : fan) {
        const Vec    axis = glm::cross(points[a] - origin, points[b] - origin);
        const double next = glm::dot(normal, axis);
        if (next < 0) {
            if (initial) {
                normal -= axis * (next / glm::dot(axis, axis));
            } else {
                const double old = glm::dot(prior, axis);
                normal = old > 0 ? prior + (normal - prior) * (old / (old - next)) : prior;
            }
        }
    }

    return normal;
}

/**
 * @brief Slides a displacement along active constraints without flipping an incident triangle.
 * @param points Points in model coordinates.
 * @param id Identifier in the owning collection.
 * @param fan Fan.
 * @param target Target of the operation.
 * @param normals Normals.
 * @param minimumHeight Minimum height.
 */
void Move(
    std::vector<Vec>&     points,
    int                   id,
    std::span<const Side> fan,
    Vec                   target,
    std::span<const Vec>  normals,
    double                minimumHeight) {
    const Vec          position  = points[id];
    Vec                candidate = position;
    std::array<Vec, 3> basis;
    for (int rank = 0; rank < 3; ++rank) {
        Vec step = target - candidate;
        for (int i = 0; i < rank; ++i) {
            step -= basis[i] * glm::dot(basis[i], step);
        }
        if (glm::length(step) < minimumHeight * 1e-3) {
            break;
        }
        double fraction = 1;
        Vec    limiting(0);
        for (const auto& [a, b] : fan) {
            const Vec  edge   = points[b] - points[a];
            const auto before = glm::cross(edge, position - points[a]);
            for (const Vec& normal : {normals[id], normals[a], normals[b], before}) {
                const Vec    axis  = glm::cross(edge, normal);
                const double scale = glm::length(axis);
                const double slope = glm::dot(axis, step);
                if (slope <= scale * glm::length(step) * 1e-9) {
                    continue;
                }
                const double available = glm::dot(axis, points[a] - candidate);
                const double margin    = normal == before ? minimumHeight * scale : 0;
                if (available - margin < fraction * slope) {
                    fraction = std::max(0., available - margin) / slope;
                    limiting = axis / scale;
                }
            }
        }
        candidate += fraction * step;
        if (fraction == 1) {
            break;
        }

        for (int i = 0; i < rank; ++i) {
            limiting -= basis[i] * glm::dot(basis[i], limiting);
        }
        if (glm::length(limiting) < 1e-8) {
            break;
        }
        basis[rank] = glm::normalize(limiting);
    }
    const Vec rounded = glm::vec3(candidate);
    for (const auto& [a, b] : fan) {
        const Vec  x = glm::vec3(points[a]), y = glm::vec3(points[b]);
        const auto cross = glm::cross(y - x, rounded - x);
        if (glm::dot(cross, glm::cross(y - x, Vec(glm::vec3(position)) - x)) <= 0) {
            return;
        }
    }
    points[id] = candidate;
}

/**
 * @brief Performs the optimize step for polygon soup.
 * @param source Source geometry or buffer.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param tolerance Maximum accepted geometric error.
 * @param features Features.
 */
void Optimize(
    const TriangleProjector&            source,
    Boundary&                           mesh,
    double                              tolerance,
    const std::unordered_map<int, Vec>& features = {}) {
    const auto& limits  = source.Extents();
    auto        project = [&](Vec p) {
        Vec goal = source.Project(p);

        /*
         * Keep the two skins of an open planar input separated after float conversion.
         * Both would otherwise project to the same location along the rim.
         */
        for (int axis = 0; axis < 3; ++axis) {
            if (limits.low_[axis] == limits.high_[axis]) {
                const double gap = std::max(tolerance * 100, std::abs(goal[axis]) * 2e-7);
                goal[axis] += std::copysign(gap, p[axis] - goal[axis]);
            }
        }

        return goal;
    };
    std::vector<std::vector<Side>> fans(mesh.points_.size());
    for (size_t i = 0; i < mesh.corners_.size(); i += 3) {
        for (int j = 0; j < 3; ++j) {
            fans[mesh.corners_[i + j]].push_back(
                {mesh.corners_[i + (j + 1) % 3], mesh.corners_[i + (j + 2) % 3]});
        }
    }
    std::vector<std::pair<double, int>> active;
    std::vector<Vec>                    normals;
    std::vector<Vec>                    goals;
    goals.reserve(mesh.points_.size());
    for (size_t i = 0; i < mesh.points_.size(); ++i) {
        const auto& p = mesh.points_[i];
        normals.push_back(Normal(mesh.points_, i, fans[i], Vec(0)));
        const auto fixed = features.find(i);
        goals.push_back(fixed == features.end() ? project(p) : fixed->second);
        const double distance = Math::Nearest::Squared(goals.back() - p);
        if (distance > tolerance * tolerance) {
            active.emplace_back(distance, static_cast<int>(i));
        }
    }

    for (int iteration = 0; iteration < 5 && !active.empty(); ++iteration) {
        std::sort(active.rbegin(), active.rend());
        size_t count = 0;
        for (const auto [distance, id] : active) {
            Move(mesh.points_, id, fans[id], goals[id], normals, 100 * tolerance);
            normals[id]   = Normal(mesh.points_, id, fans[id], normals[id]);
            const auto& p = mesh.points_[id];
            if (!features.contains(id)) {
                goals[id] = project(p);
            }
            const double error = Math::Nearest::Squared(goals[id] - p);
            if (error > tolerance * tolerance && error < distance) {
                active[count++] = {error, id};
            }
        }
        active.resize(count);
    }
}

/**
 * @brief Gives both halfedges a common key, independent of traversal order.
 * @param a First operand.
 * @param b Second operand.
 * @return Edge key.
 */
uint64_t EdgeKey(int a, int b) {
    return (uint64_t(std::min(a, b)) << 32) | uint32_t(std::max(a, b));
}

/**
 * @brief Replaces long diagonals crossing a feature before inserting new vertices.
 * @param source Source geometry or buffer.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param threshold Limit used to accept a candidate.
 */
void Flip(const TriangleProjector& source, Boundary& mesh, double threshold) {
    const auto&                          p    = mesh.points_;
    auto&                                ids  = mesh.corners_;
    const auto                           next = [](size_t i) { return i % 3 == 2 ? i - 2 : i + 1; };
    std::unordered_map<uint64_t, size_t> sides;
    sides.reserve(ids.size() / 2);
    for (int pass = 0; pass < 8; ++pass) {
        std::vector<bool> changed(mesh.Count());
        sides.clear();
        for (size_t i = 0; i < ids.size(); ++i) {
            sides.emplace(EdgeKey(ids[i], ids[next(i)]), i);
        }
        bool any = false;
        for (size_t i = 0; i < ids.size(); ++i) {
            if (changed[i / 3]) {
                continue;
            }
            const int  a = ids[i], b = ids[next(i)];
            const auto j = sides.at(EdgeKey(a, b));
            if (j == i || changed[j / 3]) {
                continue;
            }
            const int c = ids[next(next(i))], d = ids[next(next(j))];
            if (c == d || sides.contains(EdgeKey(c, d)) ||
                Math::Nearest::Squared(p[a] - p[b]) <= Math::Nearest::Squared(p[c] - p[d])) {
                continue;
            }
            const Vec center = (p[a] + p[b]) * 0.5;
            if (Math::Nearest::Squared(source.Project(center) - center) <= threshold * threshold) {
                continue;
            }
            const auto oldNormal = glm::cross(p[b] - p[a], p[c] - p[d]);
            if (glm::dot(oldNormal, glm::cross(p[d] - p[a], p[c] - p[a])) <= 0 ||
                glm::dot(oldNormal, glm::cross(p[d] - p[c], p[b] - p[c])) <= 0) {
                continue;
            }
            ids[next(i)] = d;
            ids[next(j)] = c;
            sides.emplace(EdgeKey(c, d), i);
            any = changed[i / 3] = changed[j / 3] = true;
        }
        if (!any) {
            break;
        }
    }
}

/**
 * @brief Splits each edge selected by its midpoint error once across both incident triangles.
 * @param source Source geometry or buffer.
 * @param mesh Surface mesh whose connectivity and properties participate in the operation.
 * @param threshold Limit used to accept a candidate.
 * @return True if the requested operation succeeds.
 */
bool Refine(const TriangleProjector& source, Boundary& mesh, double threshold) {
    Flip(source, mesh, threshold);
    std::unordered_map<uint64_t, int> midpoint;
    std::unordered_map<int, Vec>      features;
    auto                              sample = [&](int a, int b) {
        const auto key            = EdgeKey(a, b);
        const auto [it, inserted] = midpoint.try_emplace(key, -1);
        if (inserted) {
            const auto p = (mesh.points_[a] + mesh.points_[b]) * 0.5;
            if (Math::Nearest::Squared(source.Project(p) - p) > threshold * threshold) {
                it->second = static_cast<int>(mesh.points_.size());
                mesh.points_.push_back(p);

                /*
                 * An edge spanning a crease must land on the intersection of both
                 * supporting planes. Reject intersections outside the input surface.
                 */
                size_t     left = 0, right = 0;
                const Vec  x = source.Project(mesh.points_[a], &left);
                const Vec  y = source.Project(mesh.points_[b], &right);
                const auto normal = [&](size_t index) {
                    const auto [u, v, w] = source.Face(index);
                    const auto n         = glm::cross(v - u, w - u);
                    return glm::length(n) > 0 ? glm::normalize(n) : Vec(0);
                };
                const auto   u = normal(left), v = normal(right), axis = glm::cross(u, v);
                const double det = glm::dot(axis, axis);
                if (det > 1e-12) {
                    const auto offset = (glm::dot(u, x - p) * glm::cross(v, axis) +
                                         glm::dot(v, y - p) * glm::cross(axis, u)) /
                                        det;
                    const Vec target = p + offset;
                    if (Math::Nearest::Squared(offset) <
                            9 * Math::Nearest::Squared(source.Project(p) - p) &&
                        Math::Nearest::Squared(source.Project(target) - target) <
                            threshold * threshold) {
                        features.emplace(it->second, target);
                    }
                }
            }
        }

        return it->second;
    };
    Boundary next;
    next.corners_.reserve(mesh.corners_.size());
    auto append = [&](int a, int b, int c) {
        next.corners_.insert(next.corners_.end(), {a, b, c});
        next.CloseLoop();
    };
    for (size_t f = 0; f < mesh.Count(); ++f) {
        const auto         loop = mesh.Loop(f);
        std::array<int, 3> m;
        int                splits = 0;
        for (int j = 0; j < 3; ++j) {
            m[j] = sample(loop[j], loop[(j + 1) % 3]);
            splits += m[j] >= 0;
        }
        if (splits == 0) {
            append(loop[0], loop[1], loop[2]);
        } else if (splits == 3) {
            for (int j = 0; j < 3; ++j) {
                append(loop[j], m[j], m[(j + 2) % 3]);
            }
            append(m[0], m[1], m[2]);
        } else {
            int j = 0;
            while (m[j] < 0 || m[(j + 2) % 3] >= 0) {
                ++j;
            }
            const auto a = loop[j], b = loop[(j + 1) % 3], c = loop[(j + 2) % 3];
            append(a, m[j], c);
            if (splits == 1) {
                append(m[j], b, c);
            } else {
                append(m[j], b, m[(j + 1) % 3]);
                append(m[j], m[(j + 1) % 3], c);
            }
        }
    }
    if (next.Count() == mesh.Count()) {
        return false;
    }
    next.points_ = std::move(mesh.points_);
    mesh         = std::move(next);
    Optimize(source, mesh, threshold * 1e-5, features);
    return true;
}
}

/**
 * @brief Projects the shell.
 * @param source Source geometry or buffer.
 * @param shell Shell.
 */
void ProjectShell(const TriangleProjector& source, Boundary& shell) {
    if (!shell.Count()) {
        return;
    }
    const auto   first  = shell.Loop(0);
    const double length = std::max(
        glm::length(shell.points_[first[0]] - shell.points_[first[1]]),
        glm::length(source.Extents().high_ - source.Extents().low_) * 0.04);
    Optimize(source, shell, length * 1e-8);
    for (int pass = 0; pass < 2; ++pass) {
        if (!Refine(source, shell, length * 1e-3)) {
            break;
        }
    }
    CloseShell(shell);
}
}
