/**
 * @file dialog.cc
 * @brief Attaches custom dialog content and ties its lifetime to the native window.
 */

#include "dialog.h"

#include "../base/element-host.h"

#include <utility>

namespace XOS::UI {

/**
 * @brief Open and host an arbitrary owner-modal dialog.
 * @param app Application which owns the parent window.
 * @param options Window appearance, dimensions and modal owner.
 * @param content Detached XML or C++ view tree.
 * @param onClosed Optional receiver after the dialog is retired.
 * @return Native window on success or null for invalid content or an unavailable owner.
 */
std::shared_ptr<Window> Dialog::Open(
    Application&             app,
    WindowOptions            options,
    std::shared_ptr<Element> content,
    std::function<void()>    onClosed) {
    if (!options.owner_) {
        return {};
    }
    options.modal_ = true;
    const auto host =
        ElementHost::OpenWindow(app, options, std::move(content), std::move(onClosed));
    return host ? host->GetWindow() : nullptr;
}

}
