/**
 * @file c.cc
 * @brief Dispatch actions from the activation window.
 */

#include "c.h"
#include "v.h"
#include "../host/form-token.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Build the current window declaration.
 * @param send Controller event sink.
 * @return The detached form.
 */
Node ActivationController::Describe(const Dispatch& send) const {
    return BuildActivationView(model_, send);
}

/**
 * @brief Apply an action from this form.
 * @param command Button intent.
 * @param value Choice index.
 */
void ActivationController::Handle(Command command, int value) {
    /*
     * Only a public example can complete this offline interaction.
     */
    constexpr auto kDemo = "DEMO-SR3D-TEST-ONLY";
    model_.code_         = command == Command::EXAMPLE ? kDemo : FormToken(Read("code"));
    model_.complete_     = command == Command::CONFIRM && model_.code_ == kDemo;
    model_.invalid_      = command == Command::CONFIRM && !model_.complete_;
    if (model_.complete_) {
        model_.code_.clear();
    }
    Refresh();
    if (!model_.complete_) {
        FocusInput("code");
    }
}

}
