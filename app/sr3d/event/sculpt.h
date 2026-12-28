/**
 * @file sculpt.h
 * @brief Transfer captured pointer samples without borrowing UI or camera objects.
 */
#ifndef APP_SR3D_EVENT_SCULPT_H
#define APP_SR3D_EVENT_SCULPT_H

#include "app/sr3d/model/sculpt.h"
#include "app/sr3d/model/mask-region.h"

namespace XOS::Sr3d::Detail {
/** @brief Synchronously ask the document for a read-only pick index matching this exact surface. */
struct ReadSculptProbe {
    std::shared_ptr<const Cage>      cage_;
    SculptResult                     version_;
    std::function<void(SculptProbe)> reply_;
};

/** @brief In-place brush feedback during pointer capture. No geometry or settings are edited. */
struct BrushFeedback {
    int  brush_           = 0;
    bool pressure_radius_ = false;
    bool invert_          = false;
    bool cancel_          = false;
    int  falloff_         = 55;
};

/** @brief Preview a swatch, or restore the document choice with -1. */
struct MatcapPreview {
    int index_;
};

struct SculptInput {
    enum class Phase {
        BEGIN,
        MOVE,
        END,
        CANCEL,
        REMESH
    };
    Phase     phase_;
    SculptRay ray_{};
    bool      smooth_ = false;
    bool      invert_ = false;
    /** @brief Logical coordinates distinguish a background tap from a drag. */
    glm::vec2                            screen_{};
    bool                                 projected_ = false;
    std::shared_ptr<const ProjectedMask> region_{};
};

/**
 * @brief The prepared tiles can be uploaded before the first stamp. Weak handles
 * do not retain an abandoned document or duplicate its undo history.
 */
struct SculptPrepared {
    std::weak_ptr<const MeshVersion> original_;
    std::weak_ptr<const MeshVersion> baseline_;
};

/** @brief Discard late previews when the worker is superseded. */
struct SculptFrame {
    std::uint64_t ticket_;
    SculptResult  version_;
    bool          final_;
    bool          failed_;
};
}
#endif
