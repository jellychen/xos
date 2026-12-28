/**
 * @file v.cc
 * @brief Describe the activation form using shared native controls.
 */

#include "v.h"
#include "../../module/icon/v.h"
#include "../../module/window-frame/v.h"
#include "../../module/button/v.h"
#include "../../module/layout/v.h"
#include "../../module/label/v.h"
#include "../../module/form-field/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Compose the activation window without accessing its owner.
 * @param model Window state borrowed during composition.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node BuildActivationView(const ActivationModel& model, const Dispatch& send) {
    /*
     * Replace the field after success so no code remains visible.
     */
    if (model.complete_) {
        return WindowFrame(
            "@activate",
            "key-round",
            Build::Column().Gap(12).Children(
                Label("@demoSuccess", kDisplaySize), Label("@offline", kBodySize, kMuted)),
            Primary("@close", "check", Bind(send, Command::CANCEL)),
            Bind(send, Command::CANCEL));
    }
    return WindowFrame(
        "@activate",
        "key-round",
        Build::Column().Gap(14).Children(
            Icon("wordmark", 70).Height(24),
            FormField("code", "XXXX-XXXX-XXXX-XXXX", model.code_, Bind(send, Command::CONFIRM)),
            Label(
                model.invalid_ ? "@badCode" : "@offline",
                kBodySize,
                model.invalid_ ? Tone("#ffb369", "#9a4705") : kMuted)),
        Row().Children(
            Button("@example", Bind(send, Command::EXAMPLE), "copy"),
            Button("@cancel", Bind(send, Command::CANCEL), "action-cancel", kField),
            Primary("@submit", "key-round", Bind(send, Command::CONFIRM))),
        Bind(send, Command::CANCEL));
}

}
