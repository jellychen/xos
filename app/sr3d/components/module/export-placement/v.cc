/**
 * @file v.cc
 * @brief Present a non-destructive bed placement switch with an explicit scope hint.
 */
#include "v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep the full row interactive without competing with the two scope choices.
 * @param centered State captured for this presentation.
 * @param enabled Allow toggling when a valid export is ready.
 * @param send Local command publisher.
 * @return Detached layout with a single focus target.
 */
Node ExportPlacement(bool centered, bool enabled, const Dispatch& send) {
    return Row(10)
        .Height(58)
        .Radius(8)
        .PaddingHorizontal(12)
        .Background(Tone("#2c2c2f", "#eef0f3"))
        .Opacity(enabled ? 1.f : .45f)
        .Children(
            Icon("center-on-bed", 18),
            Build::Column()
                .Grow(1)
                .Attr("flex-basis", 0)
                .Children(Label("@centerOnBed"), Label("@exportCopy", kCaptionSize, kMuted)),
            Row(0)
                .Width(30)
                .Height(18)
                .Radius(9)
                .PaddingHorizontal(3)
                .Background(centered ? kBlue : Tone("#505054", "#c2c9d2"))
                .Attr("justify-content", centered ? "end" : "start")
                .Children(Build::Column().Width(12).Height(12).Radius(6).Background("#ffffff")),
            ActionLayer("@centerOnBed", Bind(send, Command::EXPORT_POSITION, !centered))
                .Id("export-center")
                .Enabled(enabled)
                .Attr(
                    "accessibility-label",
                    Translate("@centerOnBed") + " · " +
                        Translate(centered ? "@exportBedMM" : "@worldMM")));
}

}
