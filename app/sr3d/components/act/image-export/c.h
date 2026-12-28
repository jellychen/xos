/**
 * @file c.h
 * @brief Handle image-export window actions.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_IMAGE_EXPORT_C_H
#define APP_SR3D_COMPONENTS_ACT_IMAGE_EXPORT_C_H

#include "m.h"
#include "../host/host.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Create one controller for each image-export presentation.
 */
class ImageExportController final : public Host {
public:

    /** @brief Bind a single still to its document event bus. */
    explicit ImageExportController(ImageExportModel model) : model_(std::move(model)) {
    }

private:

    /**
     * @brief Submit the current composition once when the export window opens.
     */
    void Attached() override;

    /**
     * @brief Bind the view to this window.
     * @param send Controller event sink.
     * @return The complete detached form.
     */
    Node Describe(const Dispatch& send) const override;
    /**
     * @brief Resolve actions without referencing another window view.
     * @param command Button intent.
     * @param value Choice index.
     */
    void Handle(Command command, int value) override;
    /**
     * @brief Window-specific data retained between view updates.
     */
    ImageExportModel model_;
};

}

#endif
