/**
 * @file c.cc
 * @brief Dispatch actions from the send window.
 */

#include "c.h"
#include "v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Build the current window declaration.
 * @param send Controller event sink.
 * @return The detached form.
 */
Node SendController::Describe(const Dispatch& send) const {
    return BuildSendView(model_, send);
}

/**
 * @brief Apply an action from this form.
 * @param command Button intent.
 * @param value Choice index.
 */
void SendController::Handle(Command command, int value) {
    if (command == Command::PRINTER) {
        Close(command);
        return;
    }
    if (command == Command::REMOVE) {
        model_.attached_ = !model_.attached_;
    } else if (model_.attached_) {
        model_.complete_ = true;
    }
    Refresh();
}

}
