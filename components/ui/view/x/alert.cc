/**
 * @file alert.cc
 * @brief Builds themed modal alerts with native focus, keyboard and owner semantics.
 */

#include "alert.h"
#include "dialog.h"
#include "backend/window.h"
#include "builder/layout-builder.h"
#include "view/attr/desktop-theme.h"
#include "view/base/element-group.h"
#include "view/controller/basic/button.h"
#include "view/controller/basic/svg.h"

#include "common/functional/scope-exit.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Keep the actions outside the scrolling copy. Only static space is draggable.
 */
constexpr auto kLayout = R"(
<Flex padding="20" gap="18" window-drag="true">
    <Flex flex-direction="row" gap="14" flex-grow="1" min-height="0">
        <SvgView id="symbol" width="40" height="40" flex-shrink="0"/>
        <ScrollView flex-grow="1" flex-shrink="1" min-width="0">
            <Flex id="copy" gap="5" flex-shrink="0" padding-right="8">
                <Label id="title" font-size="17" font-weight="650" wrap="true"/>
                <Label id="message" font-size="14" wrap="true"/>
            </Flex>
        </ScrollView>
    </Flex>
    <Flex flex-direction="row" gap="8" align-items="center">
        <Button id="alternative" style="DesktopQuiet" borderless="true" height="32" padding-horizontal="6"/>
        <Flex flex-grow="1"/>
        <Button id="cancel" style="DesktopButton" min-width="70" height="32" corner-radius="8" border-width="1px" raised="false" focus-ring-width="1"/>
        <Button id="primary" style="DesktopPrimary" min-width="74" height="32" corner-radius="8" raised="false" focus-ring-width="1"/>
    </Flex>
</Flex>)";

/**
 * @brief Return a small self-contained vector glyph for the message role.
 * @param kind Alert semantic role.
 * @return Static SVG markup, or empty for an unknown kind.
 */
std::string_view Symbol(AlertKind kind) {
    switch (kind) {
    case AlertKind::INFO:
        return R"(<svg width="40" height="40" xmlns="http://www.w3.org/2000/svg"><circle cx="20" cy="20" r="20" fill="#d5e6ff"/><circle cx="20" cy="12" r="2.2" fill="#116bee"/><path d="M20 18V29" stroke="#116bee" stroke-width="3.6" stroke-linecap="round"/></svg>)";
    case AlertKind::SUCCESS:
        return R"(<svg width="40" height="40" xmlns="http://www.w3.org/2000/svg"><circle cx="20" cy="20" r="20" fill="#c9f6e9"/><path d="M11 20L17 26L29 13" stroke="#069978" stroke-width="3.2" stroke-linecap="round" stroke-linejoin="round" fill="none"/></svg>)";
    case AlertKind::WARNING:
        return R"(<svg width="40" height="40" xmlns="http://www.w3.org/2000/svg"><circle cx="20" cy="20" r="20" fill="#ffedcb"/><path d="M20 9L31 29H9ZM20 16V21" fill="none" stroke="#e68a00" stroke-linejoin="round" stroke-linecap="round" stroke-width="2.2"/><circle cx="20" cy="25" r="1.4" fill="#e68a00"/></svg>)";
    case AlertKind::DANGER:
        return R"(<svg width="40" height="40" xmlns="http://www.w3.org/2000/svg"><circle cx="20" cy="20" r="20" fill="#f86565"/><path d="M10 13H30M16 13V9H24V13M13 13L14 30H26L27 13M18 17V26M22 17V26" stroke="white" stroke-linecap="round" stroke-linejoin="round" stroke-width="2" fill="none"/></svg>)";
    }
    return {};
}

}

/**
 * @brief Show a one-button notification with inherited appearance.
 * @param app Borrowed desktop application.
 * @param owner Current parent window.
 * @param title Plain heading.
 * @param completed Optional asynchronous receiver.
 * @return Opened dialog or null.
 */
std::shared_ptr<Window> Alert::Show(
    Application&                   app,
    const std::shared_ptr<Window>& owner,
    std::string                    title,
    Completion                     completed) {
    return Show(app, owner, AlertOptions{.title_ = std::move(title)}, std::move(completed));
}

/**
 * @brief Present a decision without blocking the application event loop.
 * @param app Borrowed desktop application.
 * @param owner Current parent window.
 * @param options Alert copy and actions.
 * @param completed Optional receiver invoked once after modal teardown.
 * @return Opened dialog or null.
 */
