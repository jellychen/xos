/**
 * @file v.cc
 * @brief Present a compact image strip above the shared full-width preview.
 */
#include "v.h"
#include "../action-layer/v.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "../../res/ibl.h"
#include "components/ui/view/controller/basic/image.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Give every tile equal space and prevent focus decoration from moving its image.
 * @param state Current selection and availability.
 * @param send Window action publisher.
 * @return Inspector-width preset row.
 */
Node IblPresets(const State& state, const Dispatch& send) {
    auto      row      = Row(6).Attr("padding-bottom", 8);
    const int selected = IblIndex(state.lighting_.panorama_);
    for (int i = 0; i < int(kIblNames.size()); ++i) {
        const auto image  = IblThumbnail(i);
        const bool active = i == selected;
        row.Children(Build::Column()
                         .Grow(1)
                         .Attr("flex-basis", 0)
                         .Attr("aspect-ratio", 2.f)
                         .Radius(5)
                         .Background(Tone("#171719", "#eef0f3"))
                         .Attr("clip-to-outline", true)
                         .Children(
                             Build::View("ImageView")
                                 .Width("100%")
                                 .Height("100%")
                                 .OnCreate<UI::ImageView>([image](UI::ImageView& view) {
                                     view.SetFit(UI::ImageView::Fit::COVER);
                                     view.SetImage(image);
                                 }),
                             ActionLayer(kIblNames[i], Bind(send, Command::IBL_PRESET, i))
                                 .Id("ibl-preset-" + std::to_string(i))
                                 .Radius(5)
                                 .Attr("border-width", active ? 2.f : 1.f)
                                 .Attr("border-color", active ? "#4799ff" : Tone("#28ffffff", "#20243d5a"))
                                 .Attr("hover-border-color", active ? Tone("#74b3ff", "#155eb4") : Tone("#b0ffffff", "#77909e"))
                                 .Attr("focus-ring-color", Tone("#83bbff", "#155eb4"))
                                 .Attr("focus-ring-width", 1)
                                 .Enabled(state.LightsReady() && bool(image))));
    }
    return row;
}

}
