/**
 * @file recording.h
 * @brief Own transient kernel recording state and validate operand lifetimes.
 */

#ifndef PARALLIX_CORE_IR_RECORDING_H
#define PARALLIX_CORE_IR_RECORDING_H

#include "kernel.h"
#include "print-site.h"
#include "float16-adjoint.h"

#include <any>
#include <functional>
#include <stdexcept>
#include <utility>
#include <initializer_list>

namespace XOS::Parallix::Detail {

/**
 * @brief Collect one kernel on the current thread and restore the previous recording on exit.
 */
class Recording final {
public:

    /**
     * @brief Install a fresh recording with an independent identity.
     * @param math Scalar math policy of this recording.
     * @param blockSize Threads per group or empty for automatic selection.
     * @throws std::invalid_argument For an unknown policy or invalid block size.
     */
    explicit Recording(
        MathMode                    math      = MathMode::PORTABLE,
        std::optional<std::int64_t> blockSize = std::nullopt);

    /**
     * @brief Restore the outer recording even when the callback throws.
     */
    ~Recording();

    /**
     * @brief Prevent two recordings from restoring the same thread-local context.
     * @param source Recording that must retain its identity.
     */
    Recording(const Recording& source) = delete;

    /**
     * @brief Prevent replacement of a recording while its handles are live.
     * @param source Recording that must retain its identity.
     * @return Assignment is disabled.
     */
    Recording& operator=(const Recording& source) = delete;

    /**
     * @brief Access the innermost active recording.
     * @return Active context for this thread.
     * @throws std::logic_error Outside a kernel builder.
     */
    static Recording& Current();

    /**
     * @brief Reject divergent declarations without requiring physical lane exchange.
     * @throws std::logic_error Outside the uniform root region.
     */
    void RequireUniform() const;

    /**
     * @brief Resolve the width used for local lane indexing.
     * @return Requested width, defaulting to the native tile width.
     */
    [[nodiscard]] std::uint32_t LaneWidth() noexcept;

    /**
     * @brief Require a converged workgroup, including register-only tiles.
     * @throws std::logic_error For possible divergent participation.
     */
    void RequireGroup();

    /**
     * @brief Reserve permanent stack slots beyond two temporary lane arrays.
     * @param words Number of persistent words, zero for temporary use only.
     * @return Base word of this allocation.
     * @throws std::logic_error For divergent declarations or excess workgroup storage.
     */
    [[nodiscard]] std::uint32_t ReserveGroup(std::uint32_t words);

    /**
     * @brief Reserve a fixed range of words for each logical thread.
     * @param words Positive element count.
     * @return Zero-based offset within the private address space.
     * @throws std::logic_error When the total cannot be addressed with 32-bit indices.
     */
    [[nodiscard]] std::uint32_t ReservePrivate(std::uint32_t words);

    /**
     * @brief Register the minimum extent needed by a typed view of a binding.
     * @param binding An input or a read-only table.
     * @param words Required element count, including all referenced mip levels.
     * @throws std::logic_error For invalid bindings or recording scopes.
     */
    void RequireStorage(Value binding, std::uint32_t words);

    /**
     * @brief Require the bound input to have a specific logical rank at launch.
     * @param input Read-only float binding from the current program.
     * @param rank Expected number of axes from one through four.
     * @throws std::logic_error For an invalid binding, rank or conflicting requirement.
     */
    void RequireRank(Value input, std::uint8_t rank);

    /**
     * @brief Pair a read-only field with an atomic word per logical input element.
     * @param input External scalar data binding.
     * @param adjoint Atomic buffer accumulating FP32 derivatives.
     * @throws std::logic_error For invalid storage kinds or recording scopes.
     */
    void RequireAdjoint(Value input, Value adjoint);

    /**
     * @brief Reserve a contiguous record in the device log at execution time.
     * @param site Parsed format with one or two payload words per field.
     * @param words Unsigned payload words in argument order.
     * @throws std::logic_error For invalid operands or an oversized record.
     */
    void Message(Diagnostic site, std::span<const Value> words);

    /**
     * @brief Track print sites in a resident tape expression until Forward freezes the result.
     */
    void WatchPrints() noexcept {
        watch_prints_ = true;
    }

