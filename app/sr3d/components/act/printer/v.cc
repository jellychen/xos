/**
 * @file v.cc
 * @brief Describe the printer form using shared native controls.
 */

#include "v.h"
#include "../../module/window-frame/v.h"
#include "../../module/button/v.h"
#include "../../module/layout/v.h"
#include "../../module/label/v.h"
#include "../../module/choice-cell/v.h"
#include "../../module/form-field/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Compose the printer window without accessing its owner.
 * @param model Window state borrowed during composition.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node BuildPrinterView(const PrinterModel& model, const Dispatch& send) {
    return WindowFrame(
        "@printer",
        "printer",
        Build::Column().Gap(10).Children(
            Label("@lan", kDialogTitleSize),
            ChoiceCell(
                "@studio",
                "FDM  ·  256 × 256 × 256 mm",
                "printer",
                true,
                Bind(send, Command::SELECT)),
            Row().Children(
                Label("@address", kBodySize, kMuted).Grow(1),
                Label("@port", kBodySize, kMuted).Width(100)),
            Row().Children(
                FormField("address", "@address", model.address_, Bind(send, Command::CONFIRM))
                    .Grow(1),
                FormField("port", "@port", model.port_, Bind(send, Command::CONFIRM)).Width(100)),
            Label(
                model.invalid_ ? "@badPort" : "@networkDemo",
                kBodySize,
                model.invalid_ ? Tone("#ffb369", "#9a4705") : kMuted)),
        Row().Children(
            Button("@cancel", Bind(send, Command::CANCEL), "action-cancel", kField),
            Primary("@connect", "link2", Bind(send, Command::CONFIRM))),
        Bind(send, Command::CANCEL));
}

}
