/**
 * @file weight-report.cc
 * @brief Audits sparse influences in linear time without normalizing the input.
 */

#include "weight-report.h"

#include "rig/paint/stroke.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Rig {

namespace {

/**
 * @brief Uses the vertex index as a visit stamp, avoiding a set allocation for each row.
 * @param rows Read-only rows from an import, snapshot or brush candidate.
 * @param boneCount Total valid groups.
 * @param limit Positive influence limit or zero for unrestricted support.
 * @return Unique problem selections and group usage.
 */
WeightReport Scan(const auto& rows, size_t boneCount, size_t limit) {
    WeightReport report;
    report.vertices_ = rows.size();
    report.bones_    = boneCount;
    if (rows.empty() || rows.size() > UINT32_MAX || boneCount == 0 || boneCount >= kNoBone) {
        return report;
    }

    /*
     * Track duplicate membership independently of positive support. An explicitly
     * stored zero still names a group but never uses a skinning slot.
     */
    std::vector<uint32_t> seen(boneCount, UINT32_MAX);
    std::vector<uint32_t> positive(boneCount, UINT32_MAX);
    for (uint32_t v = 0; v < rows.size(); ++v) {
        double total   = 0;
        size_t support = 0;
        bool   unknown = false, invalid = false, duplicate = false;
        for (const auto& entry : rows[v]) {
            const auto id    = entry.bone_;
            const bool valid = entry.weight_ >= 0 && entry.weight_ <= 1;
            if (valid) {
                total += entry.weight_;
            } else {
                invalid = true;
            }
            if (id >= boneCount) {
                unknown = true;
                continue;
            }
            if (seen[id] == v) {
                duplicate = true;
            }
            seen[id] = v;
            if (valid && entry.weight_ > 0 && positive[id] != v) {
                positive[id] = v;
                ++support;
            }
        }

        /*
         * Categories may overlap. Keep the original vertex IDs so the editor
         * can select the affected points without rebuilding a topology map.
         */
        if (unknown) {
            report.invalid_bones_.push_back(v);
        }
        if (invalid) {
            report.invalid_values_.push_back(v);
        }
        if (duplicate) {
            report.duplicates_.push_back(v);
        }
        if (support == 0) {
            report.unweighted_.push_back(v);
        }
        if (!invalid && std::abs(total - 1) > 1e-8) {
            report.unnormalized_.push_back(v);
        }
        if (limit && support > limit) {
            report.over_limit_.push_back(v);
        }
        report.max_influences_ = std::max(report.max_influences_, support);
    }
    for (BoneId bone = 0; bone < boneCount; ++bone) {
        if (positive[bone] == UINT32_MAX) {
            report.unused_bones_.push_back(bone);
        }
    }
    return report;
}

}

/**
 * @brief Examines a raw weight table without changing input order or values.
 * @param rows Imported memberships per vertex.
 * @param boneCount Size of the associated armature.
 * @param limit Positive influence budget or zero.
 * @return Diagnostic selections using original row IDs.
 */
WeightReport WeightReport::Inspect(std::span<const Weights> rows, size_t boneCount, size_t limit) {
    return Scan(rows, boneCount, limit);
}

/**
 * @brief Queries binding errors independently of optional export restrictions.
 * @return True when all rows are supported, normalized and well formed.
 */
bool WeightReport::IsValid() const noexcept {
    return vertices_ > 0 && vertices_ <= UINT32_MAX && bones_ > 0 && bones_ < kNoBone &&
           unweighted_.empty() && unnormalized_.empty() && duplicates_.empty() &&
           invalid_values_.empty() && invalid_bones_.empty();
}

/**
 * @brief Checks exactly the weight table visible through GetWeights.
 * @param limit Positive influence budget per vertex, or zero to skip it.
 * @return Problem selections without committing a stroke or copying the mesh.
 */
WeightReport Session::InspectWeights(size_t limit) const {
    if (!current_) {
        return {};
    }
    const auto& rows = stroke_ ? stroke_->candidate_->rows_ : current_->rows_;
    return Scan(rows, current_->bones_.size(), limit);
}

}
