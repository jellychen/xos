/**
 * @file alert.cc
 * @brief Builds themed modal alerts with native focus, keyboard and owner semantics.
 */

#include "alert.h"
#include "dialog.h"
#include "dialog-panel.h"
#include "../../backend/application.h"
#include "../../builder/layout-builder.h"
#include "../../intl/localization-manager.h"
#include "../controller/basic/svg.h"

#include "common/functional/scope-exit.h"

#include <utility>

namespace XOS::UI {
namespace {

/*
 * Fixed gutters keep the symbol and decisions in place while the user scrolls long copy.
 */
constexpr auto kAlertLayout = R"xml(
<Flex background="@color/stage" window-drag="true">
  <Flex flex-direction="row" flex-grow="1" flex-basis="0" min-height="0"
        padding-horizontal="19" padding-vertical="18" gap="13">
    <SvgView id="symbol" width="36" height="36" flex-shrink="0"/>
    <ScrollView flex-basis="0" flex-grow="1" min-width="0" scrollbar-track-color="transparent"
                scrollbar-thumb-color="@color/scroll-thumb">
      <Flex id="copy" gap="5" flex-shrink="0" padding-right="10">
        <Label id="title" font-size="16" font-weight="600" wrap="true"/>
        <Label id="message" font-size="13" text-color="@color/muted" wrap="true"/>
      </Flex>
    </ScrollView>
  </Flex>
  <Element height="1" background="@color/rule"/>
  <Flex background="@color/chrome" padding-horizontal="16" padding-vertical="10">
    <Flex id="actions" flex-direction="row" align-items="center" flex-wrap="wrap"
          justify-content="end" gap="8" padding-vertical="2">
      <Button id="alternative" style="DialogQuiet" height="32" text-color="@color/mark"
              max-width="100%" padding-horizontal="6"/>
      <Element flex-grow="1"/>
      <Button id="cancel" style="DialogButton" min-width="84" max-width="100%"
              icon="close" icon-size="12" icon-gap="5"/>
      <Button id="primary" style="DialogPrimary" min-width="88" max-width="100%"
              icon="check" icon-size="12" icon-gap="5"/>
    </Flex>
  </Flex>
</Flex>)xml";

/**
 * @brief The status also has a distinct silhouette when colors are hard to distinguish.
 * @param kind Kind.
 * @return A borrowed view of the symbol.
 */
std::string_view Symbol(AlertKind kind) {
    switch (kind) {
    case AlertKind::INFO:
        return R"(<svg width="36" height="36" xmlns="http://www.w3.org/2000/svg"><circle cx="18" cy="18" r="18" fill="#3978ED" fill-opacity=".14"/><circle cx="18" cy="18" r="10" fill="none" stroke="#3978ED" stroke-width="1.8"/><circle cx="18" cy="13.5" r="1.25" fill="#3978ED"/><path d="M18 17v6" stroke="#3978ED" stroke-width="2.1" stroke-linecap="round"/></svg>)";
    case AlertKind::SUCCESS:
        return R"(<svg width="36" height="36" xmlns="http://www.w3.org/2000/svg"><circle cx="18" cy="18" r="18" fill="#3978ED" fill-opacity=".14"/><circle cx="18" cy="18" r="10" fill="#306BEA"/><path d="M13 18l3.4 3.4L23 14.8" fill="none" stroke="white" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"/></svg>)";
    case AlertKind::WARNING:
        return R"(<svg width="36" height="36" xmlns="http://www.w3.org/2000/svg"><circle cx="18" cy="18" r="18" fill="#F59D1A" fill-opacity=".16"/><path d="M16.3 9.8a2 2 0 0 1 3.4 0l8.1 13.8a1.8 1.8 0 0 1-1.6 2.7H9.8a1.8 1.8 0 0 1-1.6-2.7ZM18 15v4.5" stroke="#DB8610" stroke-width="1.9" stroke-linecap="round" fill="none"/><circle cx="18" cy="23" r="1.1" fill="#DB8610"/></svg>)";
    case AlertKind::DANGER:
        return R"(<svg width="36" height="36" xmlns="http://www.w3.org/2000/svg"><circle cx="18" cy="18" r="18" fill="#E44A55" fill-opacity=".14"/><path d="M9 12.5H27M15 12V9.5H21V12M11.5 13l1.1 12q.2 1.5 2 1.5h6.8q1.8 0 2-1.5l1.1-12M16 16.5v6m4-6v6" stroke="#E44A55" stroke-linecap="round" stroke-linejoin="round" stroke-width="1.8" fill="none"/></svg>)";
    }
    return {};
}

/**
 * @brief Construct the contents and actions of a modal alert.
 * @param options Configuration for this request.
 * @param look Look.
 * @return Dialog panel containing the alert controls.
 */
Detail::DialogPanel BuildAlert(const AlertOptions& options, WindowAppearance look) {
    Detail::DialogPanel panel;
    if (options.dark_ && !look.increased_contrast_) {
        look.dark_ = *options.dark_;
    }
    const bool danger = options.kind_ == AlertKind::DANGER;
    panel.InitializeTheme(look, danger);
    std::string error;
    auto        root = std::dynamic_pointer_cast<ElementGroup>(
        BuildLayoutXml(kAlertLayout, {.theme_session_ = panel.session_}, error));
    if (!root) {
        return {};
    }
    const auto symbol  = std::dynamic_pointer_cast<SvgView>(root->FindViewById("symbol"));
    const auto title   = std::dynamic_pointer_cast<Label>(root->FindViewById("title"));
    const auto message = std::dynamic_pointer_cast<Label>(root->FindViewById("message"));
    const auto primary = std::dynamic_pointer_cast<Button>(root->FindViewById("primary"));
    const auto cancel  = std::dynamic_pointer_cast<Button>(root->FindViewById("cancel"));
    const auto other   = std::dynamic_pointer_cast<Button>(root->FindViewById("alternative"));
    if (!symbol || !title || !message || !primary || !cancel || !other ||
        !symbol->SetSvg(Symbol(options.kind_))) {
        return {};
    }
    const auto& strings = LocalizationManager::GetInstance();
    const auto  locale  = strings.GetLocale();
    const bool  chinese = locale.empty() || locale.starts_with("zh");
    title->SetText(options.title_);
    message->SetVisible(!options.message_.empty());
    message->SetText(options.message_);
    primary->SetText(
        options.primary_.empty() ? strings.Format("ui.alert.ok").value_or(chinese ? "确定" : "OK")
                                 : options.primary_);
    cancel->SetText(
        options.cancel_.empty()
            ? strings.Format("ui.alert.cancel").value_or(chinese ? "取消" : "Cancel")
            : options.cancel_);
    cancel->SetVisible(danger || !options.cancel_.empty());
    other->SetText(options.alternative_);
    other->SetVisible(!options.alternative_.empty());
    if (danger) {
        /*
         * An irreversible operation is never marked with an affirmative check or focused first.
         */
        primary->SetAttribute("icon", "none");
    }
    panel.root_    = root;
    panel.initial_ = danger ? cancel : primary;
    panel.Measure(392, 138, 396, 57);
    return panel;
}

}

