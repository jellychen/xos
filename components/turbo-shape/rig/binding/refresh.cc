/**
 * @file refresh.cc
 * @brief Recomputes unlocked rest weights without replacing the armature or its animation.
 */

#include "rig/state.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Rig {

namespace {

/**
 * @brief Retains exact protected values and explicit zero memberships.
 * @param row Normalized heat weights of unlocked bones only.
 * @param original Existing normalized contributions.
 * @param locks Read-only protection flags by bone ID.
 */
void MergeLocked(Weights& row, const Weights& original, const std::vector<bool>& locks) {
    /*
     * Scale the unlocked prefix once. Appending existing protected entries
     * never introduces a newly locked group on an unpainted vertex.
     */
    const size_t freeCount = row.size();
    double       fixed     = 0;
    for (const auto& entry : original) {
        if (locks[entry.bone_]) {
            fixed += entry.weight_;
            row.push_back(entry);
        }
    }
    if (row.size() == freeCount) {
        return;
    }
    const double available = std::max(0.0, 1 - fixed);
    for (size_t i = 0; i < freeCount; ++i) {
        row[i].weight_ *= available;
    }
    std::ranges::sort(row, {}, &Influence::bone_);
}

/**
 * @brief Identifies a full replacement where every COW page would detach.
 * @param current Original shared pages.
 * @param solved New rows in original vertex order.
 * @return True if moving the complete result retains as much sharing as per-row edits.
 */
bool EveryPageChanged(const Detail::Rows& current, const Detail::Rows& solved) {
    for (size_t start = 0; start < current.size(); start += Detail::kRowsPerPage) {
        const auto end = std::min(start + Detail::kRowsPerPage, current.size());
        size_t     i   = start;
        while (i < end && Detail::SameWeights(current.Ref(i), solved.Ref(i))) {
            ++i;
        }
        if (i == end) {
            return false;
        }
    }
    return true;
}

}

/**
 * @brief Refreshes the entire binding as a single reversible edit.
 * @return Success without recording history when every row is unchanged.
 */
Result Session::RefreshWeights() {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    return ApplyHeat({});
}

/**
 * @brief Validates the selection before spending work on the global heat field.
 * @param vertices Logical vertex IDs in any order, including repeats.
 * @return Failure for the first out-of-range ID or an unsafe candidate.
 */
Result Session::RefreshWeights(std::span<const uint32_t> vertices) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (vertices.empty()) {
        return {};
    }
    for (const auto id : vertices) {
        if (id >= current_->rows_.size()) {
            return {Status::INVALID, id};
        }
    }
    std::vector<uint32_t> unique(vertices.begin(), vertices.end());
    std::ranges::sort(unique);
    unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
    return ApplyHeat(unique);
}

/**
 * @brief Computes into private storage before detaching any published weight page.
 * @param vertices Unique valid IDs, or empty to include the complete rest mesh.
 * @return Publication result. No change keeps both history branches and cached frames.
 */
Result Session::ApplyHeat(std::span<const uint32_t> vertices) {
    const auto& locks  = current_->locked_;
    const auto& rows   = current_->rows_;
    const bool  locked = std::ranges::find(locks, true) != locks.end();

    /*
     * A fully protected vertex has no remaining support to assign. Exclude
     * these rows from the output while retaining them in the heat equation.
     */
    std::vector<uint32_t> editable;
    if (locked) {
        if (std::ranges::find(locks, false) == locks.end()) {
            return {};
        }
        const size_t count = vertices.empty() ? rows.size() : vertices.size();
        editable.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            const auto id = vertices.empty() ? i : vertices[i];
            if (std::ranges::any_of(rows.Ref(id), [&](const Influence& entry) {
                    return entry.weight_ > 0 && !locks[entry.bone_];
                })) {
                editable.push_back(id);
            }
        }
        if (editable.empty()) {
            return {};
        }
        vertices = editable;
    }

    Detail::Rows solved;
    if (const auto result = Detail::AutoBind(*current_, solved, vertices); !result) {
        return result;
    }

    /*
     * A first full refresh can replace every page. A local edit instead
     * shares all untouched pages with the preceding undo version.
     */
    auto next = std::make_shared<Detail::State>(*current_);
    if (vertices.empty() && EveryPageChanged(rows, solved)) {
        next->rows_ = std::move(solved);
        return Publish(next);
    }
    for (uint32_t slot = 0; slot < solved.size(); ++slot) {
        const auto  id          = vertices.empty() ? slot : vertices[slot];
        auto&       replacement = solved[slot];
        const auto& original    = rows.Ref(id);
        if (locked) {
            MergeLocked(replacement, original, locks);
        }
        if (!Detail::SameWeights(original, replacement)) {
            next->rows_[id] = std::move(replacement);
        }
    }
    return next->rows_.SharesStorageWith(rows) ? Result{} : Publish(next);
}

}
