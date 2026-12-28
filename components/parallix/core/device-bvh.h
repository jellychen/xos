/**
 * @file device-bvh.h
 * @brief Record a device-side Morton-ordered hierarchy over borrowed geometry.
 */

#ifndef PARALLIX_CORE_DEVICE_BVH_H
#define PARALLIX_CORE_DEVICE_BVH_H

#include "bvh.h"
#include "dispatch.h"

#include <memory>
#include <optional>
#include <variant>

namespace XOS::Parallix {

class Computer;

namespace IR {
class Builder;
}  // namespace IR

/**
 * @brief Rebuild on each submission. Geometry must remain live through completion.
 */
class DeviceBvh final {
public:

    /**
     * @brief Borrow rows of six box or nine triangle coordinates.
     * @param geometry Finite N by 6 ordered bounds or N by 9 triangle vertices.
     * @throws std::invalid_argument For an invalid layout.
     * @throws std::length_error For excessive storage requirements.
     */
    explicit DeviceBvh(const View& geometry);

    /**
     * @brief Build triangles from borrowed vertex views and an owned copy of the topology.
     * @param points Finite N by 3 positions. Storage must survive every submission.
     * @param indices Three vertex IDs per face in winding order. Copied on construction.
     * @param velocities Optional finite N by 3 velocities with the same lifetime as points.
     * @throws std::invalid_argument For invalid shapes or indices.
     * @throws std::length_error For excessive storage requirements.
     */
    DeviceBvh(
        const View&                    points,
        std::span<const std::uint32_t> indices,
        std::optional<View>            velocities = std::nullopt);

    /**
     * @brief Borrow box primitives for device construction.
     * @param boxes Finite bounds with ordered corners in primitive order.
     * @throws std::length_error For excessive storage requirements.
     */
    explicit DeviceBvh(std::span<const Bounds> boxes);

    /**
     * @brief Borrow mesh primitives for device construction.
     * @param triangles Finite triangle positions in winding order.
     * @throws std::length_error For excessive storage requirements.
     */
    explicit DeviceBvh(std::span<const Triangle> triangles);

    /**
     * @brief Declare the hierarchy inside a query kernel.
     * @return Graph handle accepted by all packed BVH queries.
     * @throws std::logic_error Outside kernel scope or for a duplicate binding.
     */
    [[nodiscard]] Value Bind() const;

    /**
     * @brief Bind the build output to a query assembled with explicit IR.
     * @param graph Destination builder. It retains only the binding and its word count.
     * @return Graph-local ID for spatial calls submitted with this build plan.
     * @throws std::length_error If the instruction ID space is exhausted.
     */
    [[nodiscard]] std::uint32_t Bind(IR::Builder& graph) const;

    /**
     * @brief Inspect build programs for backend code generation.
     * @return Frozen stages in execution order, borrowed for this object's lifetime.
     */
    [[nodiscard]] std::span<const Kernel> Stages() const noexcept {
        return stages_ ? std::span<const Kernel>(*stages_) : std::span<const Kernel>{};
    }

private:

    friend class Computer;

    /**
     * @brief Borrow device topology until the build submission.
     * @param points Resident XYZ positions.
     * @param indices Flat or F by 3 unsigned words stored in float lanes.
     * @param velocities Optional resident XYZ velocities.
     * @throws std::invalid_argument For incompatible shapes.
     * @throws std::length_error For excessive storage requirements.
     */
    DeviceBvh(
        std::in_place_t,
        const View&         points,
        const View&         indices,
        std::optional<View> velocities);

    /**
     * @brief Check packed addressing and record each distinct kernel once.
     * @param count Number of primitives.
     * @param mesh Whether the table includes triangle positions.
     * @param indexed Whether to retain an original vertex block, even if empty.
     * @throws std::length_error For excessive storage requirements.
     */
    void Record(std::size_t count, bool mesh, bool indexed = false);

    /**
     * @brief Execute construction and an optional consumer in one device batch.
     * @param computer Selected device.
     * @param query Optional consumer. A null pointer requests construction alone.
     * @param dispatch Query bindings excluding the hierarchy.
     * @param destination Optional native build target owned by this computer.
     * @return Packed snapshot when neither target nor consumer was supplied, otherwise empty.
     * @throws std::invalid_argument For inconsistent arguments.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] std::vector<std::uint32_t> Submit(
        const Computer&       computer,
        const Kernel*         query,
        const Dispatch&       dispatch,
        Detail::DeviceMemory* destination = nullptr) const;

    /**
     * @brief Borrowed input refreshed on every submission.
     */
    std::variant<View, std::span<const Bounds>, std::span<const Triangle>> geometry_;

    /**
     * @brief Immutable original vertex IDs, including all uses of shared vertices.
     */
    std::vector<std::uint32_t> indices_;

    /**
     * @brief Resident topology, validated during the center reduction.
     */
    std::optional<View> device_indices_;

    /**
     * @brief Optional per-vertex velocity view refreshed at submission.
     */
    std::optional<View> velocities_;

    /**
     * @brief Number of original indexed points, including unused vertices.
     */
    std::uint32_t point_count_ = 0;

    /**
     * @brief Primitive count before sort padding.
     */
    std::uint32_t count_ = 0;

    /**
     * @brief Packed primitive width, distinguishing even empty input kinds.
     */
    std::uint32_t stride_ = 0;

    /**
     * @brief Exact storage length compatible with Bvh::Words.
     */
    std::uint32_t words_ = 0;

    /**
     * @brief Bounds, key generation, comparison, leaves and parent merge.
     */
    std::shared_ptr<const std::vector<Kernel>> stages_;
};

}  // namespace XOS::Parallix

#endif
