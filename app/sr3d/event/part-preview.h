/**
 * @file part-preview.h
 * @brief Present a temporary surface without changing document history.
 */
#ifndef APP_SR3D_EVENT_PART_PREVIEW_H
#define APP_SR3D_EVENT_PART_PREVIEW_H

#include "app/sr3d/model/topology.h"

namespace XOS::Sr3d::Detail {

/** @brief A missing preview restores the document's original version. */
struct PartPreview {
    std::shared_ptr<const MeshVersion> version_;
    /** @brief Highlight mapped rails and reset the released control at the new pivot. */
    std::shared_ptr<const PartIds> selection_;
    float                          width_ = 0;
};

}
#endif
