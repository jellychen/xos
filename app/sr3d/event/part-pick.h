/**
 * @file part-pick.h
 * @brief Report a single component click or completed rectangular selection.
 */
#ifndef APP_SR3D_EVENT_PART_PICK_H
#define APP_SR3D_EVENT_PART_PICK_H

#include "app/sr3d/model/topology.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Report a single component click or completed rectangular selection.
 */
struct PartPick {
    int     object_;
    int     domain_;
    PartIds ids_;
    bool    toggle_;
    /** @brief Optional edge operation at the pointer, without changing the seed selection first. */
    MeshAction action_   = MeshAction::PREVIEW;
    float      position_ = .5f;
};

}
#endif
