/**
 * @file c.cc
 * @brief Dispatch actions from the image-export window.
 */

#include "c.h"
#include "v.h"
#include "app/sr3d/event/render-request.h"
#include "app/sr3d/event/window.h"
#include "components/nerion/isolated.h"
#include "components/nerion/utils/write-png.h"
#include <iostream>

namespace XOS::Sr3d::Detail {

/**
 * @brief Build the current window declaration.
 * @param send Controller event sink.
 * @return The detached form.
 */
Node ImageExportController::Describe(const Dispatch& send) const {
    return BuildImageExportView(model_, send);
}

/**
 * @brief Reuse the completed path trace or capture a single raster still.
 */
void ImageExportController::Attached() {
    if (model_.ready_ && model_.image_) {
        FocusInput("filename");
        return;
    }
    try {
        if (const auto bus = model_.document_.lock(); bus && model_.tier_ != RenderTier::TRACE) {
            bus->Publish(RenderRequest{[this](
                                           const Nerion::Scene&  scene,
                                           const Nerion::Camera& camera,
                                           Nerion::PixelSize     size) {
                if (size.width_ < 1 || size.height_ < 1) {
                    return;
                }
                if (model_.full_hd_) {
                    size = {1920, 1080};
                }
                Nerion::Isolated renderer;
                renderer.UseDisplayOutput();
                auto image = renderer.RenderToImage(scene, camera, size);
                if (!image.pixels_.empty()) {
                    model_.image_  = std::make_shared<Nerion::Image>(std::move(image));
                    model_.device_ = renderer.GetDriverName();
                    model_.ready_  = true;
                }
            }});
        }
    } catch (const std::exception& error) {
        std::cerr << "Sr3D render: " << error.what() << '\n';
    }
    model_.status_ = model_.ready_ ? "@renderDone" : "@renderFailed";
    Refresh();
    if (model_.ready_) {
        FocusInput("filename");
    }
}

void ImageExportController::Handle(Command command, int) {
    if (command != Command::CONFIRM || !model_.ready_ || !model_.image_) {
        return;
    }
    model_.name_ = Read("filename");
    SaveOutput(model_.name_, "png", model_.status_, [image = model_.image_](const auto& path) {
        Nerion::Detail::WritePng(*image, path, true);
        return true;
    });
}

}
