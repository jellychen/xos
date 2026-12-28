/**
 * @file sculpt-levels.h
 * @brief Retain coarse forms and fine displacements independently of live edit previews.
 */
#ifndef APP_SR3D_MODEL_SCULPT_LEVELS_H
#define APP_SR3D_MODEL_SCULPT_LEVELS_H

#include "sculpt.h"

namespace XOS::Sr3d::Detail {

/** @brief Acyclic snapshots. The active cage is always owned by the current version. */
struct SculptLevels {
    static constexpr int kMaximum = 6;
    using Points                  = std::vector<glm::vec3>;
    std::array<std::shared_ptr<const Cage>, kMaximum + 1>   layers_{};
    std::array<std::shared_ptr<const Points>, kMaximum + 1> reference_{};
    int                                                     active_  = 0;
    int                                                     highest_ = 0;
};

/** @brief Keep inactive levels across a stroke or an attribute edit. */
[[nodiscard]] SculptResult CarrySculptLevels(const SculptResult& original, SculptResult result);

/** @brief Restore an active level, including its displacement eraser reference. */
[[nodiscard]] SculptResult DisplaySculptLevel(
    const Cage&                         cage,
    std::shared_ptr<const SculptLevels> levels);

/** @brief Switch resolution or bake the highest active level with target -1. */
[[nodiscard]] SculptResult ChangeSculptLevel(
    const std::shared_ptr<const Cage>& cage,
    const SculptResult&                original,
    int                                target,
    std::stop_token                    stop = {});
}
#endif
