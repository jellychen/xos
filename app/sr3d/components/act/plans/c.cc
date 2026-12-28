/**
 * @file c.cc
 * @brief Dispatch actions from the plans window.
 */

#include "c.h"
#include "v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Build the current window declaration.
 * @param send Controller event sink.
 * @return The detached form.
 */
Node PlansController::Describe(const Dispatch& send) const {
    return BuildPlansView(model_, send);
}

/**
 * @brief Apply an action from this form.
 * @param command Button intent.
 * @param value Choice index.
 */
void PlansController::Handle(Command command, int value) {
    Close(command);
}

}
