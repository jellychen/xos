/**
 * @file computer.h
 * @brief Bind host and resident work to one device without exposing SDK types.
 */

#ifndef PARALLIX_CORE_COMPUTER_H
#define PARALLIX_CORE_COMPUTER_H

#include "array-binding.h"
#include "array-traffic.h"
#include "device.h"
#include "device-array.h"
#include "map-expression.h"
#include "nodes/math.h"
#include "resident-bvh.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <cstdint>
#include <tuple>
#include <functional>
#include <initializer_list>
#include <memory>
#include <span>
#include <type_traits>
#include <vector>
#include <utility>

namespace XOS::Parallix {

class Kernel;
class DeviceBvh;
class Bvh;
class TaskGraph;
class View;
struct Dispatch;

namespace Detail {
struct Invocation;
struct ResidentContext;
}

/**
 * @brief Initialize one execution target. Copies share native state. Synchronous
 * calls may use independent arrays concurrently. Device choice cannot change.
 */
class Computer final {
public:

    /**
     * @brief Initialize a device returned by discovery or chosen explicitly.
     * @param device Backend and adapter ordinal. The display name is informational.
     * @throws std::invalid_argument For an unavailable target.
     * @throws std::runtime_error For driver initialization failure.
     */
    explicit Computer(const Device& device);

    /**
     * @brief Initialize an adapter on a selected backend.
     * @param backend Execution API.
     * @param index Backend-local device ordinal, starting at zero.
     * @throws std::invalid_argument For an unavailable target.
     * @throws std::runtime_error For driver initialization failure.
     */
    explicit Computer(Backend backend, std::uint32_t index = 0);

    /**
     * @brief Inspect the bound device.
     * @return Borrowed selection valid for this computer’s lifetime.
     */
    [[nodiscard]] const Device& Target() const noexcept;

    /**
     * @brief Check whether this computer can retain float arrays across launches.
     * @return True for a backend with native persistent storage.
     */
    [[nodiscard]] bool SupportsDeviceArrays() const noexcept;

    /**
     * @brief Copy a float array into a new resident allocation once.
     * @param values Host data borrowed only during this call.
     * @return A shared handle tied to this computer.
     * @throws std::invalid_argument For unsupported targets or sizes.
     * @throws std::runtime_error On device allocation failure.
     */
    [[nodiscard]] DeviceArray Upload(std::span<const float> values) const;

    /**
     * @brief Create an array directly from a list of initial values.
     * @param values Elements copied before returning.
     * @return Resident array ready to use in Map or Run.
     * @throws std::invalid_argument For unsupported targets or sizes.
     * @throws std::runtime_error On device allocation or transfer failure.
     */
    [[nodiscard]] DeviceArray Upload(std::initializer_list<float> values) const {
        return Upload(std::span<const float>(values));
    }

    /**
     * @brief Allocate zero-initialized resident storage without an input vector.
     * @param size Number of float elements.
     * @return A shared handle tied to this computer.
     * @throws std::invalid_argument For unsupported targets or sizes.
     * @throws std::runtime_error On device allocation failure.
     */
    [[nodiscard]] DeviceArray Zeros(std::size_t size) const;

    /**
     * @brief Replace an existing allocation's contents after prior device uses complete.
     * @param array Resident destination.
     * @param values Equal-length host source.
     * @throws std::invalid_argument For a foreign handle or length mismatch.
     * @throws std::runtime_error On deferred device failure.
     */
    void Write(const DeviceArray& array, std::span<const float> values) const;

    /**
     * @brief Wait for queued operations and fetch one resident array.
     * @param array Resident source.
     * @return Independent host snapshot.
     * @throws std::invalid_argument For a foreign handle.
     * @throws std::runtime_error On deferred device failure.
     */
    [[nodiscard]] std::vector<float> Read(const DeviceArray& array) const;

    /**
     * @brief Copy the current result into existing host storage.
     * @param array Resident source.
     * @param result Equal-length destination.
     * @throws std::invalid_argument For a foreign handle or length mismatch.
     * @throws std::runtime_error On deferred device failure.
     */
    void Read(const DeviceArray& array, std::span<float> result) const;

    /**
     * @brief Complete previously submitted resident work without copying any results.
     * @throws std::runtime_error On deferred device failure.
     */
    void Synchronize() const;

