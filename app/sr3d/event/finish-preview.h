/**
 * @file finish-preview.h
 * @brief Transient shader updates scoped to the originating window.
 */
#ifndef APP_SR3D_EVENT_FINISH_PREVIEW_H
#define APP_SR3D_EVENT_FINISH_PREVIEW_H

#include "app/sr3d/model/finish.h"

namespace XOS::Sr3d::Detail {
/** @brief A preview never modifies the document or its undo stack. */
struct FinishPreview {
    int    object_;
    Finish finish_;
};

/** @brief Temporary screen fraction while the comparison divider owns capture. */
struct FinishSplit {
    int position_;
};
}
#endif
