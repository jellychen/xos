/**
 * @file kernel.h
 * @brief Freeze typed expression graphs and structured statement regions.
 */

#ifndef PARALLIX_CORE_IR_KERNEL_H
#define PARALLIX_CORE_IR_KERNEL_H

#include "diagnostic.h"
#include "dense-layout.h"
#include "../nodes/math.h"
#include "graph.h"
#include "kernel-options.h"
#include "operator.h"

#include <concepts>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace XOS::Parallix {

struct Dispatch;

namespace Detail {
class Recording;
}

/**
 * @brief Own the frozen graph, including all names and extension contracts. Concurrent reads are
 * safe.
 */
class Kernel final {
public:

    /**
     * @brief Record and validate a graph directly from a callable, including move-only captures.
     * @param body Invoked once on this thread. The kernel retains no reference to the callable.
     * @param math Arithmetic contract. WARP_CPU requires a CPU backend.
     * @throws std::logic_error For an invalid graph. Exceptions from the callable propagate.
     */
    template <std::invocable Builder>
    explicit Kernel(Builder&& body, MathMode math = MathMode::PORTABLE)
        : Kernel(std::forward<Builder>(body), KernelOptions{.math_ = math}) {
    }

    /**
     * @brief Record a kernel with a fixed one-dimensional thread block.
     * @param body Synchronous graph builder borrowed for this call.
     * @param blockSize Requested width up to 1024. Nonpositive values select 256, subject to device
     * limits.
     * @param math Arithmetic contract. WARP_CPU requires a CPU backend.
     * @throws std::logic_error For unsupported widths or invalid programs.
     */
    template <std::invocable Builder>
    explicit Kernel(Builder&& body, std::int64_t blockSize, MathMode math = MathMode::PORTABLE)
        : Kernel(std::forward<Builder>(body), KernelOptions{blockSize, math}) {
    }

    /**
     * @brief Compile a node expression with per-kernel options.
     * @param body Synchronous callback producing nodes.
     * @param options Launch width, math contract and optional IR passes.
     * @throws std::logic_error For an invalid graph or unsupported width.
     */
    template <std::invocable Builder>
    explicit Kernel(Builder&& body, KernelOptions options)
        : Kernel(Record([&] { std::invoke(std::forward<Builder>(body)); }, options)) {
    }

    /**
     * @brief Inspect the thread block width retained through graph lowering.
     * @return Number of lanes per block, including padding in a partial last block.
     */
    [[nodiscard]] std::uint32_t BlockSize() const noexcept {
        return block_size_;
    }

    /**
     * @brief Count complete and partial blocks without overflowing a 32-bit launch size.
     * @param count Number of logical threads before padding.
     * @return Number of one-dimensional workgroups, zero for an empty launch.
     */
    [[nodiscard]] std::uint32_t BlockCount(std::uint32_t count) const noexcept {
        return count && block_size_ ? 1 + (count - 1) / block_size_ : 0;
    }

    /**
     * @brief Inspect the math contract retained through graph lowering.
     * @return Recording policy for all functions in this program.
     */
    [[nodiscard]] MathMode Math() const noexcept {
        return math_;
    }

    /**
     * @brief Inspect the ordered program.
     * @return A view valid until this kernel is replaced or destroyed.
     */
    [[nodiscard]] std::span<const Node> Nodes() const noexcept {
        return graph_.Nodes();
    }

    /**
     * @brief Access the common optimized IR independently of the construction frontend.
     * @return Graph owned by this kernel, valid until replacement or destruction.
     */
    [[nodiscard]] const IR::Graph& Graph() const noexcept {
        return graph_;
    }

    /**
     * @brief Inspect the buffer names in binding order.
     * @return A view valid until this kernel is replaced or destroyed.
     */
    [[nodiscard]] std::span<const std::string> Buffers() const noexcept {
        return buffers_;
    }

    /**
     * @brief Inspect the scalar names in argument order.
     * @return A view valid until this kernel is replaced or destroyed.
     */
    [[nodiscard]] std::span<const std::string> Parameters() const noexcept {
        return parameters_;
    }

