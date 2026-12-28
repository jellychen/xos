/**
 * @file weights.cc
 * @brief Reads sparse and dense weight data for incremental editor updates.
 */

#include "weights.h"

#include "rig/paint/stroke.h"
#include "base/parallel/parallel.h"

#include <algorithm>
#include <numeric>

namespace XOS::TS::Rig {

namespace Detail {

/**
 * @brief Reads an active contribution without creating a group.
 * @param row Sorted sparse influences.
 * @param bone Active bone.
 * @return Zero for an absent membership.
 */
double Weight(const Weights& row, BoneId bone) {
    const auto it = std::ranges::lower_bound(row, bone, {}, &Influence::bone_);
    return it != row.end() && it->bone_ == bone ? it->weight_ : 0;
}

/**
 * @brief Compares values as well as membership to detect zero-group edits.
 * @param a First ordered sparse row.
 * @param b Second ordered sparse row.
 * @return True if the rows are identical.
 */
bool SameWeights(std::span<const Influence> a, std::span<const Influence> b) {
    return std::ranges::equal(a, b, [](const Influence& left, const Influence& right) {
        return left.bone_ == right.bone_ && left.weight_ == right.weight_;
    });
}

}

/**
 * @brief Reads one group into caller-owned storage without changing history.
 * @param bone Selected group.
 * @param output One display value per logical vertex.
 * @return Failure for an absent group or an incompatible output length.
 */
Result Session::CopyWeights(BoneId bone, std::span<float> output) const {
    if (!current_ || bone >= current_->bones_.size() || output.size() != current_->rows_.size()) {
        return {Status::INVALID};
    }
    const auto& rows = stroke_ ? stroke_->candidate_->rows_ : current_->rows_;
    Base::ParallelFor(output.size(), 2048, [&](size_t v) {
        output[v] = static_cast<float>(Detail::Weight(rows.Ref(v), bone));
    });
    return {};
}

/**
 * @brief Skips shared COW pages, then compares actual rows only on detached pages.
 * @param previous Earlier published snapshot, or null to request a full update.
 * @return Changed vertices in mesh order. Replaced rest geometry invalidates all IDs.
 */
std::vector<uint32_t> Session::ChangedWeights(const Snapshot& previous) const {
    std::vector<uint32_t> changed;
    if (!current_) {
        return changed;
    }
    const auto& rows = stroke_ ? stroke_->candidate_->rows_ : current_->rows_;
    if (!previous || previous->rest_ != current_->rest_ || previous->rows_.size() != rows.size()) {
        changed.resize(rows.size());
        std::iota(changed.begin(), changed.end(), uint32_t{0});
        return changed;
    }
    const auto& old = previous->rows_;
    if (rows.SharesStorageWith(old)) {
        return changed;
    }

    /*
     * Both versions pin their pages throughout this synchronous read. Neighboring
     * rows in a copied page often retain their exact original values.
     */
    for (size_t page = 0; page < rows.CountOfCells(); ++page) {
        const auto* a = old.UnsafePtr(page);
        const auto* b = rows.UnsafePtr(page);
        if (a == b) {
            continue;
        }
        const size_t first = page * Detail::kRowsPerPage;
        const size_t count = std::min(Detail::kRowsPerPage, rows.size() - first);
        for (size_t i = 0; i < count; ++i) {
            if (!Detail::SameWeights(a[i], b[i])) {
                changed.push_back(static_cast<uint32_t>(first + i));
            }
        }
    }
    return changed;
}

/**
 * @brief Reads the current weight lock used by all editing paths.
 * @param bone Group to query.
 * @return True only for an existing locked group.
 */
bool Session::IsLocked(BoneId bone) const noexcept {
    return current_ && bone < current_->locked_.size() && current_->locked_[bone];
}

}
