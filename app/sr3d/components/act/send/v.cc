/**
 * @file v.cc
 * @brief Describe the send form using shared native controls.
 */

#include "v.h"
#include "../../module/window-frame/v.h"
#include "../../module/button/v.h"
#include "../../module/layout/v.h"
#include "../../module/label/v.h"
#include "../../module/choice-cell/v.h"
#include "../../module/property-cell/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Compose the send window without accessing its owner.
 * @param model Window state borrowed during composition.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node BuildSendView(const SendModel& model, const Dispatch& send) {
    if (model.complete_) {
        return WindowFrame(
            "@send",
            "send",
            Build::Column().Gap(18).Children(
                Label("@sent", kDisplaySize), Label("@networkDemo", kBodySize, kMuted)),
            Primary("@close", "check", Bind(send, Command::CANCEL)),
            Bind(send, Command::CANCEL));
    }
    return WindowFrame(
        "@send",
        "send",
        Build::Column().Gap(8).Children(
            Label("@studio", kDialogTitleSize),
            ChoiceCell(
                model.attached_ ? "Cloud Dragon.gcode" : "@example",
                model.attached_ ? "@remove" : "@gcode",
                "file-box",
                model.attached_,
                Bind(send, Command::REMOVE)),
            PropertyCell("@nozzle", Label("0.4 mm")),
            PropertyCell("@material", Label("PLA  ·  0.20 mm")),
            PropertyCell("@duration", Label("3 h 25 min")),
            Label("@networkDemo", kBodySize, kMuted)),
        Row().Children(
            Button("@printer", Bind(send, Command::PRINTER), "printer"),
            Primary("@send", "send", Bind(send, Command::CONFIRM)).Enabled(model.attached_)),
        Bind(send, Command::CANCEL));
}

}
