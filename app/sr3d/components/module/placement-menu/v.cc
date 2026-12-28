/**
 * @file v.cc
 * @brief Separate rigid assembly placement from individual contacts.
 */
#include "v.h"
#include "../button/v.h"
#include "../menu-item/v.h"
#include "app/sr3d/event/place-on-bed.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Avoid duplicate ground options when a single object is selected.
 * @param state Current window selection.
 * @param send Window-local action publisher.
 * @return Content-sized menu.
 */
Node PlacementMenu(const State& state, const Dispatch& send) {
    using Policy    = PlaceOnBed::Policy;
    const auto item = [&](Key title, Key icon, Policy policy) {
        return MenuItem(
            title, icon, Bind(send, Command::ALIGN, static_cast<int>(policy)), std::nullopt);
    };
    return Build::Column().Gap(2).Children(
        item(state.Single() ? "@placeOnBed" : "@placeGroup", "place-on-bed", Policy::GROUP),
        Build::If(
            !state.Single(),
            [&] { return item("@placeIndividually", "place-individually", Policy::INDIVIDUAL); }),
        item("@centerOnBed", "center-on-bed", Policy::CENTER));
}

}
