/**
 * @file v.cc
 * @brief Explain how each imported source affects the active document.
 */
#include "v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Keep the shortcut and the localized description on independent baselines.
 * @param id Stable identifier for this action.
 * @param title Source type.
 * @param hint Destination of the selected content.
 * @param icon Source glyph.
 * @param shortcut Registered platform accelerator, when available.
 * @param action Window-local command.
 * @return Intrinsically sized menu item.
 */
Node Source(Key id, Key title, Key hint, Key icon, Key shortcut, const Click& action) {
    return Row(10)
        .Id(std::string(id))
        .Height(45)
        .Radius(6)
        .PaddingHorizontal(10)
        .Attr("hover-background", kRowHover)
        .Transition()
        .Children(
            Icon(icon, 17),
            Build::Column().Grow(1).Children(
                Row(14).Height(18).Children(
                    Label(title, kBodySize).Height(18),
                    Space(),
                    Label(shortcut, kCaptionSize, Tone("#c8cbd1", "#3e4754"), "right").Height(18)),
                Label(hint, kCaptionSize, Tone("#c8cbd1", "#3e4754")).Height(16)),
            ActionLayer(title, action)
                .Attr("accessibility-label", Translate(title) + " · " + Translate(hint))
                .Attr("hover-background", "transparent")
                .Attr("focus-background", Tone("#552973d6", "#241964c6"))
                .Attr("focus-ring-color", Tone("#b5d8ff", "#1964c6")));
}
}

/**
 * @brief Distinguish additions to the scene from opening a separate document.
 * @param send Window-local command publisher.
 * @return Source choices in model, reference and project order.
 */
Node ImportMenu(const Dispatch& send) {
#ifdef __APPLE__
    constexpr Key mesh = "⌘O", project = "⇧⌘O";
#else
    constexpr Key mesh = "Ctrl+O", project = "Ctrl+Shift+O";
#endif
    return Build::Column().Gap(2).Children(
        Source(
            "import-mesh",
            "@importMesh",
            "@meshDestination",
            "cube",
            mesh,
            Bind(send, Command::IMPORT_MODEL)),
        Source(
            "import-image",
            "@importImage",
            "@imageDestination",
            "pbr-image",
            "",
            Bind(send, Command::IMPORT_IMAGE)),
        Source(
            "import-project",
            "@importProject",
            "@projectDestination",
            "file-box",
            project,
            Bind(send, Command::PROJECT_OPEN)));
}

}