    /**
     * @brief Inspect logical array transfers without waiting for GPU completion.
     * @return Cumulative counts shared by copies of this computer.
     */
    [[nodiscard]] ArrayTraffic ArrayTransfers() const;

    /**
     * @brief Bind resident arrays in program order. Supported GPUs queue consecutive launches.
     * @param program Frozen kernel or task graph.
     * @param arrays Handles owned by this computer, in declaration order.
     * @param parameters Scalar values copied before return.
     * @throws std::invalid_argument For invalid bindings or unsupported targets.
     * @throws std::runtime_error On compilation or device failure.
     */
    template <typename Program>
        requires(std::same_as<Program, Kernel> || std::same_as<Program, TaskGraph>)
    void Run(
        const Program&                     program,
        std::initializer_list<DeviceArray> arrays,
        std::initializer_list<float>       parameters = {}) const {
        RunResident(program, arrays, parameters);
    }

    /**
     * @brief Run one kernel or graph over a resident array or a range of handles.
     * @param program Frozen kernel or task graph.
     * @param arrays One handle or a contiguous sequence of handles.
     * @param parameters Scalar parameters in declaration order.
     * @throws std::invalid_argument For invalid bindings or unsupported targets.
     * @throws std::runtime_error On compilation or device failure.
     */
    template <typename Program, typename Arrays>
        requires(
            (std::same_as<Program, Kernel> || std::same_as<Program, TaskGraph>) &&
            (std::same_as<std::remove_cvref_t<Arrays>, DeviceArray> ||
             std::convertible_to<const Arrays&, std::span<const DeviceArray>>))
    void Run(const Program& program, const Arrays& arrays, std::span<const float> parameters = {})
        const {
        if constexpr (std::same_as<std::remove_cvref_t<Arrays>, DeviceArray>) {
            RunResident(program, {&arrays, 1}, parameters);
        } else {
            RunResident(program, arrays, parameters);
        }
    }

    /**
     * @brief Run synchronously on a specific backend and ordinal.
     * @param kernel Frozen program.
     * @param dispatch Host bindings borrowed for this call.
     * @throws std::invalid_argument For invalid bindings or target selection.
     * @throws std::runtime_error For compilation or device failure.
     */
    void Run(const Kernel& kernel, const Dispatch& dispatch) const;

    /**
     * @brief Infer the launch size from equal-length arrays.
     * @param kernel Frozen program.
     * @param buffers Borrowed arrays in declaration order.
     * @param parameters Scalar arguments in declaration order.
     * @param tables Read-only word tables, each with an independent extent.
     * @param atomics Writable unsigned arrays for atomic operations.
     * @throws std::invalid_argument For inconsistent inputs or an unavailable target.
     * @throws std::runtime_error For compiler or device failure.
     */
    void Run(
        const Kernel&                                         kernel,
        std::initializer_list<std::span<float>>               buffers,
        std::initializer_list<float>                          parameters = {},
        std::initializer_list<std::span<const std::uint32_t>> tables     = {},
        std::initializer_list<std::span<std::uint32_t>>       atomics    = {}) const;

    /**
     * @brief Replay an ordered task graph synchronously on the bound device.
     * @param graph Immutable task graph.
     * @param dispatch Shared logical domain and bindings in first-use order, borrowed for this
     * call.
     * @throws std::invalid_argument For inconsistent bindings or invalid launch dimensions.
     * @throws std::runtime_error On device failure. Partial results are unspecified.
     */
    void Run(const TaskGraph& graph, const Dispatch& dispatch) const;

    /**
     * @brief Replay tasks with a shared extent inferred from the first float array.
     * @param graph Immutable task graph.
     * @param buffers Borrowed float arrays in first-use order.
     * @param parameters Borrowed scalar parameters in first-use order.
     * @param tables Borrowed read-only tables in first-use order.
     * @param atomics Borrowed atomic arrays in first-use order.
     * @throws std::invalid_argument For inconsistent bindings or invalid launch dimensions.
     * @throws std::runtime_error On device failure. Partial results are unspecified.
     */
    void Run(
        const TaskGraph&                                      graph,
        std::initializer_list<std::span<float>>               buffers,
        std::initializer_list<float>                          parameters = {},
        std::initializer_list<std::span<const std::uint32_t>> tables     = {},
        std::initializer_list<std::span<std::uint32_t>>       atomics    = {}) const;