    /**
     * @brief Retain the last message for replay and reverse output on a tape.
     * @param operand Floating value, empty for text, discrete values and temporary triples.
     * @throws std::logic_error For unsupported control flow or operand types.
     */
    void Printed(Value operand = {});

    /**
     * @brief Mask memory effects in partially occupied workgroups.
     * @param kernel Validated cooperative graph before view lowering.
     * @return Graph where inactive lanes reach every exchange and read zeros.
     * @throws std::logic_error On invalid graph structure.
     */
    [[nodiscard]] static Kernel MaskTail(const Kernel& kernel);

    /**
     * @brief Schedule uniform exchanges as lane loops for the CPU executors.
     * @param kernel Checked cooperative program after any view lowering.
     * @return One CPU invocation per group with private spill slots.
     * @throws std::logic_error For unsupported cross-phase dependencies.
     */
    [[nodiscard]] static Kernel LowerGroups(const Kernel& kernel);

    /**
     * @brief Lower logical array accesses for independently sized or strided device bindings.
     * @param kernel Validated kernel with logical array indices.
     * @return A device program with physical offsets and guarded input reads.
     * @throws std::logic_error For invalid graph structure.
     */
    [[nodiscard]] static Kernel LowerViews(const Kernel& kernel);

    /**
     * @brief Freeze the primal part of a pure scalar map before recording its reverse pass.
     * @param result Lane expression belonging to this recording.
     * @return Independent forward kernel with one dense output.
     * @throws std::logic_error For an invalid expression, region or side effect.
     */
    [[nodiscard]] Kernel Forward(Value result);

    /**
     * @brief Transfer a nonempty, balanced program to its caller.
     * @param optimize Enable optional passes on the lowered graph.
     * @return Frozen instructions and owned signatures.
     * @throws std::logic_error For an incomplete recording.
     */
    Kernel Finish(bool optimize = true);

    /**
     * @brief Inspect the program being built.
     * @return Borrowed graph valid until Finish.
     */
    [[nodiscard]] const Kernel& Program() const noexcept {
        return kernel_;
    }

    /**
     * @brief Check identity and lexical visibility before accessing a definition.
     * @param value Borrowed operand.
     * @return The definition until the next insertion.
     * @throws std::logic_error For a stale, unrelated or inaccessible node.
     */
    const Node& Resolve(Value value) const;

    /**
     * @brief Distinguish builder objects from executable node indices.
     * @param value Candidate handle from the current recording.
     * @return True for a retained object. Recall still checks its type and scope.
     */
    [[nodiscard]] bool IsObject(Value value) const noexcept {
        return value.recording_ == token_ && SIZE_MAX - value.index_ < objects_.size();
    }

    /**
     * @brief Validate a tuple member without interpreting its stored type.
     * @param member Scalar or retained object in the active lexical region.
     * @throws std::logic_error For an expired handle or an escaped definition.
     */
    void CheckScope(Value member) const {
        const auto owner = IsObject(member) ? objects_[SIZE_MAX - member.index_].first : member;
        (void)Resolve(owner);
    }

    /**
     * @brief Test an opaque handle before routing a type-specific operation.
     * @tparam T Expected builder object type.
     * @param value Candidate scalar or object.
     * @return True for a matching object. Recall still checks lexical visibility.
     */
    template <typename T>
    [[nodiscard]] bool Holds(Value value) const noexcept {
        return IsObject(value) &&
               std::any_cast<T>(&objects_[SIZE_MAX - value.index_].second) != nullptr;
    }

    /**
     * @brief Retain a typed builder object without emitting a device instruction.
     * @param object Query or aggregate made of graph handles.
     * @param owner Definition whose scope bounds the object lifetime.
     * @return An opaque handle in a disjoint, descending index range.
     * @throws std::logic_error For an expired or out-of-scope owner.
     */
    template <typename T>
    [[nodiscard]] Value Keep(const T& object, Value owner) {
        (void)Resolve(owner);
        objects_.emplace_back(owner, object);
        return {token_, SIZE_MAX - (objects_.size() - 1)};
    }

