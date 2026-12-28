/**
 * @file tape.h
 * @brief Differentiate resident elementwise and tiled computations on one computer.
 */

#ifndef PARALLIX_CORE_TAPE_H
#define PARALLIX_CORE_TAPE_H

#include "computer.h"
#include "ir/kernel.h"

#include <optional>
#include <unordered_map>

namespace XOS::Parallix {

namespace Detail {
struct DiagnosticLog;
struct Invocation;
}  // namespace Detail

/**
 * @brief Retain primals and reverse kernels for FP32 maps with optional deferred Print output on
 * one device.
 * @details Pass resident arrays to Map, then request Gradient or Gradients.
 * Use a new tape for each independent computation. Serialize recording, replay
 * and writes to saved arrays. Different logical views must use separate storage.
 */
class Tape final {
public:

    /**
     * @brief Begin an empty recording.
     * @param computer Computer retained by shared native state.
     * @throws std::invalid_argument When resident arrays are unavailable.
     */
    explicit Tape(const Computer& computer);

    /**
     * @brief Start a unary chain from one owned upload.
     * @param computer Target retained for the lifetime of this tape.
     * @param input Host values borrowed through construction.
     * @throws std::invalid_argument On unsupported devices or invalid extents.
     * @throws std::runtime_error On transfer failure.
     */
    Tape(const Computer& computer, std::span<const float> input);

    /**
     * @brief Start a unary chain from existing device data.
     * @param computer Target retained for the lifetime of this tape.
     * @param input Original array shared through backward.
     * @throws std::invalid_argument For foreign or invalid input.
     */
    Tape(const Computer& computer, const DeviceArray& input);

    /**
     * @brief Record one differentiable map, allowing shared inputs and branches.
     * @details A shared FP32 tile result is read in logical lane order, padded
     * with zero up to the group width. Its resident array keeps the input shape.
     * @param first First resident input, defining the logical domain.
     * @param rest Additional inputs of the same shape followed by a scalar or tiled expression.
     * @return Resident output that can feed another map or serve as a differentiation root.
     * @throws std::logic_error For invalid arrays, effects or unsupported derivatives.
     * @throws std::runtime_error On execution failure.
     */
    template <typename... Args>
        requires(sizeof...(Args) > 0)
    [[nodiscard]] DeviceArray Map(const DeviceArray& first, Args&&... rest) {
        /*
         * Borrow the callback for one recording. Neither kernel retains it.
         */
        auto args = std::forward_as_tuple(first, rest...);
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            const std::array<DeviceArray, sizeof...(I)> inputs{std::get<I>(args)...};
            return Record(inputs, [&](std::span<const Value> values) {
                return std::invoke(std::get<sizeof...(I)>(args), Value(values[I])...);
            });
        }(std::make_index_sequence<sizeof...(Args)>{});
    }

    /**
     * @brief Compute several device gradients together in one reverse traversal.
     * @param output Recorded root, differentiated as a sum when seed is absent.
     * @param inputs Tracked targets in the desired result order.
     * @param seed Optional resident output weights of the same shape.
     * @return Resident gradients, one per target, zero for disconnected targets.
     * @throws std::invalid_argument On mismatched arrays or changed saved values.
     * @throws std::runtime_error On execution failure.
     */
    template <std::size_t N>
        requires(N > 0)
    [[nodiscard]] std::array<DeviceArray, N> Gradients(
        const DeviceArray&                output,
        const std::array<DeviceArray, N>& inputs,
        const std::optional<DeviceArray>& seed = {}) const {
        return Gradients(
            std::span(&output, 1),
            inputs,
            seed ? std::span(&*seed, 1) : std::span<const DeviceArray>{});
    }

