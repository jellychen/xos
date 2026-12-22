/**
 * @file session.h
 * @brief Provides optional user choices, verified previews and undo for polygon soup repair.
 */

#ifndef TS_SOUP_DOCTOR_ASSIST_SESSION_H
#define TS_SOUP_DOCTOR_ASSIST_SESSION_H

#include "analysis.h"
#include "candidate.h"

#include <initializer_list>
#include <memory>
#include <span>

namespace XOS::TS::SoupDoctor {

/**
 * @brief Edits a borrowed Soup by explicit confirmation or one-step repair.
 * @details The target must outlive this single-threaded session. Selection ids refer to
 * the current revision. External buffer changes block publication and history traversal.
 * @code
 * Session edit(mesh);
 * if (edit.BridgeBoundaries(0, 1) && edit.Preview().IsValid()) {
 *     const bool saved = edit.Commit();
 * }
 * @endcode
 */
class Session final {
public:

    /**
     * @brief Captures a revision and delays diagnostic indexing until needed.
     * @param target Caller-owned object, replaced only by commit or history traversal.
     */
    explicit Session(Soup& target);

    /**
     * @brief Releases private revisions and leaves the public mesh unchanged.
     */
    ~Session();

    /**
     * @brief Borrows source diagnostics, ordered boundaries and selectable regions.
     * @return Cached analysis until a revision change or session destruction.
     */
    [[nodiscard]] const Analysis& Analyze() const;

    /**
     * @brief Locks a polygon's original corner order, positions and chart.
     * @param face Source polygon number.
     * @return False for an invalid face.
     */
    bool ProtectFace(uint32_t face);

    /**
     * @brief Locks a complete face selection atomically.
     * @param faces Source ids copied during this call.
     * @return False without partial selection when any id is invalid.
     */
    bool ProtectFaces(std::span<const uint32_t> faces);

    /**
     * @brief Locks several source polygons by number.
     * @param faces Source polygon numbers.
     * @return False when any id is invalid.
     */
    bool ProtectFaces(std::initializer_list<uint32_t> faces);

    /**
     * @brief Locks the incident faces of a diagnosed problem.
     * @param region Index in Analyze().regions_.
     * @return False for an unknown region or one without incident faces.
     */
    bool ProtectRegion(uint32_t region);

    /**
     * @brief Keeps a measured edge intact while allowing neighboring faces to be rebuilt.
     * @param a Source start vertex.
     * @param b Source end vertex.
     * @return False for an invalid or absent side.
     */
    bool ProtectEdge(uint32_t a, uint32_t b);

    /**
     * @brief Marks a crossing child shell as positive material.
     * @param face Any source polygon on that shell.
     * @return False for an invalid selection. Replaces the previous role of that shell.
     */
    bool MarkSolid(uint32_t face);

    /**
     * @brief Marks a crossing child shell as an interior wall.
     * @param face Any source polygon on that shell.
     * @return False for an invalid selection. Replaces the previous role of that shell.
     */
    bool MarkCavity(uint32_t face);

    /**
     * @brief Requires a model-space point to remain inside material.
     * @param point Finite position away from the final surface.
     * @return False for nonfinite coordinates.
     */
    bool KeepSolid(glm::dvec3 point);

    /**
     * @brief Requires a model-space point to stay in empty space.
     * @param point Finite position away from the final surface.
     * @return False for nonfinite coordinates.
     */
    bool KeepVoid(glm::dvec3 point);

    /**
     * @brief Pairs the only two simple openings, ordering them by measured area.
     * @return False when a unique pair is unavailable or conflicting.
     */
    bool BridgeBoundaries();

    /**
     * @brief Associates one inner cycle with an outer rim. Repeat for multiple holes.
     * @param outer Exterior boundary id from Analyze().boundaries_.
     * @param inner Interior boundary id from the same revision.
     * @return False for conflicting or invalid assignments. Geometry is checked at preview.
     */
    bool BridgeBoundaries(uint32_t outer, uint32_t inner);

    /**
     * @brief Caps the only simple opening without requiring an index.
     * @return False unless the input has one available rim.
     */
    bool CapBoundary();

    /**
     * @brief Keeps a cap independent of neighboring openings.
     * @param boundary Simple cycle number.
     * @return False when the boundary is invalid or already part of a bridge.
     */
    bool CapBoundary(uint32_t boundary);

    /**
     * @brief Places a peak on the only simple opening.
     * @param point Desired tip in model units.
     * @return False unless the input has one available rim and a finite point.
     */
    bool SetPeak(glm::vec3 point);

    /**
     * @brief Reconstructs a missing fan from a specified apex and measured boundary.
     * @param boundary Simple cycle number.
     * @param point Tip in model units. Its projection must lie inside the rim's kernel.
     * @return False for a conflicting assignment or invalid position.
     */
    bool SetPeak(uint32_t boundary, glm::vec3 point);

    /**
     * @brief Defers an opening and blocks solid publication until its disposition is resolved.
     * @param boundary Simple cycle number.
     * @return False for an invalid or paired cycle.
     */
    bool DeferBoundary(uint32_t boundary);

    /**
     * @brief Returns a cycle and any bridges attached to it to automatic closure.
     * @param boundary Simple cycle number.
     * @return False for an invalid selection.
     */
    bool ResetBoundary(uint32_t boundary);

    /**
     * @brief Clears all current choices and previews without losing committed history.
     */
    void Clear();

    /**
     * @brief Validates a private candidate. Calling Analyze beforehand is optional.
     * @param pipeline Optional representation and stage selection.
     * @param options Additional one-call budgets, markers and probes borrowed during validation.
     * @return An independent preview handle, with diagnostics even on failure.
     * @throws std::invalid_argument For incompatible tolerance values.
     */
    [[nodiscard]] Candidate Preview(const Pipeline& pipeline = {}, const Options& options = {});

    /**
     * @brief Returns the most recent attempt, including diagnostics from one-step repair.
     * @return A cheap handle, empty before preview or after cancellation.
     */
    [[nodiscard]] Candidate LastPreview() const noexcept;

    /**
     * @brief Publishes the latest valid proposal if its revision is still current.
     * @return False without changing buffers or history on failure.
     */
    [[nodiscard]] bool Commit();

    /**
     * @brief Chooses an audited proposal from several previews of the same selections.
     * @param candidate Preview created in this session before any selection change.
     * @return False for a failed, stale, foreign or cancelled proposal.
     */
    [[nodiscard]] bool Commit(const Candidate& candidate);

    /**
     * @brief Runs preview and commit in one call.
     * @param pipeline Optional representation and stage selection.
     * @param options Additional one-call fidelity bounds.
     * @return True only for an accepted and current result.
     * @throws std::invalid_argument For incompatible tolerance values.
     */
    [[nodiscard]] bool Repair(const Pipeline& pipeline = {}, const Options& options = {});

    /**
     * @brief Invalidates outstanding previews, keeping all selections and committed history.
     */
    void Cancel() noexcept;

    /**
     * @brief Restores a prior snapshot including input defects, attributes and selections.
     * @return False if unavailable or the target was changed outside this session.
     */
    [[nodiscard]] bool Undo();

    /**
     * @brief Reapplies a previously verified revision, including its selections.
     * @return False for an external edit or when no later revision exists.
     */
    [[nodiscard]] bool Redo();

private:

    struct State;

    /**
     * @brief Private snapshot history, lazily built selection index and current proposal.
     */
    std::unique_ptr<State> state_;
};

}

#endif
