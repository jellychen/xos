/**
 * @file edit-weights.cc
 * @brief Publishes single and bulk sparse weight edits under identical lock rules.
 */

#include "rig/state.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Rig {

namespace {

/**
 * @brief Restores exact locked values after normalizing a direct weight edit.
 * @param row Sorted normalized replacement.
 * @param original Existing sparse memberships.
 * @param locks Protected bone groups.
 * @return False for any membership change or meaningful change to a locked value.
 */
bool PreserveLocks(Weights& row, const Weights& original, const std::vector<bool>& locks) {
    const auto locked    = [&](const Influence& entry) { return locks[entry.bone_]; };
    auto       remaining = std::ranges::count_if(original, locked);
    double     fixed = 0, unlocked = 0;
    for (auto& entry : row) {
        if (!locked(entry)) {
            unlocked += entry.weight_;
            continue;
        }
        const auto old = std::ranges::lower_bound(original, entry.bone_, {}, &Influence::bone_);
        if (old == original.end() || old->bone_ != entry.bone_) {
            return false;
        }

        /*
         * A normalized row can sum to one minus a few ulps. Compare relatively
         * so rounding is harmless and an explicit locked zero remains exact.
         */
        const double tolerance = std::numeric_limits<double>::epsilon() *
                                 (row.size() + original.size() + 2) * old->weight_;
        if (std::abs(entry.weight_ - old->weight_) > tolerance) {
            return false;
        }
        entry.weight_ = old->weight_;
        fixed += old->weight_;
        --remaining;
    }
    if (remaining != 0) {
        return false;
    }
    if (fixed > 0 && unlocked > 0) {
        const double budget = std::max(0.0, 1 - fixed);
        for (auto& entry : row) {
            if (!locked(entry)) {
                entry.weight_ = entry.weight_ / unlocked * budget;
            }
        }
    }
    return true;
}

/**
 * @brief Validates one replacement before detaching the corresponding weight page.
 * @param next Private copy of the current binding.
 * @param vertex Valid logical row index.
 * @param weights Proposed group contributions.
 * @return Diagnostic for the first invalid value or lock violation.
 */
Result Replace(Detail::State& next, uint32_t vertex, std::span<const Influence> weights) {
    const auto& original = next.rows_.Ref(vertex);
    if (Detail::SameWeights(original, weights)) {
        return {};
    }
    Weights replacement(weights.begin(), weights.end());
    if (!Detail::Normalize(replacement, next.bones_.size())) {
        return {Status::INVALID_WEIGHTS, vertex};
    }
    if (!PreserveLocks(replacement, original, next.locked_)) {
        return {Status::LOCKED, vertex};
    }
    if (!Detail::SameWeights(original, replacement)) {
        next.rows_[vertex] = std::move(replacement);
    }
    return {};
}

}

/**
 * @brief Replaces one normalized sparse row while respecting locked contributions.
 * @param vertex Logical vertex index.
 * @param weights Unique bone contributions with positive total weight.
 * @return Failure for invalid weights, locked changes or unsafe deformation.
 */
Result Session::SetWeights(uint32_t vertex, std::span<const Influence> weights) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (vertex >= current_->rows_.size()) {
        return {Status::INVALID, vertex};
    }
    if (Detail::SameWeights(current_->rows_.Ref(vertex), weights)) {
        return {};
    }
    auto next = std::make_shared<Detail::State>(*current_);
    if (const auto result = Replace(*next, vertex, weights); !result) {
        return result;
    }
    return next->rows_.SharesStorageWith(current_->rows_) ? Result{} : Publish(next);
}

/**
 * @brief Applies an entire table with one pose evaluation, safety check and history entry.
 * @param rows One candidate row per logical vertex in mesh order.
 * @return Failure leaves the previously published table and undo branch untouched.
 */
Result Session::SetWeights(std::span<const Weights> rows) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (rows.size() != current_->rows_.size()) {
        return {Status::INVALID_WEIGHTS};
    }
    auto next = std::make_shared<Detail::State>(*current_);
    for (uint32_t v = 0; v < rows.size(); ++v) {
        if (const auto result = Replace(*next, v, rows[v]); !result) {
            return result;
        }
    }
    return next->rows_.SharesStorageWith(current_->rows_) ? Result{} : Publish(next);
}

}