    /**
     * @brief Inspect the typed extension signatures.
     * @return A view valid until this kernel is replaced or destroyed.
     */
    [[nodiscard]] std::span<const Operator> Extensions() const noexcept {
        return extensions_;
    }

    /**
     * @brief Inspect opaque resource names in declaration order.
     * @return A view tied to this frozen program.
     */
    [[nodiscard]] std::span<const std::string> Resources() const noexcept {
        return resources_;
    }

    /**
     * @brief Inspect variable-length read-only table names.
     * @return Binding order for the lifetime of the kernel.
     */
    [[nodiscard]] std::span<const std::string> Tables() const noexcept {
        return tables_;
    }

    /**
     * @brief Inspect the names of atomic arrays.
     * @return Binding order for the lifetime of the kernel.
     */
    [[nodiscard]] std::span<const std::string> Atomics() const noexcept {
        return atomics_;
    }

    /**
     * @brief Inspect fixed extents of all atomic bindings.
     * @return Word counts in declaration order.
     */
    [[nodiscard]] std::span<const std::uint32_t> AtomicLengths() const noexcept {
        return atomic_lengths_;
    }

    /**
     * @brief Count physical atomic slots, including the optional internal diagnostic log.
     * @return Number of device bindings used for unsigned atomic storage.
     */
    [[nodiscard]] std::size_t AtomicSlots() const noexcept {
        return atomics_.size() + !diagnostics_.empty();
    }

    /**
     * @brief Inspect checked message formats associated with this kernel.
     * @return Diagnostic metadata borrowed from this program.
     */
    [[nodiscard]] std::span<const Detail::Diagnostic> Diagnostics() const noexcept {
        return diagnostics_;
    }

    /**
     * @brief Identify a program requiring every physical lane, including padding.
     * @return True when a collective needs all lanes to participate.
     */
    [[nodiscard]] bool HasCollectives() const noexcept {
        return collective_;
    }

    /**
     * @brief Inspect workgroup-local storage used by exchanges, scatter and stacks.
     * @return Number of unsigned words per physical workgroup.
     */
    [[nodiscard]] std::uint32_t GroupWords() const noexcept {
        return group_words_;
    }

    /**
     * @brief Inspect per-thread storage, expanded to one worker after CPU group lowering.
     * @return Number of private words required for each program invocation.
     */
    [[nodiscard]] std::size_t ScratchWords() const noexcept {
        return scratch_words_;
    }

    /**
     * @brief Inspect the verified dense-layer lowering, when present.
     * @return Borrowed layout or null for ordinary kernels.
     */
    [[nodiscard]] const DenseLayout* DenseShape() const noexcept {
        return dense_ ? &*dense_ : nullptr;
    }

private:

    friend class Detail::Recording;

    /**
     * @brief Freeze one graph with a scoped recorder shared by all builder types.
     * @param body Synchronous callback borrowing the original callable.
     * @param options Per-kernel recording and optimization policy.
     * @return Independent graph including all binding names and instructions.
     * @throws std::logic_error For invalid graphs. Builder exceptions propagate.
     */
    [[nodiscard]] static Kernel Record(const std::function<void()>& body, KernelOptions options);

    /**
     * @brief Attach an immutable shape only to the corresponding scalar program.
     * @param inputs Features per sample.
     * @param outputs Neurons per sample.
     * @param relu Apply a rectifier after the bias.
     * @return Validated dense graph.
     * @throws std::invalid_argument For invalid widths.
     */
    friend Kernel Dense(std::uint32_t inputs, std::uint32_t outputs, bool relu);

    /**
     * @brief Enables tensor compilers to replace the matching scalar implementation.
     */
    std::optional<DenseLayout> dense_;

    /**
     * @brief Validate the minimum extents recorded by typed resource views.
     * @param kernel Frozen binding declarations.
     * @param dispatch Arguments of the current launch.
     * @param nativeSlot Checked device atomic slot or SIZE_MAX for ordinary arrays.
     * @throws std::invalid_argument For malformed or truncated resources.
     */
    friend void
    ValidateBound(const Kernel& kernel, const Dispatch& dispatch, std::size_t nativeSlot);

    /**
     * @brief Reserve empty graphs for the recording context.
     */
    Kernel() = default;

    /**
     * @brief Keep every physical lane active across group exchanges.
     */
    bool collective_ = false;