    /**
     * @brief Infer the domain from the first writable view or the first input when all are
     * read-only.
     * @param kernel Frozen kernel.
     * @param views Borrowed array views in declaration order.
     * @param parameters Runtime scalar values.
     * @param tables Borrowed word tables.
     * @param atomics Borrowed atomic arrays.
     * @throws std::invalid_argument For inconsistent domains or bindings.
     * @throws std::runtime_error For compilation or execution failure.
     */
    void Run(
        const Kernel&                                         kernel,
        std::initializer_list<View>                           views,
        std::initializer_list<float>                          parameters = {},
        std::initializer_list<std::span<const std::uint32_t>> tables     = {},
        std::initializer_list<std::span<std::uint32_t>>       atomics    = {}) const;

    /**
     * @brief Infer the domain from the first writable view or the first input when all are
     * read-only.
     * @param graph Frozen task sequence.
     * @param views Borrowed array views in first-use order.
     * @param parameters Runtime scalar values.
     * @param tables Borrowed word tables.
     * @param atomics Borrowed atomic arrays.
     * @throws std::invalid_argument For inconsistent domains or bindings.
     * @throws std::runtime_error For compilation or execution failure.
     */
    void Run(
        const TaskGraph&                                      graph,
        std::initializer_list<View>                           views,
        std::initializer_list<float>                          parameters = {},
        std::initializer_list<std::span<const std::uint32_t>> tables     = {},
        std::initializer_list<std::span<std::uint32_t>>       atomics    = {}) const;

    /**
     * @brief Apply independent scalar updates in one device loop without intermediate arrays.
     * @param input Resident initial state, borrowed during recording and unchanged by the update.
     * @param steps Number of applications per element, in the unsigned 32-bit range.
     * @param update Pure FP32 expression recorded once for positive counts and never retained.
     * @return Independent resident result with the input shape, a copy for zero steps.
     * @throws std::invalid_argument For a foreign input, invalid count or missing callback.
     * @throws std::logic_error For invalid node expressions.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] DeviceArray Iterate(
        const DeviceArray&                 input,
        std::int64_t                       steps,
        const std::function<Value(Value)>& update) const;

    /**
     * @brief Map FP32 inputs to resident outputs, uploading each borrowed host input once.
     * @param first First device array, braced FP32 list or borrowed contiguous FP32 range.
     * @param rest Device arrays or host inputs followed by a scalar or multi-result expression.
     * @return A device handle or a fixed array of handles in the expression's order.
     * @details Vector2 and Vector3 produce separate component arrays in a single
     * submission. Shared tiles export logical elements with zero padding per group.
     * @throws std::logic_error For invalid arrays, sizes or expressions.
     * @throws std::runtime_error For device failure.
     */
    template <typename First = std::initializer_list<float>, typename... Args>
        requires(
            sizeof...(Args) > 0 && (std::same_as<First, DeviceArray> ||
                                    std::convertible_to<const First&, std::span<const float>>))
    [[nodiscard]] auto Map(const First& first, Args&&... rest) const {
        /*
         * Expand the input handles while keeping the final callable borrowed
         * only through recording. A value result retains no host references.
         */
        auto args = std::forward_as_tuple(first, rest...);
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            const auto bind = [&]<typename T>(const T& source) {
                if constexpr (std::same_as<T, DeviceArray>) {
                    return source;
                } else {
                    return Upload(std::span<const float>(source));
                }
            };
            const std::array inputs{bind(std::get<I>(args))...};
            const auto       invoke = [&](std::span<const Value> values) {
                return Detail::MapResult(
                    std::invoke(std::get<sizeof...(I)>(args), Value(values[I])...));
            };
            using Result = decltype(invoke({}));
            if constexpr (std::same_as<Result, Value>) {
                auto out = MapResident(inputs, 1, [&](auto values, auto results) {
                    results.front() = invoke(values);
                });
                return std::move(out.front());
            } else {
                constexpr auto kCount = std::tuple_size_v<Result>;
                static_assert(
                    kCount && std::same_as<Result, std::array<Value, kCount>>,
                    "Map expects a scalar node or a nonempty array of scalar nodes");
                auto out = MapResident(inputs, kCount, [&](auto values, auto results) {
                    std::ranges::copy(invoke(values), results.begin());
                });
                return [&]<std::size_t... J>(std::index_sequence<J...>) {
                    return std::array{std::move(out[J])...};
                }(std::make_index_sequence<kCount>{});
            }
        }(std::make_index_sequence<sizeof...(Args)>{});
    }