/**
 * @brief Show a compact one-button notification.
 * @param app Desktop application on its UI thread.
 * @param owner Live parent in this application.
 * @param title Nonempty UTF-8 notification.
 * @param completed Optional decision receiver.
 * @return Modal window or null on failure.
 */
std::shared_ptr<Window> Alert::Show(
    Application&                   app,
    const std::shared_ptr<Window>& owner,
    std::string                    title,
    Completion                     completed) {
    return Show(app, owner, AlertOptions{.title_ = std::move(title)}, std::move(completed));
}

/**
 * @brief Show a themed alert and block input to its owner until dismissal.
 * @param app Desktop application on its UI thread.
 * @param owner Live, unblocked parent in this application.
 * @param options Content and action captions borrowed during construction.
 * @param completed Optional decision receiver.
 * @return Modal window or null on failure.
 */
std::shared_ptr<Window> Alert::Show(
    Application&                   app,
    const std::shared_ptr<Window>& owner,
    const AlertOptions&            options,
    Completion                     completed) {
    if (!owner || owner->IsClosed() || owner->IsInputBlocked() || options.title_.empty()) {
        return {};
    }
    auto panel = BuildAlert(options, owner->GetAppearance());
    if (!panel.root_) {
        return {};
    }

    /*
     * Keep AppKit's native shadow and corners. The client heading doubles as the drag region.
     */
    const bool    mac = app.GetBackend() == BackendKind::APPKIT;
    WindowOptions frame{
        .title_       = options.title_,
        .width_       = panel.width_,
        .height_      = panel.height_,
        .resizable_   = false,
        .borderless_  = !mac,
        .minimizable_ = false,
        .maximizable_ = false,
        .owner_       = owner,
        .render_mode_ =
            owner->GetRequestedRenderMode() == RenderMode::CPU ? RenderMode::CPU : RenderMode::GPU,
        .extend_content_into_titlebar_ = mac,
        .hide_titlebar_buttons_        = mac,
        .frame_dark_                   = options.dark_};
    auto result = std::make_shared<Result>(Result::CANCEL);
    auto window = Dialog::Open(app, frame, panel.root_, [result, callback = std::move(completed)] {
        if (callback) {
            callback(*result);
        }
    });
    if (!window) {
        return {};
    }
    XOS::Common::ScopeExit cleanup([&]() noexcept { window->Close(); });
    const auto             finish = [weak = std::weak_ptr(window), result](Result value) {
        if (auto live = weak.lock(); live && !live->IsClosed()) {
            *result = value;
            live->Close();
        }
    };
    const auto bind = [&](const char* id, Result value) {
        std::static_pointer_cast<Button>(panel.root_->FindViewById(id))
            ->SetOnClick([finish, value] { finish(value); });
    };
    bind("primary", Result::PRIMARY);
    bind("cancel", Result::CANCEL);
    bind("alternative", Result::ALTERNATIVE);
    panel.BindKeys([finish, danger = options.kind_ == AlertKind::DANGER](bool escape) {
        finish(escape || danger ? Result::CANCEL : Result::PRIMARY);
    });
    panel.Attach(*window, options.dark_);
    cleanup.Release();
    return window;
}

}
