/**
 * @file m.h
 * @brief Store local state for the image-export window.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_IMAGE_EXPORT_M_H
#define APP_SR3D_COMPONENTS_ACT_IMAGE_EXPORT_M_H

#include "app/sr3d/model/render-tier.h"
#include "components/nerion/core/image.h"
#include <memory>
#include <string>

namespace XOS::Sr3d::Detail {

class WindowEvents;

/** @brief An independent snapshot retained only while this window is open. */
struct ImageExportModel {
    std::weak_ptr<WindowEvents>          document_;
    RenderTier                           tier_    = RenderTier::NORMAL;
    int                                  samples_ = 64;
    bool                                 full_hd_ = false;
    std::shared_ptr<const Nerion::Image> image_;
    std::string                          device_;
    int                                  completed_ = 0;
    bool                                 ready_     = false;
    /**
     * @brief Base name in the editable field.
     */
    std::string name_ = "Sr3D";
    /**
     * @brief Localized export result.
     */
    std::string status_ = "@renderBusy";
};

}

#endif