    /**
     * @brief Accept a braced second input that a forwarding parameter cannot deduce.
     * @param first Device array, braced list or contiguous FP32 range.
     * @param second Borrowed FP32 values uploaded during this call.
     * @param expression Formula receiving one scalar node per input.
     * @return Resident result or fixed array of resident results.
     * @throws std::logic_error For invalid arrays, sizes or expressions.
     * @throws std::runtime_error For device failure.
     */
    template <typename First = std::initializer_list<float>, typename Expression>
    [[nodiscard]] auto
    Map(const First& first, std::initializer_list<float> second, Expression&& expression) const {
        return Map(first, std::span<const float>(second), std::forward<Expression>(expression));
    }

    /**
     * @brief Map equal-length arrays to one or more outputs in one dispatch.
     * @param first First borrowed float array.
     * @param rest Additional arrays followed by a callable taking one node per array.
     * @return An owned vector for a scalar node or one vector per std::array entry.
     * @throws std::logic_error For invalid sizes or expressions.
     * @throws std::runtime_error For backend failures.
     */
    template <typename... Args>
        requires(sizeof...(Args) > 0)
    [[nodiscard]] auto MapHost(std::span<const float> first, Args&&... rest) const {
        return Detail::MapExpression(
            *this,
            std::forward_as_tuple(first, rest...),
            std::make_index_sequence<sizeof...(Args)>{});
    }

    /**
     * @brief Map equal-length arrays to one or more outputs in one dispatch.
     * @param first First borrowed double array.
     * @param rest Additional arrays followed by a callable taking one node per array.
     * @return An owned vector for a scalar node or one vector per std::array entry.
     * @throws std::logic_error For invalid sizes or expressions.
     * @throws std::runtime_error For backend failures.
     */
    template <typename... Args>
        requires(sizeof...(Args) > 0)
    [[nodiscard]] auto MapHost(std::span<const double> first, Args&&... rest) const {
        return Detail::MapExpression(
            *this,
            std::forward_as_tuple(first, rest...),
            std::make_index_sequence<sizeof...(Args)>{});
    }

    /**
     * @brief Map binary32 arrays with per-kernel options.
     * @param options Recording and optimization policy.
     * @param first Borrowed first column, from a vector, array or span.
     * @param rest Remaining columns followed by the expression builder.
     * @return One owned vector per result, or a single vector for a scalar.
     * @throws std::logic_error For invalid arguments, graphs or a device policy mismatch.
     * @throws std::runtime_error For backend failures.
     */
    template <typename... Args>
        requires(sizeof...(Args) > 0)
    [[nodiscard]] auto MapHost(KernelOptions options, std::span<const float> first, Args&&... rest)
        const {
        return Detail::MapExpression(
            *this,
            std::forward_as_tuple(first, rest...),
            std::make_index_sequence<sizeof...(Args)>{},
            options);
    }

    /**
     * @brief Map binary64 arrays with per-kernel options.
     * @param options Recording and optimization policy.
     * @param first Borrowed first column, from a vector, array or span.
     * @param rest Remaining columns followed by the expression builder.
     * @return One owned vector per result, or a single vector for a scalar.
     * @throws std::logic_error For invalid arguments, graphs or a device policy mismatch.
     * @throws std::runtime_error For backend failures.
     */
    template <typename... Args>
        requires(sizeof...(Args) > 0)
    [[nodiscard]] auto MapHost(KernelOptions options, std::span<const double> first, Args&&... rest)
        const {
        return Detail::MapExpression(
            *this,
            std::forward_as_tuple(first, rest...),
            std::make_index_sequence<sizeof...(Args)>{},
            options);
    }

    /**
     * @brief Map binary32 arrays with an explicit math contract.
     * @param math Use WARP_CPU for host library calls on a CPU device.
     * @param first Borrowed first column, from a vector, array or span.
     * @param rest Remaining columns followed by the expression builder.
     * @return One owned vector per result, or a single vector for a scalar.
     * @throws std::logic_error For invalid arguments, graphs or a device policy mismatch.
     * @throws std::runtime_error For backend failures.
     */
    template <typename... Args>
        requires(sizeof...(Args) > 0)
    [[nodiscard]] auto MapHost(MathMode math, std::span<const float> first, Args&&... rest) const {
        return Detail::MapExpression(
            *this,
            std::forward_as_tuple(first, rest...),
            std::make_index_sequence<sizeof...(Args)>{},
            KernelOptions{.math_ = math});
    }

