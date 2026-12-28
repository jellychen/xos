/**
 * @file weight-report.h
 * @brief Reports problem vertex selections and unused bones without changing the binding.
 */

#ifndef TS_RIG_BINDING_WEIGHT_REPORT_H
#define TS_RIG_BINDING_WEIGHT_REPORT_H

#include "weights.h"

#include <cstddef>
#include <span>

namespace XOS::TS::Rig {

/**
 * @brief Weight diagnostics. Each selection contains unique IDs in mesh order.
 */
struct WeightReport {
    /**
     * @brief Number of rows, available bones and largest positive support.
     */
    size_t vertices_       = 0;
    size_t bones_          = 0;
    size_t max_influences_ = 0;

    /**
     * @brief Vertices without a positive contribution from a valid group.
     */
    std::vector<uint32_t> unweighted_;

    /**
     * @brief Vertices with finite in-range weights whose sum differs from one by more than 1e-8.
     */
    std::vector<uint32_t> unnormalized_;

    /**
     * @brief Vertices referencing unknown bones or repeating a known bone.
     */
    std::vector<uint32_t> invalid_bones_;
    std::vector<uint32_t> duplicates_;

    /**
     * @brief Vertices containing nonfinite or out-of-range contributions.
     */
    std::vector<uint32_t> invalid_values_;

    /**
     * @brief Optional export warnings. Neither list changes binding validity.
     */
    std::vector<uint32_t> over_limit_;
    std::vector<BoneId>   unused_bones_;

    /**
     * @brief Checks a raw weight table without normalizing or changing membership.
     * @param rows One sparse row per vertex. Order within a row is immaterial.
     * @param boneCount Number of addressable bones.
     * @param limit Optional maximum positive groups per vertex, zero disables this warning.
     * @return Diagnostics for the supplied values. Empty domains are invalid.
     */
    [[nodiscard]] static WeightReport
    Inspect(std::span<const Weights> rows, size_t boneCount, size_t limit = 0);

    /**
     * @brief Tests the normalization and membership of the entire table.
     * @return True for a valid nonempty binding, even if export warnings are present.
     */
    [[nodiscard]] bool IsValid() const noexcept;
};

}

#endif
