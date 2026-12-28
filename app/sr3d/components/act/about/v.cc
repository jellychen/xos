/**
 * @file v.cc
 * @brief Describe the about form using shared native controls.
 */

#include "v.h"
#include "../../module/window-frame/v.h"
#include "../../module/button/v.h"
#include "../../module/layout/v.h"
#include "../../module/label/v.h"
#include "../../module/icon/v.h"
#include "../../module/property-cell/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Compose the about window without accessing its owner.
 * @param model Window state borrowed during composition.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node BuildAboutView(const AboutModel& model, const Dispatch& send) {
    return WindowFrame(
        "@about",
        "info",
        Build::Column().Gap(12).Children(
            Icon("wordmark", 75).Height(27),
            Label("@product", kHeadingSize),
            Divider(),
            PropertyCell("@version", Label(model.version_)),
            PropertyCell("@license", Label("@demo", kBodySize, kMuted)),
            Label("Stanford Computer Graphics Laboratory · Lucide", kCaptionSize, kMuted)),
        Row().Children(
            Button("@activate", Bind(send, Command::ACTIVATE), "key-round"),
            Primary("@close", "check", Bind(send, Command::CANCEL))),
        Bind(send, Command::CANCEL));
}

}