    /**
     * @brief Recover a query while preserving recording and lexical isolation.
     * @param handle Object returned by Keep.
     * @return A copy sharing the recorded mutable locals.
     * @throws std::logic_error For an unrelated type, scope or recording.
     */
    template <typename T>
    [[nodiscard]] T Recall(Value handle) const {
        const auto id = SIZE_MAX - handle.index_;
        if (handle.recording_ != token_ || id >= objects_.size()) {
            throw std::logic_error("Invalid graph object");
        }
        const auto& [owner, object] = objects_[id];
        (void)Resolve(owner);
        const auto* result = std::any_cast<T>(&object);
        if (!result) {
            throw std::logic_error("Unexpected graph object type");
        }
        return *result;
    }

    /**
     * @brief Append an ordered instruction after validating its edges.
     * @param op Primitive operation.
     * @param type Owned result type key.
     * @param args Operands in evaluation order.
     * @param data Opcode-specific payload.
     * @return A handle to the inserted instruction.
     * @throws std::logic_error For inaccessible operands.
     */
    Value Append(Op op, std::string_view type, std::span<const Value> args, std::size_t data);

    /**
     * @brief Reserve one unique binding at the root.
     * @param op Input, buffer or parameter.
     * @param name Name copied into the binding table.
     * @param type Type key for opaque resources, empty for scalar bindings.
     * @param atomicCount Number of words for atomic storage, zero otherwise.
     * @return A typed handle to the slot.
     * @throws std::logic_error For duplicate names or nested declarations.
     */
    Value
    Bind(Op op, std::string_view name, std::string_view type = {}, std::uint32_t atomicCount = 0);

    /**
     * @brief Enter a structured conditional or loop for either frontend.
     * @param op IF, LOOP or WHILE.
     * @param args Exactly one boolean for IF and no operands for loops.
     * @return Opening instruction, usable as the induction variable for LOOP.
     * @throws std::logic_error For an invalid opener or predicate.
     */
    Value BeginRegion(Op op, std::span<const Value> args);

    /**
     * @brief Link one loop predicate to its immediately enclosing WHILE.
     * @param condition Boolean recomputed before each iteration.
     * @throws std::logic_error For an invalid or duplicate predicate.
     */
    void TestRegion(Value condition);

    /**
     * @brief Close the innermost region and link both ends.
     * @throws std::logic_error For an unmatched end or a missing while test.
     */
    void EndRegion();

    /**
     * @brief Link a block opener and terminator for interpreters and generators.
     * @param op Conditional or loop opcode.
     * @param args Predicate for conditionals only.
     * @param body Called once with the opening instruction.
     * @throws std::logic_error For a non-boolean guard.
     */
    void Region(Op op, std::span<const Value> args, const std::function<void(Value)>& body);

    /**
     * @brief Record one checked call with independent projections.
     * @param operation Borrowed concrete contract.
     * @param arguments Ordered input handles.
     * @return Handles to typed results.
     * @throws std::logic_error For invalid types or arity.
     */
    std::vector<Value> Invoke(const Operator& operation, std::span<const Value> arguments);

    /**
     * @brief Preserve a floating operation before integer encoding hides its derivatives.
     * @param op Logical floating-point opcode.
     * @param args Original operands, copied during recording.
     * @param result Fresh narrow scalar or widened binary32 result.
     * @return The same result handle.
     * @throws std::logic_error For a duplicate instruction or invalid input count.
     */
    [[nodiscard]] Value TrackFloat16(Op op, std::initializer_list<Value> args, Value result);

    /**
     * @brief Register the joint derivative for a private group of scalar output instructions.
     * @param input Source scalar, vector or matrix.
     * @param output Scalar or newly computed aggregate in component order.
     * @param pullback Recording-time closure mapping an output seed to the input shape.
     * @return Result handle with grouped components. The callback never enters a frozen kernel.
     * @throws std::logic_error For invalid, overlapping or non-consecutive results.
     */
    [[nodiscard]] Value
    WithPullback(Value input, Value output, std::function<Value(Value)>&& pullback);

    /**
     * @brief Associate a joint derivative with scalar or shaped operands.
     * @param inputs Source handles, copied before returning.
     * @param output Scalar or consecutive components in definition order.
     * @param pullback Closure returning one matching derivative for each input.
     * @return Output with consecutive component storage.
     * @throws std::logic_error For invalid operands or non-consecutive outputs.
     */
    [[nodiscard]] Value WithPullbacks(
        std::span<const Value>                     inputs,
        Value                                      output,
        std::function<std::vector<Value>(Value)>&& pullback);

