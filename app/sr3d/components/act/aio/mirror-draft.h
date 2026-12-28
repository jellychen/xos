/**
 * @file mirror-draft.h
 * @brief Keep a reversible mirror gesture local to one open document.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_AIO_MIRROR_DRAFT_H
#define APP_SR3D_COMPONENTS_ACT_AIO_MIRROR_DRAFT_H

#include "m.h"
#include "app/sr3d/event/mirror-frame.h"

namespace XOS::Sr3d::Detail {

/** @brief Keep the entry selection, last released cage and one applicable result. */
struct MirrorDraft {
    State                       before_;
    std::shared_ptr<const Cage> source_;
    std::optional<MirrorFrame>  ready_;
    std::stop_source            stop_;
    bool                        dragging_  = false;
    bool                        releasing_ = false;
    bool                        applying_ = false;
};

}
#endif
