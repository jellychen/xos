/**
 * @file c.h
 * @brief Handle export window actions.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_EXPORT_C_H
#define APP_SR3D_COMPONENTS_ACT_EXPORT_C_H

#include "m.h"
#include "../host/host.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Create one controller for each export presentation.
 */
class ExportController final : public Host {
public:

    /** @brief Freeze one export snapshot while the parent is blocked by this form. */
    explicit ExportController(Project project, std::string title);

private:

    /** @brief Start with the primary field ready for direct typing. */
    void Attached() override {
        FocusInput("filename");
    }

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
    ExportModel model_;
};

}

#endif
