/**
 * @file bind-alerts.cc
 * @brief Connects script alerts to native modal completion without retaining the engine.
 */

#include "context.h"

#if !defined(XOS_UI_DISABLE_VIEW_ALERT)
#include "../view/x/alert.h"
#include "../backend/window.h"

#include <utility>

namespace XOS::UI::Scripter::Detail {
namespace {

/**
 * @brief Resolve short and full alert calls into one typed native configuration.
 * @param args Borrowed alert arguments.
 * @return Options owning all display text.
 * @throws std::invalid_argument On a malformed alert.
 */
AlertOptions ReadAlert(const Arguments& args) {
    if (!args.Size() || args.Size() > 2) {
        throw std::invalid_argument("UI.Alert expects text or options and an optional callback");
    }
    AlertOptions options;
    if (args.IsString(0)) {
        options.title_ = args.Get<std::string>(0);
    } else {
        auto       value = args.Get<Interpreter::Object>(0);
        const auto text  = [&](std::string_view key) {
            return value.Get<std::optional<std::string>>(key).value_or("");
        };
        options.title_       = text("title");
        options.message_     = text("message");
        options.primary_     = text("primary");
        options.cancel_      = text("cancel");
        options.alternative_ = text("alternative");
        options.dark_        = value.Get<std::optional<bool>>("dark");
        const auto kind      = text("kind");
        if (kind == "danger") {
            options.kind_ = AlertKind::DANGER;
        } else if (kind == "warning") {
            options.kind_ = AlertKind::WARNING;
        } else if (kind == "success") {
            options.kind_ = AlertKind::SUCCESS;
        } else if (!kind.empty() && kind != "info") {
            throw std::invalid_argument("Unknown alert kind");
        }
    }
    if (options.title_.empty()) {
        throw std::invalid_argument("Expected an alert title");
    }
    return options;
}

/**
 * @brief Complete after owner input has been restored. Permit a follow-up alert immediately.
 * @param context Weak session registry.
 * @param result Decision delivered by the native dialog.
 */
void Complete(const WeakContext& context, Alert::Result result) noexcept {
    auto owner = context.lock();
    if (!owner || !owner->active_) {
        return;
    }
    owner->alert_.reset();
    auto callback = std::exchange(owner->alert_callback_, std::nullopt);
    if (!callback || !owner->host_ || !owner->host_->GetWindow() ||
        owner->host_->GetWindow()->IsClosed()) {
        return;
    }
    try {
        const std::string choice = result == Alert::Result::PRIMARY       ? "primary"
                                   : result == Alert::Result::ALTERNATIVE ? "alternative"
                                                                          : "cancel";
        callback->Call<void>(choice);
    } catch (const std::exception& error) {
        try {
            if (owner->report_) {
                owner->report_(error.what());
            }
        } catch (...) {
            /*
             * Never propagate a reporting failure through native window retirement.
             */
        }
    }
}
}

/**
 * @brief Use the session window as the modal owner and keep the original document mounted.
 * @param api UI namespace under construction.
 * @param context Weak registry shared by modal callbacks.
 */
void BindAlerts(Interpreter::Object& api, WeakContext context) {
    api.Bind("Alert", [context](const Arguments& args) {
        auto owner    = Lock(context);
        auto options  = ReadAlert(args);
        auto callback = args.Get<std::optional<Callback>>(1);
        if (callback && !callback->IsCallable()) {
            throw std::invalid_argument("Expected a callable alert completion");
        }
        auto parent = owner->host_ ? owner->host_->GetWindow() : nullptr;
        if (!parent || !owner->app_ || parent->IsClosed()) {
            throw std::invalid_argument("Open a UI window before showing an alert");
        }
        if (!owner->alert_.expired() || parent->IsInputBlocked()) {
            return false;
        }
        auto dialog = Alert::Show(*owner->app_, parent, options, [context](Alert::Result result) {
            Complete(context, result);
        });
        if (!dialog) {
            return false;
        }
        owner->alert_          = dialog;
        owner->alert_callback_ = std::move(callback);
        return true;
    });
    api.Bind("DismissAlert", [context] {
        auto dialog = Lock(context)->alert_.lock();
        return dialog && !dialog->IsClosed() && dialog->RequestClose();
    });
}
}
#endif
