/**
 * @file item-template.h
 * @brief Create and rebind a row through the factory registered with a layout.
 */

#ifndef XOS_UI_VIEW_MODEL_ITEM_TEMPLATE_H
#define XOS_UI_VIEW_MODEL_ITEM_TEMPLATE_H

#include "bindings.h"

namespace XOS::UI {

/**
 * @brief Create and rebind a row through the factory registered with a layout.
 */
struct Bindings::ItemTemplate {
    /**
     * @brief Factory constructing a new reusable row.
     */
    CreateItem create_;

    /**
     * @brief Callback applying the current model item to a recycled row.
     */
    BindItem bind_;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_MODEL_ITEM_TEMPLATE_H
