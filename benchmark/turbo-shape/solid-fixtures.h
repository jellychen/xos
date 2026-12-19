/**
 * @file solid-fixtures.h
 * @brief Closed reference boundaries for analytic volume and performance comparisons.
 */

#ifndef TS_TEST_SOLID_FIXTURES_H
#define TS_TEST_SOLID_FIXTURES_H

#include <boolean/csg.h>
#include <boolean/csg-polygon-builder.h>
#include <boolean/csg-polygon-mesh-adapter.h>

#include <map>
#include <set>
#include <vector>
#include <algorithm>
#include <numbers>

namespace XOS::TS::Test {
using Solid = std::shared_ptr<CsgPolygon>;

/**
 * @brief Exercises box in the solid fixtures.
 * @param low Low.
 * @param high High.
 * @return Computed solid.
 */
inline Solid Box(glm::vec3 low, glm::vec3 high) {
    CsgPolygonBuilder builder;
    for (int i = 0; i < 8; ++i) {
        builder.AddVertex(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z);
    }
    builder.AddFace(0, 2, 3, 1);
    builder.AddFace(4, 5, 7, 6);
    builder.AddFace(0, 4, 6, 2);
    builder.AddFace(1, 3, 7, 5);
    builder.AddFace(0, 1, 5, 4);
    builder.AddFace(2, 6, 7, 3);
    return builder.Build();
}

/**
 * @brief Exercises sphere in the solid fixtures.
 * @param steps Number of steps to take.
 * @param center Center in model coordinates.
 * @param radius Radius in model units.
 * @return Sphere.
 */
inline Solid Sphere(int steps, glm::vec3 center, float radius = 1.f) {
    CsgPolygonBuilder builder;
    const auto        north = builder.AddVertex(center + glm::vec3(0, 0, radius));
    const auto        south = builder.AddVertex(center - glm::vec3(0, 0, radius));
    auto              index = [&](int ring, int i) { return 2 + (ring - 1) * steps + (i % steps); };
    for (int ring = 1; ring < steps / 2; ++ring) {
        const double theta = 2 * std::numbers::pi * ring / steps;
        for (int i = 0; i < steps; ++i) {
            const double phi = 2 * std::numbers::pi * i / steps;
            builder.AddVertex(
                center + radius * glm::vec3(
                                      std::sin(theta) * std::cos(phi),
                                      std::sin(theta) * std::sin(phi),
                                      std::cos(theta)));
        }
    }

    for (int i = 0; i < steps; ++i) {
        builder.AddFace(north, index(1, i), index(1, i + 1));
        for (int r = 1; r < steps / 2 - 1; ++r) {
            const int a = index(r, i), b = index(r + 1, i), c = index(r + 1, i + 1),
                      d = index(r, i + 1);
            builder.AddFace(a, b, c);
            builder.AddFace(a, c, d);
        }
        builder.AddFace(south, index(steps / 2 - 1, i + 1), index(steps / 2 - 1, i));
    }

    return builder.Build();
}

/**
 * @brief Measure for regression tests.
 */
class Measure final : public CsgPolygonMeshAdapter {
public:

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void NewVertex(float x, float y, float z) override {
        points_.emplace_back(x, y, z);
        links_.emplace_back();
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param indices Ordered index buffer.
     * @param count Number of entries to process.
     */
    void NewFace(const int* indices, unsigned count) override {
        /*
         * Separate solids have independent index spaces. Preserve the actual
         * coincident coordinates while measuring their disjoint link graphs.
         */
        std::vector<int> shifted;
        if (base_) {
            shifted.reserve(count);
            for (unsigned i = 0; i < count; ++i) {
                shifted.push_back(indices[i] + base_);
            }
            indices = shifted.data();
        }
        ++faces_;
        glm::dvec3 normal(0);
        for (unsigned i = 1; i + 1 < count; ++i) {
            normal += glm::cross(
                points_[indices[i]] - points_[indices[0]],
                points_[indices[i + 1]] - points_[indices[0]]);
        }
        if (!(glm::dot(normal, normal) > 0)) {
            ++degenerate_;
        }
        if (count < 3 || std::set<int>(indices, indices + count).size() != count) {
            ++repeated_;
        }

        for (unsigned i = 0; i < count; ++i) {
            int a = indices[i], b = indices[(i + 1) % count];
            degenerate_ += points_.at(a) == points_.at(b);
            ++edges_[{a, b}];
            links_.at(a).emplace_back(indices[(i + count - 1) % count], b);
            if (i > 0 && i + 1 < count) {
                volume_ +=
                    glm::dot(points_.at(indices[0]), glm::cross(points_.at(a), points_.at(b))) / 6.;
            }
        }
    }

    /**
     * @brief Exercises unpaired in the solid fixtures.
     * @return Unpaired.
     */
    [[nodiscard]] size_t Unpaired() const {
        size_t unpaired = 0;
        for (const auto& [edge, count] : edges_) {
            auto opposite = edges_.find({edge.second, edge.first});
            if (opposite == edges_.end() || opposite->second != 1 || count != 1 ||
                edge.first == edge.second) {
                ++unpaired;
            }
        }

        return unpaired;
    }

    /**
     * @brief Counts vertices whose oriented neighbor links do not form one simple cycle.
     * @return Number of orphaned, branched or pinched vertices.
     */
    [[nodiscard]] size_t BrokenFans() const {
        size_t broken = 0;
        for (const auto& links : links_) {
            if (links.empty()) {
                ++broken;
                continue;
            }
            const int start   = links.front().first;
            int       current = start;
            size_t    visited = 0;
            do {
                auto next = std::find_if(links.begin(), links.end(), [&](const auto& link) {
                    return link.first == current;
                });
                if (next == links.end()) {
                    break;
                }
                current = next->second;
                ++visited;
            } while (current != start && visited < links.size());
            if (visited != links.size() || current != start) {
                ++broken;
            }
        }

        return broken;
    }

    /**
     * @brief Degenerate.
     */
    size_t degenerate_ = 0;

    /**
     * @brief Index offset of the current solid in the accumulated point array.
     */
    int base_ = 0;

    /**
     * @brief Appends independent boundaries without welding contact vertices.
     * @param parts Closed solids in source order, possibly empty.
     */
    void Accumulate(const std::vector<CsgPolygon>& parts) {
        for (const auto& part : parts) {
            base_ = static_cast<int>(points_.size());
            part.LoopAsMeshSoup(this);
        }
    }

    /**
     * @brief Repeated.
     */
    size_t repeated_ = 0;

    /**
     * @brief Polygon data in face order.
     */
    size_t faces_ = 0;

    /**
     * @brief Links in storage order.
     */
    std::vector<std::vector<std::pair<int, int>>> links_;

    /**
     * @brief Point coordinates in model space.
     */
    std::vector<glm::dvec3> points_;

    /**
     * @brief Edges in storage order.
     */
    std::map<std::pair<int, int>, int> edges_;

    /**
     * @brief Accumulated signed volume in cubic model units.
     */
    double volume_ = 0;
};

/**
 * @brief Exercises the single-solid API first and requires a contact witness for a partition.
 * @param a First operand.
 * @param b Second operand.
 * @param op Requested operation.
 * @param parts Measured independent solids.
 * @return False if an ordinary result was rejected or the pieces do not actually touch.
 */
inline bool Solve(const Solid& a, const Solid& b, Boolean op, std::vector<CsgPolygon>& parts) {
    CsgPolygon single;
    if (Compute(a.get(), b.get(), &single, op)) {
        parts.clear();
        if (!single.Empty()) {
            parts.push_back(std::move(single));
        }
        return true;
    }
    if ((op != Boolean::UNION && op != Boolean::XOR) || !ComputeParts(*a, *b, parts, op) ||
        parts.size() != 2) {
        return false;
    }

    /*
     * Require a shared position across the two distinct boundaries. A
     * solver that simply refuses ordinary unions cannot pass this test.
     */
    Measure first, second;
    parts[0].LoopAsMeshSoup(&first);
    parts[1].LoopAsMeshSoup(&second);
    std::set<std::array<double, 3>> points;
    for (auto p : first.points_) {
        points.insert({p.x, p.y, p.z});
    }
    return std::any_of(second.points_.begin(), second.points_.end(), [&](auto p) {
        return points.contains({p.x, p.y, p.z});
    });
}

}

#endif
