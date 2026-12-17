/**
 * @file modifier-stack.h
 * @brief Ordered, non-destructive surface edits with reusable COW intermediates.
 */

#ifndef TS_SURFACE_MODIFIER_MODIFIER_STACK_H
#define TS_SURFACE_MODIFIER_MODIFIER_STACK_H

#include "surface/mesh.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <vector>

namespace XOS::TS::Surface {

/**
 * @brief Evaluates a sequence of independent edits on private surface versions.
 * @details Use from one owning thread. Capture immutable parameters by value, or invalidate
 * a stage after changing a borrowed dependency. Positions are zero-based and change
 * when stages are inserted, removed or reordered. Never reenter or mutate the stack
 * from a callback. An independent copy can retain the configuration for undo.
 * @code
 * ModifierStack stack(true);
 * stack.Append([](auto& work) { return DeformationOps::OP(work).MirrorX(); });
 * auto preview = stack.Preview(*mesh);
 * @endcode
 */
class ModifierStack final {
public:

    /**
     * @brief Receives an isolated working mesh. Return false to reject the evaluation.
     */
    using Edit = std::function<bool(std::shared_ptr<Mesh>&)>;

    /**
     * @brief Selects the topology policy for the source and every intermediate result.
     * @param requireClosed Require a nonempty closed surface throughout the stack.
     */
    explicit ModifierStack(bool requireClosed = false) noexcept : closed_(requireClosed) {
    }

    /**
     * @brief Appends one enabled edit without invalidating the existing prefix.
     * @param edit Callback moved into the stack. Its captures must outlive evaluation.
     * @return Zero-based position of the new stage.
     * @throws std::invalid_argument If the callback is empty.
     * @throws std::logic_error If a callback tries to append during evaluation.
     */
    size_t Append(Edit edit);

    /**
     * @brief Inserts an enabled operation before the given position.
     * @param index Desired position in [0, Count()]. Count() appends.
     * @param edit Callback moved into the stack on success.
     * @return False for a missing position, empty operation or active evaluation.
     */
    [[nodiscard]] bool Insert(size_t index, Edit edit);

    /**
     * @brief Replaces a stage without changing its enabled state.
     * @param index Current position.
     * @param edit Replacement operation owned by the stack.
     * @return False for a missing position, empty operation or active evaluation.
     */
    [[nodiscard]] bool Replace(size_t index, Edit edit);

    /**
     * @brief Toggles an operation and discards affected downstream previews.
     * @param index Current position.
     * @param enabled Whether the operation contributes to the evaluated surface.
     * @return False for an invalid index or active evaluation.
     */
    [[nodiscard]] bool SetEnabled(size_t index, bool enabled);

    /**
     * @brief Checks whether a stage contributes to the result.
     * @param index Current position.
     * @return False for a disabled or missing stage.
     */
    [[nodiscard]] bool IsEnabled(size_t index) const noexcept {
        return index < Count() && stages_[index].enabled_;
    }

    /**
     * @brief Changes the order while retaining unaffected intermediate versions.
     * @param from Current position.
     * @param to Desired final position.
     * @return False if a position is outside the stack or evaluation is active.
     */
    [[nodiscard]] bool Move(size_t from, size_t to);

    /**
     * @brief Moves a stage one position toward the input.
     * @param index Current position.
     * @return False if the move is unavailable, including at the first stage.
     */
    [[nodiscard]] bool MoveUp(size_t index) {
        return index > 0 && Move(index, index - 1);
    }

    /**
     * @brief Moves a stage one position toward the output.
     * @param index Current position.
     * @return False if the move is unavailable, including at the last stage.
     */
    [[nodiscard]] bool MoveDown(size_t index) {
        return index < Count() && Move(index, index + 1);
    }

    /**
     * @brief Deletes one operation.
     * @param index Position of the operation.
     * @return False for an invalid position or active evaluation.
     */
    [[nodiscard]] bool Remove(size_t index);

    /**
     * @brief Discards all operations and cached versions without modifying the source.
     * @details Preserves the topology policy and ignores calls during evaluation.
     */
    void Clear() noexcept;

    /**
     * @brief Drops cached results affected by a changed external dependency.
     * @param first Earliest affected position. Zero invalidates every operation.
     * @details Ignored during evaluation.
     */
    void Invalidate(size_t first = 0) noexcept;

    /**
     * @brief Checks topology and global triangle contacts before caching each changed geometry.
     * @details Apply can reuse already validated immutable stages without a second traversal.
     * @param source Control mesh, borrowed and never modified.
     * @return Independent editable result, or null if any stage rejects the operation.
     * @throws std::exception Exceptions from a callback propagate without modifying the source.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Preview(const Mesh& source);

    /**
     * @brief Checks global triangle contacts, publishes once and consumes the applied operations.
     * @param source Active version. Save a snapshot before applying to retain an undo branch.
     * @return False leaves the source and stack configuration unchanged.
     * @throws std::exception Exceptions from a callback leave the source unchanged.
     */
    [[nodiscard]] bool Apply(Mesh& source);

    /**
     * @brief Reports the number of configured operations, including disabled ones.
     * @return Current number of stages.
     */
    [[nodiscard]] size_t Count() const noexcept {
        return stages_.size();
    }

    /**
     * @brief Checks whether the stack has any configured operations.
     * @return True only if all stages have been removed.
     */
    [[nodiscard]] bool IsEmpty() const noexcept {
        return stages_.empty();
    }

private:

    /**
     * @brief Holds a callback and an immutable version of its last accepted output.
     */
    struct Stage {
        /**
         * @brief User operation invoked on an isolated snapshot.
         */
        Edit edit_;

        /**
         * @brief Checked result, or null after a configuration or input change.
         */
        std::shared_ptr<const Mesh> result_;

        /**
         * @brief Disabled stages pass their input through unchanged.
         */
        bool enabled_ = true;
    };

    /**
     * @brief Recomputes the invalid suffix without copying the final version.
     * @param source Control mesh, borrowed for the duration of the call.
     * @return Borrowed source or cached mesh until the next mutation, null on failure.
     * @throws std::exception Exceptions raised by an edit propagate before publication.
     */
    [[nodiscard]] const Mesh* Evaluate(const Mesh& source);

    /**
     * @brief Ordered edits and the COW root used to detect external mutations.
     */
    std::vector<Stage>          stages_;
    std::shared_ptr<const Mesh> root_;

    /**
     * @brief Require solid topology on every version when enabled.
     */
    bool closed_;

    /**
     * @brief Prevents a callback from invalidating its own stage or the evaluation cursor.
     */
    bool evaluating_ = false;
};

}

#endif