    /**
     * @brief Map binary64 arrays with an explicit math contract.
     * @param math Use WARP_CPU for host-only binary64 elementary functions.
     * @param first Borrowed first column, from a vector, array or span.
     * @param rest Remaining columns followed by the expression builder.
     * @return One owned vector per result, or a single vector for a scalar.
     * @throws std::logic_error For invalid arguments, graphs or a device policy mismatch.
     * @throws std::runtime_error For backend failures.
     */
    template <typename... Args>
        requires(sizeof...(Args) > 0)
    [[nodiscard]] auto MapHost(MathMode math, std::span<const double> first, Args&&... rest) const {
        return Detail::MapExpression(
            *this,
            std::forward_as_tuple(first, rest...),
            std::make_index_sequence<sizeof...(Args)>{},
            KernelOptions{.math_ = math});
    }

    /**
     * @brief Evaluate an expression on each input element.
     * @param input Borrowed source array.
     * @param expression Called once to record the scalar operation.
     * @return Owned results. Original arrays stay unchanged.
     * @throws std::logic_error For invalid graphs, sizes or device selection.
     * @throws std::runtime_error For backend failures.
     */
    [[nodiscard]] std::vector<float> MapHost(
        std::span<const float>             input,
        const std::function<Value(Value)>& expression) const;

    /**
     * @brief Evaluate a binary expression on two equal-length arrays.
     * @param left First array.
     * @param right Second array with matching extent.
     * @param expression Called once to record the scalar operation.
     * @return Owned results. Original arrays stay unchanged.
     * @throws std::logic_error For invalid graphs, sizes or device selection.
     * @throws std::runtime_error For backend failures.
     */
    [[nodiscard]] std::vector<float> MapHost(
        std::span<const float>                    left,
        std::span<const float>                    right,
        const std::function<Value(Value, Value)>& expression) const;

    /**
     * @brief Build once and keep the packed scene on the selected device.
     * @param tree Plan borrowing geometry until this submission returns.
     * @return Shared hierarchy. Call Get to download a snapshot.
     * @throws std::invalid_argument For unsupported devices.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] ResidentBvh Build(const DeviceBvh& tree) const;

    /**
     * @brief Build directly from a resident matrix without mapping its coordinates.
     * @param geometry Finite N by 6 ordered bounds or N by 9 triangle positions.
     * @return Shared scene independent of later writes to the matrix.
     * @throws std::invalid_argument For foreign storage or an incompatible shape.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] ResidentBvh Build(const DeviceArray& geometry) const;

    /**
     * @brief Upload unsigned triangle indices without numeric conversion.
     * @param indices Original vertex IDs in winding order.
     * @return Flat device words for BuildIndexed.
     * @throws std::invalid_argument For incomplete triangles.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] DeviceArray UploadIndices(std::span<const std::uint32_t> indices) const;

    /**
     * @brief Gather resident triangles. Invalid IDs disable traversal and fail at Get().
     * @param positions Finite N by 3 device positions.
     * @param indices Flat or F by 3 device words from UploadIndices or AsFloat(u32).
     * @return Shared scene independent of subsequent input writes.
     * @throws std::invalid_argument For foreign arrays or invalid shapes.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] ResidentBvh BuildIndexed(const DeviceArray& positions, const DeviceArray& indices)
        const;

    /**
     * @brief Gather resident triangles. Invalid IDs disable traversal and fail at Get().
     * @param positions Finite N by 3 device positions.
     * @param indices Flat or F by 3 device words from UploadIndices or AsFloat(u32).
     * @param velocities Finite N by 3 device velocities.
     * @return Shared scene independent of subsequent input writes.
     * @throws std::invalid_argument For foreign arrays or invalid shapes.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] ResidentBvh BuildIndexed(
        const DeviceArray& positions,
        const DeviceArray& indices,
        const DeviceArray& velocities) const;

    /**
     * @brief Build an indexed scene from resident vertices and host topology.
     * @param positions Finite N by 3 device positions.
     * @param indices Three validated vertex IDs per face, copied during construction.
     * @return Shared scene with the original vertex and corner layout.
     * @throws std::invalid_argument For foreign storage, invalid indices or a bad shape.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] ResidentBvh Build(
        const DeviceArray&             positions,
        std::span<const std::uint32_t> indices) const;

    /**
     * @brief Build an indexed scene with resident vertex attributes.
     * @param positions Finite N by 3 device positions.
     * @param indices Three vertex IDs per face in winding order, borrowed until return.
     * @param velocities Finite N by 3 device velocities.
     * @return Shared scene with a persistent velocity block.
     * @throws std::invalid_argument For foreign storage, invalid indices or a bad shape.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] ResidentBvh Build(
        const DeviceArray&             positions,
        std::span<const std::uint32_t> indices,
        const DeviceArray&             velocities) const;

    /**
     * @brief Refresh resident geometry and bounds while preserving primitive IDs and topology.
     * @param tree Shared scene. All copies observe the update in queue order.
     * @param positions Device coordinates in original order, six per box, nine per triangle
     * or three per indexed vertex. Values must be finite with ordered box corners.
     * @throws std::invalid_argument For foreign storage, incompatible shapes or missing attributes.
     * @throws std::runtime_error On device failure.
     */
    void Refit(const ResidentBvh& tree, const DeviceArray& positions) const {
        RefitArrays(tree, positions, nullptr);
    }

