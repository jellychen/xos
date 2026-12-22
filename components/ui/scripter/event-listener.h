/**
 * @file event-listener.h
 * @brief Pairs a script callback with an owning native subscription.
 */

#ifndef COMPONENTS_UI_SCRIPTER_EVENT_LISTENER_H
#define COMPONENTS_UI_SCRIPTER_EVENT_LISTENER_H

#include "session.h"
#include "../view/base/element.h"

namespace XOS::UI::Scripter::Detail {
using Callback = Interpreter::Object;

/**
 * @brief Owns a callback and its corresponding RAII subscription.
 */
struct EventListener {
    /**
     * @brief Weak event source used to validate unsubscribe requests.
     */
    std::weak_ptr<Element> owner_;

    /**
     * @brief Strong script handle retained while subscribed.
     */
    Callback callback_;

    /**
     * @brief Native listener removed before releasing the script callback.
     */
    Element::Subscription subscription_;
};

}

#endif