    /**
     * @brief Differentiate several weighted outputs in one reverse traversal.
     * @param outputs Nonempty sequence of distinct recorded arrays, including intermediate results.
     * @param inputs Tracked targets in caller order, possibly repeated or disconnected.
     * @param seeds One matching device weight array per output, or empty for unit weights.
     * @return Resident gradients of the weighted sum in the requested order.
     * @throws std::invalid_argument For unknown or stale arrays, repeated roots or invalid seeds.
     * @throws std::runtime_error On device failure.
     */
    template <std::size_t N>
        requires(N > 0)
    [[nodiscard]] std::array<DeviceArray, N> Gradients(
        std::span<const DeviceArray>      outputs,
        const std::array<DeviceArray, N>& inputs,
        std::span<const DeviceArray>      seeds = {}) const {
        auto results = Reverse(outputs, inputs, seeds);
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            return std::array{std::move(results[I])...};
        }(std::make_index_sequence<N>{});
    }

    /**
     * @brief Compute a single resident gradient.
     * @param output Recorded root, differentiated as a sum when seed is absent.
     * @param input Tracked array to differentiate with respect to.
     * @param seed Optional resident output weights of the same shape.
     * @return Resident input gradient.
     * @throws std::invalid_argument On mismatched arrays or changed saved values.
     * @throws std::runtime_error On execution failure.
     */
    [[nodiscard]] DeviceArray Gradient(
        const DeviceArray&                output,
        const DeviceArray&                input,
        const std::optional<DeviceArray>& seed = {}) const;

    /**
     * @brief Append a stage to the unary chain started at construction.
     * @param expression Scalar callback recorded once. Print output is available via GetLog.
     * @return This tape for chaining.
     * @throws std::logic_error For missing chain input or an unsupported expression.
     * @throws std::runtime_error On execution failure.
     */
    Tape& Map(const std::function<Value(Value)>& expression);

    /**
     * @brief Access the unary chain result without any synchronization.
     * @return Shared device handle, valid beyond the tape lifetime.
     * @throws std::logic_error When this tape has no unary chain or its data changed.
     */
    [[nodiscard]] DeviceArray Output() const;

    /**
     * @brief Read the unary chain result on demand and cache this host snapshot.
     * @return Borrowed values valid until the next chain mutation or destruction.
     * @throws std::logic_error For a missing or invalidated chain.
     * @throws std::runtime_error On transfer failure.
     */
    [[nodiscard]] std::span<const float> Values() const;

    /**
     * @brief Differentiate a unary chain without leaving the device.
     * @param seed Optional resident output weights, defaulting to ones.
     * @return Device gradient of the original input.
     * @throws std::logic_error For an invalid chain or mismatched seed.
     * @throws std::runtime_error On execution failure.
     */
    [[nodiscard]] DeviceArray BackwardDevice(const std::optional<DeviceArray>& seed = {}) const;

    /**
     * @brief Read the input gradient of the sum of the unary chain output.
     * @return Owned host gradient.
     * @throws std::logic_error For a missing or invalidated chain.
     * @throws std::runtime_error On execution or transfer failure.
     */
    [[nodiscard]] std::vector<float> Backward() const;

    /**
     * @brief Read a weighted input gradient of a unary chain.
     * @param seed One host weight per logical output element.
     * @return Owned host gradient.
     * @throws std::logic_error For an invalid chain or mismatched seed.
     * @throws std::runtime_error On execution or transfer failure.
     */
    [[nodiscard]] std::vector<float> Backward(std::span<const float> seed) const;

    /**
     * @brief Fetch and consume recorded Print messages, including replay and adjoint output.
     * @return All pending batches in submission order, empty when no new prints were recorded.
     * @throws std::runtime_error On transfer failure, malformed output or a batch over 64 KiB.
     */
    [[nodiscard]] std::string GetLog() const;

private:

    /**
     * @brief Attach one lazily allocated log to all stages of a tape submission.
     * @param batch Launches borrowing the returned log through submission.
     * @return Retained state or null for a batch without diagnostics.
     * @throws std::runtime_error For device allocation or initialization failure.
     */
    [[nodiscard]] std::shared_ptr<Detail::DiagnosticLog> PrepareLog(
        std::span<Detail::Invocation> batch) const;

    /**
     * @brief One saved primal with optional edges to earlier variables.
     */
    struct Variable {
        /**
         * @brief Retained logical array at recording time.
         */
        DeviceArray value_;

        /**
         * @brief Allocation generation expected throughout replay.
         */
        std::uint64_t version_;

        /**
         * @brief Unique arguments in kernel binding order.
         */
        std::vector<std::size_t> inputs_;

        /**
         * @brief Seeded reverse program, absent for independent arrays.
         */
        std::optional<Kernel> reverse_;
    };

    /**
     * @brief Resolve a tracked logical view and verify its allocation generation.
     * @param value Array on this tape.
     * @return Stable index of the corresponding variable.
     * @throws std::invalid_argument For untracked, aliased or overwritten data.
     */
    [[nodiscard]] std::size_t Find(const DeviceArray& value) const;

    /**
     * @brief Reuse a variable or register a new independent array.
     * @param value Input or fresh result to retain.
     * @return Stable variable index.
     * @throws std::invalid_argument For invalid arrays or conflicting views.
     */
    [[nodiscard]] std::size_t Track(const DeviceArray& value);

    /**
     * @brief Record both kernels from a single call to the expression.
     * @param inputs Nonempty list of borrowed device inputs.
     * @param expression Pure scalar expression over the input lanes.
     * @return New resident output after successful submission.
     * @throws std::logic_error For invalid bindings or an unsupported derivative.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] DeviceArray Record(
        std::span<const DeviceArray>                        inputs,
        const std::function<Value(std::span<const Value>)>& expression);

    /**
     * @brief Accumulate weighted output adjoints in reverse topological order.
     * @param outputs Distinct recorded roots from one or more independent domains.
     * @param inputs Tracked targets in caller order.
     * @param seeds Matching device weights, empty for unit weights.
     * @return Device adjoints without host synchronization.
     * @throws std::invalid_argument On unknown targets, stale data or invalid seeds.
     * @throws std::runtime_error On device failure.
     */
    [[nodiscard]] std::vector<DeviceArray> Reverse(
        std::span<const DeviceArray> outputs,
        std::span<const DeviceArray> inputs,
        std::span<const DeviceArray> seeds) const;

    /**
     * @brief Shared device state used by both forward and reverse launches.
     */
    Computer computer_;

    /**
     * @brief Primal arrays in topological order, including independent leaves.
     */
    std::vector<Variable> variables_;

    /**
     * @brief Allocation identities retained by the corresponding variables.
     */
    std::unordered_map<const Detail::DeviceMemory*, std::size_t> indices_;

    /**
     * @brief Latest unary stage, absent for a graph without a chain input.
     */
    std::optional<std::size_t> current_;

    /**
     * @brief Lazy host copy for repeated Values calls on the same stage.
     */
    mutable std::optional<std::vector<float>> snapshot_;

    /**
     * @brief Deferred print batches retained until explicit retrieval or tape destruction.
     */
    mutable std::vector<std::shared_ptr<Detail::DiagnosticLog>> logs_;
};

}  // namespace XOS::Parallix

#endif
