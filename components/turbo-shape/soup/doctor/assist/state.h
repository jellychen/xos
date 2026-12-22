/**
 * @file state.h
 * @brief Internal repair history and invalidation rules for a single editing session.
 */

#ifndef TS_SOUP_DOCTOR_ASSIST_STATE_H
#define TS_SOUP_DOCTOR_ASSIST_STATE_H

#include "session.h"
#include "constraints.h"

#include <utility>

namespace XOS::TS::SoupDoctor {

/**
 * @brief Keeps one immutable mesh and its original-numbered choices per revision.
 */
struct Session::State {
    /**
     * @brief Caller-owned publication destination.
     */
    Soup& target_;

    /**
     * @brief Ordered history, including any undone revisions available for redo.
     */
    std::vector<std::pair<std::shared_ptr<const Soup>, Detail::Constraints>> history_;

    /**
     * @brief Active revision, always a valid index in history_.
     */
    size_t cursor_ = 0;

    /**
     * @brief Lazily allocated diagnostics for the current revision.
     */
    std::unique_ptr<Analysis> analysis_;

    /**
     * @brief Identity for proposals produced from one unchanged selection.
     */
    std::shared_ptr<const unsigned> token_;

    /**
     * @brief Last attempted preview, including invalid attempts.
     */
    Candidate latest_;

    /**
     * @brief Prevents a failed selection from falling through to automatic repair.
     */
    bool invalid_selection_ = false;

    /**
     * @brief Stores an independent baseline without borrowing application buffers.
     * @param target Publication destination.
     */
    explicit State(Soup& target);

    /**
     * @brief Borrows the current immutable input.
     * @return Original mesh until navigation or a new publication.
     */
    [[nodiscard]] const Soup& Source() const noexcept;

    /**
     * @brief Borrows the instructions belonging to the current input.
     * @return Session-owned constraints until navigation or a new publication.
     */
    [[nodiscard]] Detail::Constraints& Edits() noexcept;

    /**
     * @brief Verifies every source buffer before replacing application data.
     * @return False after any external mesh or attribute change.
     */
    [[nodiscard]] bool Current() const noexcept;

    /**
     * @brief Publishes a known historical version from an independent copy.
     * @param index Destination revision.
     * @return False when the revision or target is stale.
     */
    [[nodiscard]] bool Restore(size_t index);

    /**
     * @brief Invalidates older proposals after a user command.
     * @param valid Whether the new command is usable.
     * @return The command status.
     */
    bool Select(bool valid) noexcept;

    /**
     * @brief Assigns a role to a source shell, replacing any previous role.
     * @param face Original shell representative.
     * @param positive True for a material shell, false for a void.
     * @return False for a missing face.
     */
    bool Mark(uint32_t face, bool positive);

    /**
     * @brief Assigns an explicit closure to a cycle with no existing bridge conflicts.
     * @param id Boundary number in the selection index.
     * @param choice Desired closure.
     * @return False on conflicts or unknown cycles.
     */
    bool Assign(uint32_t id, Detail::Choice choice);
};

}

#endif
