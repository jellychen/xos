/**
 * @file dialog.cc
 * @brief Attaches custom dialog content and ties its lifetime to the native window.
 */

#include "dialog.h"

#include "../../platform/application.h"
#include "../base/element-host.h"
#include "../../../../common/functional/scope-exit.h"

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
    Application& app,
    WindowOptions options,
    std::shared_ptr<Element> content,
    std::function<void()> onClosed) {
    if (!options.owner_ || !ElementHost::IsDetachedRoot(content.get())) {
        return {};
    }
    options.modal_ = true;
    auto window = app.OpenWindow(options);
    if (!window) {
        return {};
    }
    XOS::Common::ScopeExit closeOnFailure([&]() noexcept { window->Close(); });
    auto host = ElementHost::Attach(window, std::move(content));
    if (!host) {
        return {};
    }
    window->dialog_completion_ = [host = std::move(host), receiver = std::move(onClosed)]() mutable {
        host.reset();
        if (receiver) {
            receiver();
        }
    };
    closeOnFailure.Release();
    return window;
}

}
