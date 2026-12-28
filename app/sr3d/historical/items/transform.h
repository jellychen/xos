/**
 * @file transform.h
 * @brief Exact reversible local transforms for a single or grouped gesture.
 */

#ifndef APP_SR3D_HISTORICAL_ITEMS_TRANSFORM_H
#define APP_SR3D_HISTORICAL_ITEMS_TRANSFORM_H

#include "app/sr3d/model/motion.h"
#include <array>
#include <optional>
#include <vector>

namespace XOS::Sr3d::Detail {

/**
 * @brief Scene index and authored affine components, including any baked child shear.
 */
struct SavedTransform {
    int                                  index_;
    std::array<float, 3>                 position_;
    std::array<float, 3>                 rotation_;
    std::array<float, 3>                 scale_;
    std::array<float, 16>                residual_;
    std::optional<std::array<float, 16>> child_;
    bool                                 operator==(const SavedTransform&) const = default;
};

/**
 * @brief All members of a multi-object edit share one undo boundary.
 */
struct TransformItem {
    std::vector<SavedTransform> before_;
    std::vector<SavedTransform> after_;

    struct KeyChange {
        int                                 index_;
        std::shared_ptr<const MotionKeys>   before_, after_;
        std::shared_ptr<const MotionCurves> prior_curves_, next_curves_;
    };

    std::vector<KeyChange> keys_;
};

/**
 * @brief Synchronously restore a committed transform through the document bus.
 */
struct RestoreTransforms {
    std::vector<SavedTransform> values_;
};

}

#endif
