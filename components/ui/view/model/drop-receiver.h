/**
 * @file drop-receiver.h
 * @brief Retain registered drag callbacks without extending the target view lifetime.
 */

#ifndef XOS_UI_VIEW_MODEL_DROP_RECEIVER_H
#define XOS_UI_VIEW_MODEL_DROP_RECEIVER_H

#include "drag-drop.h"

namespace XOS::UI {

/**
 * @brief Retain registered drag callbacks without extending the target view lifetime.
 */
struct DragDrop::Receiver {
    /**
     * @brief Weak reference to the view so the drop receiver does not extend its lifetime.
     */
    std::weak_ptr<Element> view_;

    /**
     * @brief Callbacks used by the drop receiver.
     */
    Target callbacks_;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_MODEL_DROP_RECEIVER_H