    /**
     * @brief Accumulate a vector-Jacobian product in one reverse traversal of the scalar IR.
     * @param outputs Homogeneous numeric components from the current recording.
     * @param inputs Flattened differentiation targets, including explicit read snapshots.
     * @param seeds One matching numeric weight per output, or empty for a single unit-weight
     * result.
     * @return Ordered derivatives in target precision, with zero for integer array inputs.
     * @throws std::logic_error For invalid operands, seed counts or unsupported effects.
     */
    [[nodiscard]] std::vector<Value> Gradient(
        std::span<const Value> outputs,
        std::span<const Value> inputs,
        std::span<const Value> seeds);

private:

    /**
     * @brief Choose one ordered rewrite pass for a frozen graph.
     */
    enum class Pass {
        /**
         * @brief Expand portable scalar formulas after symbolic differentiation.
         */
        MATH,

        /**
         * @brief Suppress memory effects in inactive workgroup lanes.
         */
        TAIL,

        /**
         * @brief Convert logical element indices to physical storage offsets.
         */
        VIEWS,
    };

    /**
     * @brief Replay a graph to expand math, guard inactive lanes or lower view addresses.
     * @param kernel Logical program with checked edges.
     * @param pass One rewrite applied in a separate recording context.
     * @param gradual Sorted instruction indices requiring gradual underflow during math lowering.
     * @return Program with remapped control flow and dependencies.
     * @throws std::logic_error On invalid graph structure.
     */
    [[nodiscard]] static Kernel
    Rewrite(const Kernel& kernel, Pass pass, std::span<const std::size_t> gradual = {});

    /**
     * @brief Outer context or null at the top level.
     */
    Recording* previous_;

    /**
     * @brief Identity independent of stack address reuse.
     */
    std::uint64_t token_;

    /**
     * @brief Program under construction.
     */
    Kernel kernel_;

    /**
     * @brief Ordered polar derivative steps awaiting lowering after all differentiation.
     */
    std::vector<std::size_t> gradual_;

    /**
     * @brief Build-time aggregates only. The frozen graph retains their scalar instructions.
     */
    std::vector<std::pair<Value, std::any>> objects_;

    /**
     * @brief Retain one group of final scalar instructions and its analytic reverse rule.
     */
    struct Pullback {
        /**
         * @brief First and last instruction in a consecutive result range.
         */
        std::size_t first_, last_;

        /**
         * @brief Source handles retained by this recording.
         */
        std::vector<Value> inputs_;

        /**
         * @brief Result handle retaining its precision and shape.
         */
        Value output_;

        /**
         * @brief Convert one shaped output seed into the source contribution.
         */
        std::function<std::vector<Value>(Value)> evaluate_;
    };

    /**
     * @brief Disjoint groups in emission order for a descending reverse sweep.
     */
    std::vector<Pullback> pullbacks_;

    /**
     * @brief Sparse scalar tape, discarded together with the recording.
     */
    std::vector<Float16Adjoint> narrow_;

    /**
     * @brief One-based current opener or zero at the root.
     */
    std::size_t block_ = 0;

    /**
     * @brief Root binding shared even by print sites nested in different branches.
     */
    Value diagnostic_buffer_{};

    /**
     * @brief Collect primal prints only while evaluating a tape callback.
     */
    bool watch_prints_ = false;

    /**
     * @brief Enable reverse printing only for the sweep following the frozen forward map.
     */
    bool replay_prints_ = false;

    /**
     * @brief Primal print positions in insertion order, discarded with this recording.
     */
    std::vector<PrintSite> prints_;

    /**
     * @brief Whether any observable command outside the diagnostic log has been recorded.
     */
    bool has_effect_ = false;
};

/**
 * @brief Preserve the exact bits of a finite literal.
 * @param value Scalar source.
 * @return A constant node.
 * @throws std::logic_error For nonfinite input or no recording.
 */
Value Literal(float value);

/**
 * @brief Check the built-in signatures used by expression factories.
 * @param op Scalar or storage operation.
 * @param args Ordered source handles.
 * @return The result or a void statement.
 * @throws std::logic_error On invalid operands.
 */
Value Emit(Op op, std::initializer_list<Value> args);

}  // namespace XOS::Parallix::Detail

#endif
