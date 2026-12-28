/**
 * @file c.cc
 * @brief Dispatch actions from the printer window.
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
Node PrinterController::Describe(const Dispatch& send) const {
    return BuildPrinterView(model_, send);
}

/**
 * @brief Apply an action from this form.
 * @param command Button intent.
 * @param value Choice index.
 */
void PrinterController::Handle(Command command, int value) {
    /*
     * The example collects no credentials and never opens a network connection.
     */
    if (command != Command::CONFIRM) {
        return;
    }
    model_.address_ = FormToken(Read("address"));
    model_.port_    = FormToken(Read("port"));
    const bool address = model_.HasAddress();
    if (!address || !model_.HasPort()) {
        model_.invalid_ = true;
        Refresh();
        FocusInput(address ? "port" : "address");
        return;
    }
    Close(Command::SEND);
}

}
