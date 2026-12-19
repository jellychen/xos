/**
 * @file boolean-generator.h
 * @brief Non-destructive, ordered Boolean evaluation on closed polygon surfaces.
 */

#ifndef TS_SURFACE_BOOLEAN_BOOLEAN_GENERATOR_H
#define TS_SURFACE_BOOLEAN_BOOLEAN_GENERATOR_H

#include "boolean-map.h"
#include "boolean/constants.h"
#include "surface/mesh.h"

#include <memory>
#include <vector>

namespace XOS::TS::Surface {

namespace Detail {
struct BooleanResult;
}

/**
 * @brief Retains live operands and checked COW prefixes on one owning thread.
 * @details Evaluate in order from the control mesh. Operand positions in the map
 * start at one and include disabled steps. Save a snapshot before Apply for undo.
 * @code
 * BooleanGenerator holes;
 * holes.Append(drill, Boolean::A_NOT_B);
 * BooleanMap selection;
 * auto preview = holes.Preview(plate, &selection);
 * @endcode
 */
class BooleanGenerator final {
public:

    /**
     * @brief Appends an operand whose future edits are detected at evaluation.
     * @param mesh Shared input in control coordinates, required even for an empty solid.
     * @param op Operation between the running solid and this operand.
     * @return Zero-based index, or SIZE_MAX for an invalid request.
     */
    size_t Append(std::shared_ptr<const Mesh> mesh, Boolean op = Boolean::A_NOT_B);

    /**
     * @brief Inserts an operand and invalidates the affected suffix.
     * @param index Insertion position from zero through Count.
     * @param mesh Shared operand in control coordinates.
     * @param op Operation applied at this position.
     * @return True on successful insertion.
     */
    [[nodiscard]] bool Insert(size_t index, std::shared_ptr<const Mesh> mesh, Boolean op);

    /**
     * @brief Replaces one operand and operation without changing its visibility.
     * @param index Existing zero-based position.
     * @param mesh New shared operand.
     * @param op Operation at this position.
     * @return True on success.
     */
    [[nodiscard]] bool Replace(size_t index, std::shared_ptr<const Mesh> mesh, Boolean op);

    /**
     * @brief Changes the operation without rebinding its operand.
     * @param index Existing zero-based position.
     * @param op New operation.
     * @return True on success.
     */
    [[nodiscard]] bool SetOperation(size_t index, Boolean op);

    /**
     * @brief Toggles a step without changing operand numbering.
     * @param index Existing zero-based position.
     * @param enabled Whether the step participates.
     * @return True on success.
     */
    [[nodiscard]] bool SetEnabled(size_t index, bool enabled);

    /**
     * @brief Moves an operand together with its operation and visibility.
     * @param from Current zero-based position.
     * @param to Final zero-based position.
     * @return True for valid positions.
     */
    [[nodiscard]] bool Move(size_t from, size_t to);

    /**
     * @brief Removes one operand and releases affected results.
     * @param index Existing zero-based position.
     * @return True on success.
     */
    [[nodiscard]] bool Remove(size_t index);

    /**
     * @brief Releases all operands and cached versions.
     */
    void Clear() noexcept;

    /**
     * @brief Counts configured operands after the base.
     * @return Number of steps including disabled entries.
     */
    [[nodiscard]] size_t Count() const noexcept {
        return stages_.size();
    }

    /**
     * @brief Reports cache misses during the last evaluation.
     * @return Number of enabled steps evaluated, including a failed attempt.
     */
    [[nodiscard]] size_t Recomputed() const noexcept {
        return recomputed_;
    }

    /**
     * @brief Evaluates checked prefixes and returns a private editable branch.
     * @param base Read-only control mesh, in the same coordinates as all cutters.
     * @param mapping Optional source selection replaced only on success.
     * @return Null on rejection. A valid empty solid has a non-null mesh with zero faces.
     */
    [[nodiscard]] std::shared_ptr<Mesh> Preview(const Mesh& base, BooleanMap* mapping = nullptr);

    /**
     * @brief Partitions concave faces on a separate branch for subsequent crease subdivision.
     * @param base Control solid in the same space as the operands.
     * @param mapping Optional face sources and original seams of the prepared cage.
     * @return Checked cage or null if a required diagonal is unsafe.
     */
    [[nodiscard]] std::shared_ptr<Mesh> PreviewCage(
        const Mesh& base,
        BooleanMap* mapping = nullptr);

    /**
     * @brief Publishes a successful preview once and clears the applied expression.
     * @param base Active control mesh, unchanged on failure. Reacquire properties on success.
     * @param mapping Optional source selection replaced only on success.
     * @return True for a checked solid or the empty set.
     */
    [[nodiscard]] bool Apply(Mesh& base, BooleanMap* mapping = nullptr);

private:

    /**
     * @brief One live operand and its independently retained validated versions.
     */
    struct Stage {
        /**
         * @brief Owned operand and the last valid input snapshot.
         */
        std::shared_ptr<const Mesh> mesh_;
        std::shared_ptr<const Mesh> checked_;

        /**
         * @brief Immutable evaluated prefix ending at this operand.
         */
        std::shared_ptr<const Detail::BooleanResult> result_;

        /**
         * @brief Directed set operation and participation flag.
         */
        Boolean op_      = Boolean::A_NOT_B;
        bool    enabled_ = true;
    };

    /**
     * @brief Drops prefix outputs whose inputs or operand numbers changed.
     * @param first First affected stage.
     */
    void Invalidate(size_t first) noexcept;

    /**
     * @brief Validates inputs and rebuilds only changed prefixes.
     * @param base Current control version.
     * @return Borrowed result until the next mutation or evaluation, or null on rejection.
     */
    [[nodiscard]] const Detail::BooleanResult* Evaluate(const Mesh& base);

    /**
     * @brief Ordered steps and validated base, private to this generator.
     */
    std::vector<Stage>                           stages_;
    std::shared_ptr<const Detail::BooleanResult> root_;

    /**
     * @brief Last certified subdivision cage, invalidated with any changed prefix.
     */
    std::shared_ptr<const Detail::BooleanResult> cage_;

    /**
     * @brief Number of evaluated stages on the most recent call.
     */
    size_t recomputed_ = 0;
};

}

#endif