    /**
     * @brief Update an indexed hierarchy with positions and velocities.
     * @param tree Shared scene with an existing velocity block.
     * @param positions Finite XYZ coordinates per original vertex.
     * @param velocities Matching finite XYZ velocities.
     * @throws std::invalid_argument For foreign arrays or a changed layout.
     * @throws std::runtime_error On device failure.
     */
    void Refit(const ResidentBvh& tree, const DeviceArray& positions, const DeviceArray& velocities)
        const {
        RefitArrays(tree, positions, &velocities);
    }

    /**
     * @brief Query an existing scene with resident inputs and outputs.
     * @param tree Shared hierarchy built by this computer or a copy.
     * @param query Consumer declaring tree.Bind().
     * @param arrays Device arrays in declaration order.
     * @param parameters Optional scalar values.
     * @throws std::invalid_argument For incompatible or foreign resources.
     * @throws std::runtime_error On device failure.
     */
    void Run(
        const ResidentBvh&                 tree,
        const Kernel&                      query,
        std::initializer_list<DeviceArray> arrays,
        std::initializer_list<float>       parameters = {}) const {
        RunResident(query, arrays, parameters, &tree);
    }

    /**
     * @brief Query an existing scene using one device array or a contiguous range.
     * @param tree Shared hierarchy from the same context.
     * @param query Consumer declaring tree.Bind().
     * @param arrays Resident array or ordered range of bindings.
     * @param parameters Scalar values in declaration order.
     * @throws std::invalid_argument For incompatible or foreign resources.
     * @throws std::runtime_error On device failure.
     */
    template <typename Arrays>
        requires(
            std::same_as<std::remove_cvref_t<Arrays>, DeviceArray> ||
            std::convertible_to<const Arrays&, std::span<const DeviceArray>>)
    void Run(
        const ResidentBvh&     tree,
        const Kernel&          query,
        const Arrays&          arrays,
        std::span<const float> parameters = {}) const {
        if constexpr (std::same_as<std::remove_cvref_t<Arrays>, DeviceArray>) {
            RunResident(query, {&arrays, 1}, parameters, &tree);
        } else {
            RunResident(query, arrays, parameters, &tree);
        }
    }

    /**
     * @brief Query a retained scene with explicit host bindings.
     * @param tree Shared hierarchy from the same context.
     * @param query Consumer declaring tree.Bind().
     * @param dispatch Borrowed arguments excluding the tree.
     * @throws std::invalid_argument For incompatible bindings or a foreign scene.
     * @throws std::runtime_error On device failure.
     */
    void Run(const ResidentBvh& tree, const Kernel& query, const Dispatch& dispatch) const;

    /**
     * @brief Build on this device and explicitly download the packed hierarchy.
     * @param tree Borrowed geometry and build kernels.
     * @return Owned snapshot suitable for host refit or a later launch.
     * @throws std::runtime_error For device failure.
     */
    [[nodiscard]] Bvh BuildBvh(const DeviceBvh& tree) const;

