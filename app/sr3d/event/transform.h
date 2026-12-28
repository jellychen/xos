/**
 * @file transform.h
 * @brief Per-document values and commands for the transform inspector.
 */

#ifndef APP_SR3D_EVENT_TRANSFORM_H
#define APP_SR3D_EVENT_TRANSFORM_H

#include <array>
#include <cstdint>

namespace XOS::Sr3d::Detail {

/**
 * @brief Snapshot of a model root after a selection, live edit or rollback.
 */
struct TransformSnapshot {
    /**
     * @brief Clear the inspector when the user clicks the background.
     */
    bool selected_ = false;
    /**
     * @brief World-space pivot, XYZ Euler angles in degrees and local axis scales.
     */
    std::array<float, 3> position_{};
    std::array<float, 3> rotation_{};
    std::array<float, 3> scale_{};
    /**
     * @brief Physical extents along the object's local axes, after scaling.
     */
    std::array<float, 3> size_{};

    /**
     * @brief Locked selections remain readable but cannot start an edit.
     */
    bool locked_ = false;

    /** @brief Changed channels on actual roots, including poses hidden by the world pivot. */
    std::array<bool, 3> resettable_{};

    /**
     * @brief Exclude unchanged samples and empty commits.
     * @param other Snapshot to compare.
     * @return True when all selected values match.
     */
    bool operator==(const TransformSnapshot& other) const = default;
};

/**
 * @brief Subscribe on the document channel for actual Transformer edits only.
 * @details The original snapshot stays fixed throughout a drag. Persist COMMIT only.
 * Selection, hover, menu and camera changes do not constitute edits.
 */
struct TransformChanged {
    /**
     * @brief Transaction stage independent of the renderer handle implementation.
     */
    enum class Phase {
        /**
         * @brief A live, reversible value while dragging.
         */
        PREVIEW,
        /**
         * @brief One final value for an edit released with changes.
         */
        COMMIT,
        /**
         * @brief Discard a preview after interruption or return to the original pose.
         */
        CANCEL
    };

    /**
     * @brief Process-local scene root identifier, stable for this element's lifetime.
     */
    std::uint64_t element_id_;
    /**
     * @brief Whether the receiver should preview, commit or roll back.
     */
    Phase phase_;
    /**
     * @brief Original values on pointer down and current values at delivery.
     */
    TransformSnapshot before_;
    TransformSnapshot after_;
};

/**
 * @brief Reset one authored channel or the entire selection in one undoable edit.
 */
struct TransformReset {
    /** @brief Size is derived from scale and has no independent reset. */
    enum class Target {
        POSITION,
        ROTATION,
        SCALE,
        ALL
    };

    Target target_;
};

/**
 * @brief One inspector coordinate in display units, never a reference to a scene object.
 */
struct TransformEdit {
    /**
     * @brief Row order shared by the inspector and the renderer.
     */
    enum class Property {
        POSITION,
        ROTATION,
        SCALE,
        SIZE
    };
    /**
     * @brief Axis is zero-based XYZ. Only preview packets carry a new numeric value.
     */
    Property                property_;
    int                     axis_;
    TransformChanged::Phase phase_;
    float                   value_ = 0;
};

}

#endif
