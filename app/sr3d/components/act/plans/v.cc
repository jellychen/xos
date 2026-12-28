/**
 * @file v.cc
 * @brief Describe the plans form using shared native controls.
 */

#include "v.h"
#include "../../module/window-frame/v.h"
#include "../../module/button/v.h"
#include "../../module/layout/v.h"
#include "../../module/label/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Compose the plans window without accessing its owner.
 * @param model Window state borrowed during composition.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node BuildPlansView(const PlansModel& model, const Dispatch& send) {
    return WindowFrame(
        "@plans",
        "diamond",
        Build::Column().Gap(9).Children(
            Label("@freePlan", kDisplaySize),
            Label("@freeItems", kBodySize, kMuted),
            Label("3MF   /   STL   /   OBJ   ·   1080p", kBodySize, kAccent),
            Divider(),
            Label(model.edition_, kDisplaySize),
            Label("@paidItems", kBodySize, kMuted),
            Label("@proposal", kBodySize, kAccent)),
        Row().Children(
            Button("@continue", Bind(send, Command::CANCEL), "arrow-right"),
            Primary("@activate", "key-round", Bind(send, Command::ACTIVATE))),
        Bind(send, Command::CANCEL));
}

}
