/**
 * @file session.cc
 * @brief Implements optional guided repair on isolated versions of a Soup.
 */

#include "session.h"

#include "guidance.h"
#include "state.h"

#include <algorithm>
#include <array>

namespace XOS::TS::SoupDoctor {
namespace {

/**
 * @brief Combines session-owned and one-call selections without retaining caller spans.
 * @param saved Immutable session selection.
 * @param scratch Allocated only to concatenate two nonempty ranges.
 * @param extra Additional borrowed constraints for just this preview.
 * @return View valid for the duration of the pipeline call.
 */
template <class T>
std::span<const T>
Combine(const std::vector<T>& saved, std::vector<T>& scratch, std::span<const T> extra) {
    if (extra.empty()) {
        return saved;
    }
    if (saved.empty()) {
        return extra;
    }
    scratch.reserve(saved.size() + extra.size());
    scratch.insert(scratch.end(), saved.begin(), saved.end());
    scratch.insert(scratch.end(), extra.begin(), extra.end());
    return scratch;
}

/**
 * @brief Confirms that each locked side still occurs with exactly the measured endpoints.
 * @param source Original geometry used to pick edges.
 * @param target Verified candidate, possibly renumbered or triangulated.
 * @param edges Source edge selection.
 * @return False for any removed, split or displaced protected edge.
 */
bool PreservesEdges(const Soup& source, const Soup& target, std::span<const Edge> edges) {
    if (edges.empty()) {
        return true;
    }
    /*
     * The publication audit forbids coincident vertices, so exact endpoint
     * positions identify one edge even after compaction changes its indices.
     */
    using Coordinate = std::array<float, 3>;
    using Segment    = std::array<Coordinate, 2>;
    const auto key   = [](glm::vec3 a, glm::vec3 b) {
        Segment pair{
            Coordinate{a.x, a.y, a.z},
            Coordinate{b.x, b.y, b.z}
        };
        if (pair[1] < pair[0]) {
            std::swap(pair[0], pair[1]);
        }
        return pair;
    };
    /*
     * A clean result has unique positions. If all locked endpoints kept
     * their indices and positions, skip searching sides not incident to
     * those vertices. A renumbered mesh uses the full geometric lookup.
     */
    const auto        points = target.Vertices().View();
    std::vector<bool> marked(points.size());
    const auto        retained = [&](uint32_t v) {
        return v < points.size() && points[v] == source.Vertices()[v];
    };
    bool                 stable = true;
    std::vector<Segment> wanted;
    wanted.reserve(edges.size());
    for (auto [a, b] : edges) {
        wanted.push_back(key(source.Vertices()[a], source.Vertices()[b]));
        if (stable) {
            stable = retained(a) && retained(b);
            if (stable) {
                marked[a] = true;
                marked[b] = true;
            }
        }
    }
    std::ranges::sort(wanted);
    wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
    std::vector<bool> found(wanted.size());
    size_t            remaining = wanted.size();
    const auto        sizes     = target.FacesVerticesCount().View();
    const auto        starts    = target.FacesVerticesStart().View();
    const auto        indices   = target.FacesIndices().View();
    size_t            cursor    = 0;
    for (size_t face = 0; face < sizes.size(); ++face) {
        const auto first = starts.empty() ? cursor : starts[face];
        cursor           = first + sizes[face];
        auto previous    = indices[cursor - 1];
        for (auto vertex : indices.subspan(first, sizes[face])) {
            if (stable && (!marked[previous] || !marked[vertex])) {
                previous = vertex;
                continue;
            }
            const auto side = key(points[previous], points[vertex]);
            const auto it   = std::ranges::lower_bound(wanted, side);
            if (it != wanted.end() && *it == side && !found[it - wanted.begin()]) {
                found[it - wanted.begin()] = true;
                if (!--remaining) {
                    return true;
                }
            }
            previous = vertex;
        }
    }
    return false;
}

}

/**
 * @brief Creates a session with an independent original revision.
 * @param target Live mesh retained by its owner.
 */
Session::Session(Soup& target) : state_(std::make_unique<State>(target)) {
}

/**
 * @brief Releases the history without publishing pending edits.
 */
Session::~Session() = default;

/**
 * @brief Reuses the diagnostic index until the source version changes.
 * @return Immutable input selections.
 */
const Analysis& Session::Analyze() const {
    if (!state_->analysis_) {
        state_->analysis_ = std::make_unique<Analysis>(state_->Source());
    }
    return *state_->analysis_;
}

/**
 * @brief Drops active choices and revokes proposals without changing revision history.
 */
void Session::Clear() {
    state_->Edits() = {};
    state_->Select(true);
}

/**
 * @brief Evaluates an isolated model with the original mandatory publication checks.
 * @param pipeline Stage policy and representation.
 * @param options One-call constraints, combined with session-owned selections.
 * @return Copyable proposal. Failed attempts expose only diagnostics.
 * @throws std::invalid_argument For invalid numeric bounds.
 */
Candidate Session::Preview(const Pipeline& pipeline, const Options& options) {
    state_->latest_  = {};
    auto      report = std::make_shared<Report>();
    Candidate result;
    result.report_     = report;
    const auto& source = state_->Source();
    if (state_->invalid_selection_ || !state_->Current()) {
        report->repair_error_         = RepairError::INVALID_INPUT;
        report->details_.input_faces_ = report->details_.output_faces_ = source.FacesCount();
        state_->latest_                                                = result;
        return result;
    }

    /*
     * Repeated previews may compare representations without sharing mutable
     * buffers. The token expires on any selection change or history traversal.
     */
    if (!state_->token_) {
        state_->token_ = std::make_shared<const unsigned>(0);
    }
    const auto&         edits = state_->Edits();
    Detail::Constraints scratch;
    Options             limits = options;
    limits.protected_faces_    = Combine(edits.faces_, scratch.faces_, options.protected_faces_);
    limits.solid_faces_        = Combine(edits.solids_, scratch.solids_, options.solid_faces_);
    limits.cavity_faces_       = Combine(edits.cavities_, scratch.cavities_, options.cavity_faces_);
    limits.solid_samples_      = Combine(edits.inside_, scratch.inside_, options.solid_samples_);
    limits.void_samples_       = Combine(edits.outside_, scratch.outside_, options.void_samples_);

    Detail::Guidance guidance;
    const auto       selected = std::ranges::any_of(edits.choices_, [](const auto& choice) {
        return choice.closure_ != Detail::Closure::AUTOMATIC;
    });
    if (selected) {
        guidance.boundaries_ = Analyze().boundaries_;
        guidance.choices_    = edits.choices_;
    }
    /*
     * The pipeline already packs into separate buffers. Borrow the immutable
     * snapshot instead of duplicating all positions, indices and attributes.
     */
    Soup       mesh;
    const bool accepted = Detail::RunPipeline(
        pipeline, source, mesh, limits, report.get(), selected ? &guidance : nullptr);
    if (accepted &&
        !PreservesEdges(source, report->details_.committed_ ? mesh : source, edits.edges_)) {
        /*
         * Report a refused candidate in source numbering, just as the
         * automatic pipeline does after a failed preservation audit.
         */
        auto details            = std::move(report->details_);
        details.rejected_faces_ = std::move(report->changed_faces_);
        details.committed_      = false;
        details.output_faces_   = source.FacesCount();
        details.inferred_faces_.clear();
        details.validation_.status_  = StageStatus::FAILED;
        *report                      = Inspect(source, limits);
        report->details_             = std::move(details);
        report->preservation_failed_ = true;
        report->repair_error_        = RepairError::PRESERVATION;
    } else if (accepted) {
        result.token_ = state_->token_;
        result.mesh_  = report->details_.committed_ ? std::make_shared<const Soup>(std::move(mesh))
                                                    : state_->history_[state_->cursor_].first;
    }
    state_->latest_ = result;
    return result;
}

/**
 * @brief Returns the most recent diagnostic handle.
 * @return Empty before the first proposal or after cancellation.
 */
Candidate Session::LastPreview() const noexcept {
    return state_->latest_;
}

/**
 * @brief Publishes the latest candidate when current and valid.
 * @return False if no proposal is ready.
 */
bool Session::Commit() {
    return Commit(state_->latest_);
}

/**
 * @brief Publishes one audited revision without sharing writable storage with preview handles.
 * @param candidate Proposal from this session's current selection generation.
 * @return True on publication or a verified no-op, false on any stale or invalid proposal.
 */
bool Session::Commit(const Candidate& candidate) {
    if (!candidate.IsValid() || !state_->token_ || candidate.token_ != state_->token_ ||
        !state_->Current()) {
        return false;
    }
    if (candidate.Audit().details_.committed_) {
        /*
         * Allocate before altering the target or dropping the redo branch.
         * History shares the immutable preview. The live mesh owns a deep copy.
         */
        Soup  output  = *candidate.mesh_;
        auto& history = state_->history_;
        history.reserve(state_->cursor_ + 2);
        history.resize(state_->cursor_ + 1);
        history.emplace_back(candidate.mesh_, Detail::Constraints{});
        state_->target_ = std::move(output);
        ++state_->cursor_;
        state_->analysis_.reset();
    }
    state_->token_.reset();
    state_->latest_ = candidate;
    return true;
}

/**
 * @brief Previews and immediately confirms a valid candidate.
 * @param pipeline Stage policy and representation.
 * @param options Additional constraints for this call.
 * @return True on a successful publication or clean unchanged input.
 * @throws std::invalid_argument For invalid numeric bounds.
 */
bool Session::Repair(const Pipeline& pipeline, const Options& options) {
    return Commit(Preview(pipeline, options));
}

/**
 * @brief Invalidates all proposals without discarding selections.
 */
void Session::Cancel() noexcept {
    state_->latest_ = {};
    state_->token_.reset();
}

/**
 * @brief Restores the exact previous revision and its choices.
 * @return False on an empty history or external edit.
 */
bool Session::Undo() {
    return state_->cursor_ && state_->Restore(state_->cursor_ - 1);
}

/**
 * @brief Reapplies the next verified revision and its choices.
 * @return False on a missing revision or external edit.
 */
bool Session::Redo() {
    return state_->Restore(state_->cursor_ + 1);
}

}
