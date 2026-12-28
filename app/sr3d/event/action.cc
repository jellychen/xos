/**
 * @file action.cc
 * @brief Encode each command and its argument as a single immutable UI event.
 */

#include "action.h"
#include "components/val/value.h"

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief A local event type prevents unrelated Val payloads reaching a controller.
 */
struct ActionRequested {
    /**
     * @brief Command identifier and signed option index or numeric delta.
     */
    Val::Value data_;

    /**
     * @brief Distinguish commands while treating changes to the argument as the same topic.
     * @return The command encoded by ActionPublisher.
     */
    [[nodiscard]] Command EventKind() const {
        return static_cast<Command>(data_["command"]->As<int>().value());
    }
};

}

/**
 * @brief Capture only a weak reference to the originating window channel.
 * @param events Owner of UI listeners.
 * @return Publisher safe to discard with the control.
 */
Dispatch ActionPublisher(const std::shared_ptr<WindowEvents>& events) {
    return [weak = std::weak_ptr<WindowEvents>(events)](Command command, int value) {
        if (const auto sender = weak.lock()) {
            auto data = Val::Value::Object({
                {"command", static_cast<int>(command)},
                {  "value",                     value}
            });
            data.SetReadOnly();
            sender->Publish(ActionRequested{std::move(data)});
        }
    };
}

/**
 * @brief Decode only the action envelope produced in this translation unit.
 * @param events Owner of the command registration.
 * @param handler Window controller action sink.
 * @return Lifetime token for this listener.
 */
Subscriber::Subscription ListenActions(WindowEvents& events, Dispatch handler) {
    return events.Subscribe<ActionRequested>(
        [handle = std::move(handler)](const ActionRequested& action) {
            handle(action.EventKind(), action.data_["value"]->As<int>().value());
        });
}

}