    /**
     * @brief Threads per block. Zero is reserved for an unresolved recording.
     */
    std::uint32_t block_size_ = 0;

    /**
     * @brief Execution contract selected by the calling kernel builder.
     */
    MathMode math_ = MathMode::PORTABLE;

    /**
     * @brief Shared word extent, including transient exchange space.
     */
    std::uint32_t group_words_ = 0;

    /**
     * @brief Fixed arrays and any additional words needed by the CPU phase schedule.
     */
    std::size_t scratch_words_ = 0;

    /**
     * @brief Definitions and ordered effects.
     */
    IR::Graph graph_;

    /**
     * @brief Host format data, excluded from the device instruction stream.
     */
    std::vector<Detail::Diagnostic> diagnostics_;

    /**
     * @brief Unique storage names.
     */
    std::vector<std::string> buffers_;

    /**
     * @brief Unique scalar names.
     */
    std::vector<std::string> parameters_;

    /**
     * @brief Resource binding names. The corresponding node carries the concrete type key.
     */
    std::vector<std::string> resources_;

    /**
     * @brief Table names in a separate immutable binding space.
     */
    std::vector<std::string> tables_;

    /**
     * @brief Minimum logical input lengths, empty for unrestricted bindings.
     */
    std::vector<std::uint32_t> required_inputs_;

    /**
     * @brief Exact input ranks required by array operations. Zero leaves a slot unrestricted.
     */
    std::vector<std::uint8_t> required_ranks_;

    /**
     * @brief Pairs of input slots and their atomic derivative slots with equal logical size.
     */
    std::vector<std::pair<std::size_t, std::size_t>> adjoint_slots_;

    /**
     * @brief Minimum packed table sizes in words, empty for unrestricted bindings.
     */
    std::vector<std::uint32_t> required_tables_;

    /**
     * @brief Atomic binding names independent of float arrays.
     */
    std::vector<std::string> atomics_;

    /**
     * @brief Required unsigned elements per atomic binding.
     */
    std::vector<std::uint32_t> atomic_lengths_;

    /**
     * @brief Concrete calls awaiting lowering.
     */
    std::vector<Operator> extensions_;
};

/**
 * @brief Declare a read-only array in the kernel root.
 * @param name Unique, nonempty binding name copied during recording.
 * @return A handle to the read-only array.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Input(std::string_view name);

/**
 * @brief Declare a writable array in the kernel root.
 * @param name Unique, nonempty binding name copied during recording.
 * @return A handle to the writable array.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Buffer(std::string_view name);

/**
 * @brief Declare a floating launch parameter in the kernel root.
 * @param name Unique, nonempty binding name copied during recording.
 * @return A handle to the floating launch parameter.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Param(std::string_view name);

/**
 * @brief Record a guarded region.
 * @param condition Runtime predicate.
 * @param body Synchronous builder for the true branch.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
void If(Value condition, const std::function<void()>& body);

/**
 * @brief Record a loop over all logical indices.
 * @param body Synchronous loop builder receiving a scoped u32 induction value.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
void ForEach(const std::function<void(Value)>& body);

/**
 * @brief Check and record an extension without assuming any backend implements it.
 * @param operation Concrete signature, copied on registration.
 * @param arguments Borrowed typed operands.
 * @return One handle per output, valid in the current scope.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] std::vector<Value> Call(const Operator& operation, std::span<const Value> arguments);

/**
 * @brief Record a loop whose condition is recomputed before each iteration.
 * @param condition Synchronous builder returning a boolean.
 * @param body Synchronous builder for one iteration. The caller must ensure progress.
 * @throws std::logic_error For an invalid predicate or scope.
 */
void While(const std::function<Value()>& condition, const std::function<void()>& body);

/**
 * @brief Declare an opaque binding for a library operation.
 * @param name Unique binding name copied into the graph.
 * @param type Library type key, for example bvh or tile<f32,16,16>.
 * @return A handle accepted by matching extension signatures.
 * @throws std::logic_error For an invalid type, scope or binding name.
 */
[[nodiscard]] Value Resource(std::string_view name, std::string_view type);

}  // namespace XOS::Parallix

#endif
