/**
 * @file message-box.cc
 * @brief Builds and connects a themed message box to the native modal lifecycle.
 */

#include "message-box.h"

#include "view/attr/desktop-theme.h"
#include "builder/layout-builder.h"
#include "backend/window.h"
#include "view/base/element-group.h"
#include "dialog.h"
#include "view/controller/basic/button.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kDialogLayout[] =
    R"(<Flex padding="18" gap="14" window-drag="true">
            <ScrollView flex-grow="1" flex-shrink="1" min-height="0">
                <Label id="message" wrap="true" flex-shrink="0" padding-right="14" />
            </ScrollView>
            <Flex id="actions" flex-direction="row" flex-wrap="wrap" justify-content="end" gap="8" />
        </Flex>)";
constexpr char kPanelColorResource[]  = "@color/panel";
constexpr char kButton[]              = "Button";
constexpr char kDesktopPrimary[]      = "DesktopPrimary";
constexpr char kPrimaryButtonLayout[] = R"(<Button style="DesktopPrimary" min-width="72" />)";
constexpr char kButtonLayout[]        = R"(<Button min-width="72" />)";

/**
 * @brief Declarative property names.
 */
constexpr char kBackgroundAttribute[] = "background";

/**
 * @brief Localization keys and layout element identifiers.
 */
constexpr char kMessageId[] = "message";
constexpr char kActionsId[] = "actions";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kKeyCommandEvent[] = "key-command";

}

/**
 * @brief Build the message and actions, then open an owner-modal dialog.
 * @param app Application which owns the parent window.
 * @param options Message text, buttons, theme and modal owner.
 * @param completed Optional asynchronous result receiver.
 * @return Opened window or null when validation, construction or native creation fails.
 */
std::shared_ptr<Window>
MessageBox::Show(Application& app, const MessageBoxOptions& options, Completion completed) {
    if (options.default_button_ >= options.buttons_.size() ||
        (options.cancel_button_ && *options.cancel_button_ >= options.buttons_.size()) ||
        std::ranges::any_of(options.buttons_, [](const auto& text) { return text.empty(); })) {
        return {};
    }

    Theme       fallback;
    const auto* theme = options.theme_;
    if (!theme) {
        InstallDesktopTheme(
            fallback,
            options.window_.owner_ ? options.window_.owner_->GetAppearance() : WindowAppearance{});
        theme = &fallback;
    }
    std::string         error;
    const LayoutOptions layout{.theme_ = theme};
    auto                root =
        std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(kDialogLayout, layout, error));
    if (!root) {
        return {};
    }
    if (const auto fill = theme->Resolve(kPanelColorResource)) {
        root->SetAttribute(kBackgroundAttribute, *fill);
    }
    const bool hasPrimary = theme->GetAttributes(kButton, kDesktopPrimary).has_value();
    auto       message    = std::dynamic_pointer_cast<Label>(root->FindViewById(kMessageId));
    auto       actions    = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById(kActionsId));
    if (!message || !actions) {
        return {};
    }
    message->SetText(options.message_);
    std::vector<std::shared_ptr<Button>> buttons;
    buttons.reserve(options.buttons_.size());
    for (std::size_t index = 0; index < options.buttons_.size(); ++index) {
        const auto xml =
            hasPrimary && index == options.default_button_ ? kPrimaryButtonLayout : kButtonLayout;
        auto       button = std::dynamic_pointer_cast<Button>(BuildLayoutXml(xml, layout, error));
        if (!button || !actions->AddChild(button)) {
            return {};
        }
        button->SetText(options.buttons_[index]);
        buttons.push_back(std::move(button));
    }

    auto selected = std::make_shared<std::optional<std::size_t>>();
    auto window =
        Dialog::Open(app, options.window_, root, [selected, receiver = std::move(completed)] {
            if (receiver) {
                receiver(*selected);
            }
        });
    if (!window) {
        return {};
    }
    XOS::Common::ScopeExit closeOnFailure([&]() noexcept { window->Close(); });
    const auto             resolve = [native = std::weak_ptr(window),
                          selected](std::optional<std::size_t> index) {
        if (auto dialog = native.lock(); dialog && !dialog->IsClosed()) {
            *selected = index;
            dialog->Close();
        }
    };
    for (std::size_t index = 0; index < buttons.size(); ++index) {
        buttons[index]->SetOnClick([resolve, index] { resolve(index); });
    }
    const auto handleKeys = [resolve,
                             cancel        = options.cancel_button_,
                             defaultButton = options.default_button_](ViewEvent& event) {
        const auto* command = std::get_if<TextCommand>(&event.GetValue());
        if (command && *command == TextCommand::ESCAPE) {
            event.PreventDefault();
            resolve(cancel);
        } else if (
            command && *command == TextCommand::ENTER && event.GetPhase() == EventPhase::TARGET) {
            // With no focused child, Enter still activates the default action.
            event.PreventDefault();
            resolve(defaultButton);
        }
    };
    root->AddEventListener(kKeyCommandEvent, EventPhase::CAPTURE, handleKeys);
    root->AddEventListener(kKeyCommandEvent, EventPhase::TARGET, handleKeys);

    // Scroll and focus bounds are available before the first native paint can deliver input.
    root->Layout(SkSize::Make(options.window_.width_, options.window_.height_));
    static_cast<void>(buttons[options.default_button_]->RequestFocus());
    closeOnFailure.Release();
    return window;
}

}