    /**
     * @brief Construct a hierarchy and query it without intermediate host readback.
     * @param tree Device construction plan.
     * @param query Consumer with a tree.Bind() declaration.
     * @param dispatch Query bindings excluding the generated tree.
     * @throws std::invalid_argument For incompatible bindings.
     * @throws std::runtime_error For device failure.
     */
    void Run(const DeviceBvh& tree, const Kernel& query, const Dispatch& dispatch) const;

    /**
     * @brief Build and query a hierarchy with equal-length host bindings.
     * @param tree Device construction plan.
     * @param query Consumer with a tree.Bind() declaration.
     * @param buffers Float arrays in query declaration order.
     * @param parameters Scalar query arguments.
     * @throws std::invalid_argument For incompatible bindings.
     * @throws std::runtime_error For device failure.
     */
    void Run(
        const DeviceBvh&                        tree,
        const Kernel&                           query,
        std::initializer_list<std::span<float>> buffers,
        std::initializer_list<float>            parameters = {}) const;

    /**
     * @brief Run a mutable array or an equal-length sequence of spans.
     * @param program Frozen kernel or task sequence.
     * @param arrays Live contiguous storage or an ordered list of spans.
     * @param parameters Scalar arguments in declaration order.
     * @throws std::invalid_argument For inconsistent bindings.
     * @throws std::runtime_error On execution failure.
     */
    template <
        typename Program,
        Detail::ArrayBinding                        Arrays,
        std::convertible_to<std::span<const float>> Scalars = std::initializer_list<float>>
        requires(std::same_as<Program, Kernel> || std::same_as<Program, TaskGraph>)
    void Run(const Program& program, Arrays&& arrays, Scalars&& parameters = {}) const {
        RunArrays(
            program,
            Detail::BindArrays(std::forward<Arrays>(arrays)),
            std::forward<Scalars>(parameters));
    }

    /**
     * @brief Build and query with a single mutable array or a sequence of spans.
     * @param tree Device construction plan.
     * @param query Consumer declaring tree.Bind().
     * @param arrays Live contiguous storage or an ordered list of spans.
     * @param parameters Scalar arguments in declaration order.
     * @throws std::invalid_argument For inconsistent bindings.
     * @throws std::runtime_error On execution failure.
     */
    template <
        Detail::ArrayBinding                        Arrays,
        std::convertible_to<std::span<const float>> Scalars = std::initializer_list<float>>
    void Run(const DeviceBvh& tree, const Kernel& query, Arrays&& arrays, Scalars&& parameters = {})
        const {
        RunArrays(
            tree,
            query,
            Detail::BindArrays(std::forward<Arrays>(arrays)),
            std::forward<Scalars>(parameters));
    }

private:

    /**
     * @brief Record one element-wise operation with persistent inputs and new outputs.
     * @param inputs Equal-length resident inputs, including repeated handles.
     * @param count Number of result arrays.
     * @param record Callback recording one expression per output.
     * @return Independent resident outputs in expression order.
     * @throws std::invalid_argument For an invalid array or inconsistent length.
     * @throws std::runtime_error For device failure.
     */
    [[nodiscard]] std::vector<DeviceArray> MapResident(
        std::span<const DeviceArray>                                         inputs,
        std::size_t                                                          count,
        const std::function<void(std::span<const Value>, std::span<Value>)>& record) const;

    friend class TaskGraph;
    friend class DeviceBvh;
    friend class Tape;

    /**
     * @brief Run a borrowed dynamic list of equal-length arrays.
     * @param program Frozen kernel or task sequence.
     * @param buffers Disjoint borrowed spans in binding order.
     * @param parameters Optional scalar arguments.
     * @throws std::invalid_argument For inconsistent bindings.
     * @throws std::runtime_error On execution failure.
     */
    void RunArrays(
        const Kernel&                     program,
        std::span<const std::span<float>> buffers,
        std::span<const float>            parameters) const;

    /**
     * @brief Run a borrowed dynamic list of equal-length arrays.
     * @param program Frozen kernel or task sequence.
     * @param buffers Disjoint borrowed spans in binding order.
     * @param parameters Optional scalar arguments.
     * @throws std::invalid_argument For inconsistent bindings.
     * @throws std::runtime_error On execution failure.
     */
    void RunArrays(
        const TaskGraph&                  program,
        std::span<const std::span<float>> buffers,
        std::span<const float>            parameters) const;