std::shared_ptr<Window> Alert::Show(
    Application&                   app,
    const std::shared_ptr<Window>& owner,
    const AlertOptions&            options,
    Completion                     completed) {
    if (!owner || owner->IsClosed() || owner->IsInputBlocked() || options.title_.empty()) {
        return {};
    }

    /*
     * Resolve appearance once. User text never passes through the XML parser.
     */
    auto appearance   = owner->GetAppearance();
    appearance.dark_  = options.dark_.value_or(appearance.dark_);
    const bool dark   = appearance.dark_;
    const bool danger = options.kind_ == AlertKind::DANGER;
    Theme      theme;
    InstallDesktopTheme(theme, appearance);
    std::string error;
    auto        root =
        std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(kLayout, {.theme_ = &theme}, error));
    if (!root) {
        return {};
    }
    auto symbol      = std::dynamic_pointer_cast<SvgView>(root->FindViewById("symbol"));
    auto title       = std::dynamic_pointer_cast<Label>(root->FindViewById("title"));
    auto message     = std::dynamic_pointer_cast<Label>(root->FindViewById("message"));
    auto primary     = std::dynamic_pointer_cast<Button>(root->FindViewById("primary"));
    auto cancel      = std::dynamic_pointer_cast<Button>(root->FindViewById("cancel"));
    auto alternative = std::dynamic_pointer_cast<Button>(root->FindViewById("alternative"));
    auto copy        = root->FindViewById("copy");
    if (!symbol || !title || !message || !primary || !cancel || !alternative || !copy ||
        !symbol->SetSvg(Symbol(options.kind_))) {
        return {};
    }
    root->SetBackground(dark ? 0xff2b2e35 : 0xfff7f8fb);
    title->SetText(options.title_);
    title->SetTextColor(dark ? 0xfff8f9fc : 0xff14151a);
    message->SetVisible(!options.message_.empty());
    message->SetText(options.message_);
    message->SetTextColor(dark ? 0xffd1d4da : 0xff464b54);
    primary->SetText(options.primary_.empty() ? "\u786e\u5b9a" : options.primary_);
    cancel->SetText(options.cancel_.empty() ? "\u53d6\u6d88" : options.cancel_);
    cancel->SetVisible(danger || !options.cancel_.empty());
    alternative->SetText(options.alternative_);
    alternative->SetVisible(!options.alternative_.empty());
    alternative->SetTextColor(dark ? 0xff82b6ff : 0xff1265da);
    if (danger) {
        primary->SetAttribute("button-color", "#d93642");
        primary->SetAttribute("hover-background", "#eb4350");
        primary->SetAttribute("pressed-color", "#ba2734");
        primary->SetPhysicalBorder(1, 0xffc83540);
        primary->SetTextColor(SK_ColorWHITE);
    }

    /*
     * Grow for longer translations up to a bounded reading area. Scrolling
     * never moves the choices or leaves the default button off screen.
     */
    constexpr int kWidth = 392;
    root->Layout({kWidth, 164});
    const int height =
        std::clamp(static_cast<int>(std::ceil(copy->GetBounds().height())) + 94, 164, 396);
    WindowOptions windowOptions{
        .title_       = options.title_,
        .width_       = kWidth,
        .height_      = height,
        .resizable_   = false,
        .borderless_  = true,
        .minimizable_ = false,
        .maximizable_ = false,
        .owner_       = owner,
        .render_mode_ =
            owner->GetRequestedRenderMode() == RenderMode::CPU ? RenderMode::CPU : RenderMode::GPU};

    /*
     * Keep only the decision alive until teardown. No handler owns the dialog.
     */
    auto result = std::make_shared<Result>(Result::CANCEL);
    auto window = Dialog::Open(app, windowOptions, root, [result, callback = std::move(completed)] {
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
    primary->SetOnClick([finish] { finish(Result::PRIMARY); });
    cancel->SetOnClick([finish] { finish(Result::CANCEL); });
    alternative->SetOnClick([finish] { finish(Result::ALTERNATIVE); });

    /*
     * Escape always dismisses. Let focused buttons handle their own Enter,
     * and use the safe default only when the root itself receives the key.
     */
    const auto keys = [finish, danger](ViewEvent& event) {
        const auto* command = std::get_if<TextCommand>(&event.GetValue());
        if (command && *command == TextCommand::ESCAPE) {
            event.PreventDefault();
            finish(Result::CANCEL);
        } else if (
            command && *command == TextCommand::ENTER && event.GetPhase() == EventPhase::TARGET) {
            event.PreventDefault();
            finish(danger ? Result::CANCEL : Result::PRIMARY);
        }
    };
    root->AddEventListener("key-command", EventPhase::CAPTURE, keys);
    root->AddEventListener("key-command", EventPhase::TARGET, keys);
    root->Layout(SkSize::Make(kWidth, height));
    static_cast<void>((danger ? cancel : primary)->RequestFocus());
    cleanup.Release();
    return window;
}
}
