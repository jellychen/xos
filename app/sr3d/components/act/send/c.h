/**
 * @file c.h
 * @brief Handle send window actions.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_SEND_C_H
#define APP_SR3D_COMPONENTS_ACT_SEND_C_H

#include "m.h"
#include "../host/host.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Create one controller for each send presentation.
 */
class SendController final : public Host {
private:

    /**
     * @brief Bind the view to this window.
     * @param send Controller event sink.
     * @return The complete detached form.
     */
    Node Describe(const Dispatch& send) const override;
    /**
     * @brief Resolve actions without referencing another window view.
     * @param command Button intent.
     * @param value Choice index.
     */
    void Handle(Command command, int value) override;
    /**
     * @brief Window-specific data retained between view updates.
     */
    SendModel model_;
};

}

#endif