    /**
     * @brief Build and query a hierarchy with borrowed array bindings.
     * @param tree Device construction plan.
     * @param query Consumer declaring tree.Bind().
     * @param buffers Equal-length query arrays.
     * @param parameters Scalar query arguments.
     * @throws std::invalid_argument For incompatible bindings.
     * @throws std::runtime_error For device failure.
     */
    void RunArrays(
        const DeviceBvh&                  tree,
        const Kernel&                     query,
        std::span<const std::span<float>> buffers,
        std::span<const float>            parameters) const;

    /**
     * @brief Borrow a read-only native input from this queue.
     * @param array Owning handle kept live through submission.
     * @return Shape, offset and strides for a read-only binding.
     * @throws std::invalid_argument For moved or foreign handles.
     */
    [[nodiscard]] View ReadOnlyView(const DeviceArray& array) const;

    /**
     * @brief Submit a resident hierarchy update on the ordered device queue.
     * @param tree Existing shared scene.
     * @param positions Device coordinates matching the original layout.
     * @param velocities Optional device velocities, null for static attributes.
     * @throws std::invalid_argument For foreign arrays or a changed layout.
     * @throws std::runtime_error On device failure.
     */
    void RefitArrays(
        const ResidentBvh& tree,
        const DeviceArray& positions,
        const DeviceArray* velocities) const;

    /**
     * @brief Submit a retained query while holding the resident context lock.
     * @param tree Shared hierarchy from this context.
     * @param query Consumer declaring the scene.
     * @param dispatch User arguments without the scene.
     * @throws std::invalid_argument For incompatible bindings or a scene write.
     * @throws std::runtime_error On device failure.
     */
    void QueryResident(const ResidentBvh& tree, const Kernel& query, const Dispatch& dispatch)
        const;

    /**
     * @brief Select one common domain for host views and resident buffers.
     * @param program Kernel or task graph.
     * @param views Checked array bindings in program order.
     * @param parameters Runtime scalar values.
     * @param tables Borrowed read-only word tables.
     * @param atomics Borrowed atomic storage.
     * @param tree Optional retained hierarchy for a query kernel.
     * @throws std::invalid_argument For an invalid binding.
     * @throws std::runtime_error On execution failure.
     */
    template <typename Program>
    void RunViews(
        const Program&                                  program,
        std::span<const View>                           views,
        std::span<const float>                          parameters,
        std::span<const std::span<const std::uint32_t>> tables,
        std::span<const std::span<std::uint32_t>>       atomics,
        const ResidentBvh*                              tree = nullptr) const;

    /**
     * @brief Verify allocation ownership and obtain its native metadata.
     * @param array Candidate handle.
     * @return Shared allocation metadata.
     * @throws std::invalid_argument For foreign or moved-from handles.
     */
    [[nodiscard]] const Detail::DeviceMemory& ResolveArray(const DeviceArray& array) const;

    /**
     * @brief Allocate one resident float range with the backend's native lifetime.
     * @param size Logical element count.
     * @return Newly allocated device range.
     * @throws std::invalid_argument For unsupported targets or sizes.
     * @throws std::runtime_error For native allocation failure.
     */
    [[nodiscard]] DeviceArray AllocateArray(std::size_t size) const;

    /**
     * @brief Preserve native storage when preparing checked per-kernel views.
     * @param program Kernel or ordered graph.
     * @param arrays Handles from this context.
     * @param parameters Runtime scalar values.
     * @param tree Optional retained hierarchy for a query kernel.
     * @throws std::invalid_argument For invalid arguments or ownership.
     * @throws std::runtime_error On device failure.
     */
    template <typename Program>
    void RunResident(
        const Program&               program,
        std::span<const DeviceArray> arrays,
        std::span<const float>       parameters,
        const ResidentBvh*           tree = nullptr) const;

    /**
     * @brief Device allocation identity and ordered completion state.
     */
    std::shared_ptr<Detail::ResidentContext> resident_;

    /**
     * @brief Immutable adapter identity for diagnostics.
     */
    Device target_;
};

}  // namespace XOS::Parallix

#endif
