/**
 * @file v.cc
 * @brief Pin one image for the native view and keep progress outside its composition.
 */
#include "v.h"
#include "components/ui/view/controller/basic/image.h"
#include "../base/frame.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
Node RenderPreview(const std::shared_ptr<const Nerion::Image>& frame, int percent) {
    return Build::Column()
        .Radius(8)
        .Attr("clip-to-outline", true)
        .Background(Tone("#141416", "#dce0e4"))
        .Children(
            Build::View("ImageView")
                .Height(382)
                .Width("100%")
                .OnCreate<UI::ImageView>([frame](UI::ImageView& view) {
                    view.SetFit(UI::ImageView::Fit::CONTAIN);
                    view.SetImage(DisplayFrame(frame));
                }),
            Build::Row()
                .Height(3)
                .Background(percent >= 100 ? Tone("#141416", "#dce0e4") : kField)
                .Children(Build::Column().Background(kBlue).Height(3).Width(
                    std::to_string(percent >= 100 ? 0 : std::max(percent, 0)) + "%")));
}
}
