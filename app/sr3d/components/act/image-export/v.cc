/**
 * @file v.cc
 * @brief Describe the image-export form using shared native controls.
 */

#include "v.h"
#include "../../module/window-frame/v.h"
#include "../../module/button/v.h"
#include "../../module/layout/v.h"
#include "../../module/label/v.h"
#include "../../module/icon/v.h"
#include "../../module/form-field/v.h"
#include "../../module/render-preview/v.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {

/**
 * @brief Compose the image-export window without accessing its owner.
 * @param model Window state borrowed during composition.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node BuildImageExportView(const ImageExportModel& model, const Dispatch& send) {
    const bool  trace   = model.tier_ == RenderTier::TRACE;
    const int   percent = model.ready_ ? 100 : model.completed_ * 100 / std::max(1, model.samples_);
    const Key   title   = trace                             ? "@trace"
                          : model.tier_ == RenderTier::HIGH ? "@renderHigh"
                                                            : "@renderNormal";
    const Key   icon    = model.status_ == "@renderDone"   ? "circle-check"
                          : model.status_ == "@renderBusy" ? "aperture"
                                                           : "info";
    std::string details = model.device_;
    if (model.image_) {
        const auto size = model.image_->size_;
        details += "  ·  " + std::to_string(size.width_) + " × " + std::to_string(size.height_);
    }
    if (trace && !details.empty()) {
        details += "  ·  " + std::to_string(model.completed_) + " / " +
                   std::to_string(model.samples_) + " spp";
    }
    return WindowFrame(
        title,
        trace ? "aperture" : "camera",
        Build::Column().Gap(12).Children(
            RenderPreview(model.image_, percent),
            Row(8).Children(
                Icon(icon, 14),
                Label(model.status_, kBodySize, model.ready_ ? kText : kAccent),
                Space(),
                Label(details, kCaptionSize, kMuted)),
            Row(12).Children(
                Label("@filename", kBodySize, kMuted),
                FormField("filename", "@filename", model.name_, Bind(send, Command::CONFIRM))
                    .Grow(1)
                    .Enabled(model.ready_),
                Label("PNG", kBodySize, kMuted))),
        Row().Children(
            Button("@cancel", Bind(send, Command::CANCEL), "action-cancel", kField),
            Primary("@export", "save", Bind(send, Command::CONFIRM)).Enabled(model.ready_)),
        Bind(send, Command::CANCEL));
}

}
