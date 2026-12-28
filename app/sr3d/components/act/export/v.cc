/**
 * @file v.cc
 * @brief Describe the export form using shared native controls.
 */

#include "v.h"
#include "../../module/window-frame/v.h"
#include "../../module/button/v.h"
#include "../../module/layout/v.h"
#include "../../module/label/v.h"
#include "../../module/form-field/v.h"
#include "../../module/choice-cell/v.h"
#include "../../module/format-list/v.h"
#include "../../module/export-placement/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Compose the export window without accessing its owner.
 * @param model Window state borrowed during composition.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node BuildExportView(const ExportModel& model, const Dispatch& send) {
    const bool centered = model.position_ == ExportPosition::BED_CENTER;
    const bool ready    = model.status_ != "@savingFile";
    const auto scope = Translate(model.selected_ ? "@selectedRows" : "@visibleRows");
    const auto count = model.selected_ ? model.selected_count_ : model.visible_count_;
    const auto action = Translate("@export") + " · " + scope + " (" + std::to_string(count) + ")";
    return WindowFrame(
        "@export",
        "save",
        Row(24)
            .Attr("align-items", "start")
            .Children(
                Build::Column().Width(304).Gap(12).Children(
                    Label("@scope"),
                    ChoiceCell(
                        "@selectedRows",
                        std::to_string(model.selected_count_),
                        "mesh",
                        model.selected_,
                        Bind(send, Command::EXPORT_SCOPE, 1))
                        .Opacity(ready && model.selected_count_ ? 1.f : .42f)
                        .Enabled(ready && model.selected_count_ > 0),
                    ChoiceCell(
                        "@visibleRows",
                        std::to_string(model.visible_count_),
                        "box",
                        !model.selected_ && model.visible_count_ > 0,
                        Bind(send, Command::EXPORT_SCOPE, 0))
                        .Opacity(ready && model.visible_count_ ? 1.f : .42f)
                        .Enabled(ready && model.visible_count_ > 0),
                    Divider(),
                    ExportPlacement(centered, ready && model.visible_count_, send),
                    Build::Column().Gap(2).PaddingHorizontal(3).Children(
                        Label(centered ? "@exportBedMM" : "@worldMM", kCaptionSize, kMuted),
                        Label("@meshOnly", kCaptionSize, kMuted))),
                Build::Column()
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Gap(12)
                    .Children(
                        Label("@filename"),
                        FormField(
                            "filename", "@filename", model.name_, Bind(send, Command::CONFIRM))
                            .Enabled(ready),
                        Label("@format"),
                        FormatList(model.format_, send).Enabled(ready),
                        Label(
                            model.status_ == "@worldMM" ? "" : model.status_,
                            kCaptionSize,
                            kMuted))),
        Row().Children(
            Button("@cancel", Bind(send, Command::CANCEL), "action-cancel", kField),
            Primary(action, "save", Bind(send, Command::CONFIRM))
                .Id("export-confirm")
                .Enabled(model.CanSave())),
        Bind(send, Command::CANCEL));
}

}
