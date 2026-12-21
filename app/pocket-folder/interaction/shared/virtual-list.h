/**
 * @file virtual-list.h
 * @brief Builds a recycled, fixed-height list with bounded view allocation.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_SHARED_VIRTUAL_LIST_H
#define APP_POCKET_FOLDER_INTERACTION_SHARED_VIRTUAL_LIST_H

#include "view.h"
#include <components/ui/view/controller/container/list-view.h>

namespace XOS::PocketFolder {

/**
 * @brief Bind visible rows only, including after a jump to a distant item.
 * @param parent Flexible parent.
 * @param count Logical item count.
 * @param height Uniform row height in pixels.
 * @param motion User preference for smooth scrolling.
 * @param create Factory for the small recycled row pool.
 * @param bind Rebind every mutable property when the index changes.
 * @return Attached virtual list.
 */
[[nodiscard]] inline std::shared_ptr<UI::ListView> VirtualList(
    Group&                  parent,
    std::size_t             count,
    float                   height,
    bool                    motion,
    UI::ListView::CreateRow create,
    UI::ListView::BindRow   bind) {
    auto list = std::make_shared<UI::ListView>();
    Grow(*list);
    ScrollStyle(*list);
    list->SetSmoothScrolling(motion);
    if (!list->SetRowHeight(height) || !list->SetItems(count, std::move(create), std::move(bind))) {
        Line(parent, Text("error"), 14, kRisk);
        return {};
    }
    parent.AddChild(list);
    return list;
}

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_SHARED_VIRTUAL_LIST_H
