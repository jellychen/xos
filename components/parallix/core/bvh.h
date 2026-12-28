/**
 * @file bvh.h
 * @brief Own a packed, stackless bounding volume hierarchy for portable kernel queries.
 */

#ifndef PARALLIX_CORE_BVH_H
#define PARALLIX_CORE_BVH_H

#include "point.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Inclusive lower and upper corners.
 */
using Bounds = std::array<Point3, 2>;

/**
 * @brief Three triangle vertices in winding order.
 */
using Triangle = std::array<Point3, 3>;

/**
 * @brief Build on the host and bind Words() to a graph table. Copies own their data.
 * Calls to Refit require exclusive access, including against in-flight launches.
 */
class Bvh final {
public:

    /**
     * @brief Build a tree over axis-aligned boxes in original primitive order.
     * @param boxes Borrowed finite bounds with ordered corners. May be empty.
     * @param groups Optional group IDs in original primitive order.
     * @throws std::invalid_argument For invalid boxes or a mismatched group count.
     * @throws std::length_error For a tree exceeding 32-bit addressing.
     */
    explicit Bvh(std::span<const Bounds> boxes, std::span<const std::int32_t> groups = {});

    /**
     * @brief Build a mesh tree and retain its triangle data for exact ray tests.
     * @param triangles Borrowed triangles with finite positions. May be empty.
     * @param groups Optional group IDs in original primitive order.
     * @throws std::invalid_argument For invalid vertices or a mismatched group count.
     * @throws std::length_error For a tree exceeding 32-bit addressing.
     */
    explicit Bvh(std::span<const Triangle> triangles, std::span<const std::int32_t> groups = {});

    /**
     * @brief Build an indexed mesh, preserving original points, IDs and optional velocities.
     * @param points Original positions, including points unused by the topology.
     * @param indices Three vertex IDs per face in winding order.
     * @param velocities Optional velocities, one per vertex.
     * @param groups Optional group IDs in original primitive order.
     * @throws std::invalid_argument For inconsistent topology or nonfinite coordinates.
     * @throws std::length_error If the packed mesh exceeds word addressing.
     */
    Bvh(std::span<const Point3>        points,
        std::span<const std::uint32_t> indices,
        std::span<const Point3>        velocities = {},
        std::span<const std::int32_t>  groups     = {});

    /**
     * @brief Refit an indexed snapshot without changing its topology or attribute layout.
     * @param points Original positions, including points unused by the topology.
     * @param velocities Optional velocities, one per vertex.
     * @throws std::invalid_argument For incompatible positions, velocities or mesh type.
     */
    void RefitIndexed(std::span<const Point3> points, std::span<const Point3> velocities = {});

    /**
     * @brief Update every bounding box without changing topology or primitive IDs.
     * @param boxes One box per original primitive in input order.
     * @throws std::invalid_argument For an invalid size, primitive kind or box.
     */
    void Refit(std::span<const Bounds> boxes);

    /**
     * @brief Update vertices and propagate bounds from leaves to the root.
     * @param triangles One triangle per original primitive in input order.
     * @throws std::invalid_argument For an invalid size, primitive kind or vertex.
     */
    void Refit(std::span<const Triangle> triangles);

    /**
     * @brief Borrow immutable table storage through the end of a synchronous submission.
     * @return Packed view valid until the next mutation or destruction.
     */
    [[nodiscard]] std::span<const std::uint32_t> Words() const noexcept {
        return words_;
    }

private:

    friend class Computer;
    friend class ResidentBvh;

    /**
     * @brief Preorder nodes followed by optional face data. Offsets are in words.
     */
    std::vector<std::uint32_t> words_;
};

}  // namespace XOS::Parallix

#endif
