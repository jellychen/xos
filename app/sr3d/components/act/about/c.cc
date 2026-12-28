/**
 * @file c.cc
 * @brief Dispatch actions from the about window.
 */

#include "c.h"
#include "v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Build the current window declaration.
 * @param send Controller event sink.
 * @return The detached form.
 */
Node AboutController::Describe(const Dispatch& send) const {
    return BuildAboutView(model_, send);
}

/**
 * @brief Apply an action from this form.
 * @param command Button intent.
 * @param value Choice index.
 */
void AboutController::Handle(Command command, int value) {
    Close(command);
}

}
