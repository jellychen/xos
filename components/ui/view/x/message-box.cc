/**
 * @file message-box.cc
 * @brief Builds and connects a themed message box to the native modal lifecycle.
 */

#include "message-box.h"
#include "dialog.h"
#include "dialog-panel.h"
#include "../../backend/application.h"
#include "../../builder/layout-builder.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <utility>

namespace XOS::UI {
namespace {

/*
 * Separate scroll regions let long copy and wrapping action captions share a small screen.
 */
constexpr auto kMessageLayout = R"xml(
<Flex window-drag="true">
  <ScrollView flex-grow="1" flex-basis="0" min-height="0" margin-horizontal="18"
              margin-vertical="16" scrollbar-track-color="transparent">
    <Flex id="copy" flex-shrink="0" gap="6" padding-right="10">
      <Label id="title" font-size="16" font-weight="600" wrap="true"/>
      <Label id="message" wrap="true"/>
    </Flex>
  </ScrollView>
  <Element id="rule" height="1"/>
  <Flex id="footer" padding-horizontal="14" padding-vertical="9" max-height="62%">
    <ScrollView id="action-scroll" min-height="0" flex-shrink="1" scrollbar-track-color="transparent">
      <Flex id="actions" flex-direction="row" flex-wrap="wrap" flex-shrink="0"
            justify-content="end" gap="8" padding-vertical="3" padding-horizontal="3"/>
    </ScrollView>
  </Flex>
</Flex>)xml";

/**
 * @brief Build the message body and buttons for the dialog.
 * @param options Configuration for this request.
 * @param appearance Active system or application appearance.
 * @param clientTitle Client title.
 * @return Dialog panel containing the message and actions.
 */
Detail::DialogPanel
BuildMessage(const MessageBoxOptions& options, WindowAppearance appearance, bool clientTitle) {
    Detail::DialogPanel panel;
    const auto&         frame = options.window_;
    const bool          stock = options.theme_ == nullptr;
    if (frame.frame_dark_ && !appearance.increased_contrast_) {
        appearance.dark_ = *frame.frame_dark_;
    }
    if (stock) {
        panel.InitializeTheme(appearance);
    }
    const LayoutOptions layout{.theme_ = options.theme_, .theme_session_ = panel.session_};
    std::string         error;
    auto                root =
        std::dynamic_pointer_cast<ElementGroup>(BuildLayoutXml(kMessageLayout, layout, error));
    if (!root) {
        return {};
    }
    const auto title   = std::dynamic_pointer_cast<Label>(root->FindViewById("title"));
    const auto message = std::dynamic_pointer_cast<Label>(root->FindViewById("message"));
    const auto actions = std::dynamic_pointer_cast<ElementGroup>(root->FindViewById("actions"));
    if (!title || !message || !actions) {
        return {};
    }
    const bool heading = clientTitle && !frame.title_.empty() && frame.title_ != "Message";
    title->SetVisible(heading);
    title->SetText(frame.title_);
    message->SetText(options.message_);
    message->SetVisible(!options.message_.empty());
    const auto& theme = stock ? panel.session_->GetTheme() : *options.theme_;
    if (stock) {
        auto& bindings = panel.session_->GetBindings();
        bindings.Add(root, "background", "@color/stage");
        if (heading) {
            bindings.Add(message, "text-color", "@color/muted");
        }
        bindings.Add(root->FindViewById("footer"), "background", "@color/chrome");
        bindings.Add(root->FindViewById("rule"), "background", "@color/rule");
        if (!bindings.Apply(theme)) {
            return {};
        }
    } else if (const auto fill = theme.Resolve("@color/panel")) {
        root->SetAttribute("background", *fill);
    }
    panel.root_ = root;
    const bool customPrimary =
        !stock && theme.GetAttributes("Button", "DesktopPrimary").has_value();
    for (std::size_t index = 0; index < options.buttons_.size(); ++index) {
        const bool primary = index == options.default_button_;
        const auto xml =
            stock ? primary ? R"(<Button style="DialogPrimary" min-width="86" max-width="100%"/>)"
                            : R"(<Button style="DialogButton" min-width="80" max-width="100%"/>)"
            : primary && customPrimary
                ? R"(<Button style="DesktopPrimary" min-width="72" max-width="100%"/>)"
                : R"(<Button min-width="72" max-width="100%"/>)";
        auto button = std::dynamic_pointer_cast<Button>(BuildLayoutXml(xml, layout, error));
        if (!button || !actions->AddChild(button)) {
            return {};
        }
        button->SetText(options.buttons_[index]);
        if (stock && (primary || options.cancel_button_ == index)) {
            button->SetAttribute("icon", options.cancel_button_ == index ? "close" : "check");
            button->SetAttribute("icon-size", "12");
            button->SetAttribute("icon-gap", "5");
        }
        if (primary) {
            panel.initial_ = button;
        }
        panel.RevealOnFocus(button);
    }
    const int limit = frame.height_ == 112 ? 360 : frame.height_;
    panel.Measure(frame.width_, frame.height_, limit, 51);
    return panel;
}

}

/**
 * @brief Open an alert or confirmation dialog without entering a nested event loop.
 * @param app Application which owns the parent window.
 * @param options Message text, buttons, theme and modal owner.
 * @param completed Optional callback run after the dialog closes and restores owner input.
 * @return Native dialog window, or null for invalid options or an unavailable owner.
 */
std::shared_ptr<Window>
MessageBox::Show(Application& app, const MessageBoxOptions& options, Completion completed) {
    auto frame = options.window_;
    if (!frame.owner_ || frame.owner_->IsClosed() || frame.owner_->IsInputBlocked() ||
        frame.width_ <= 0 || frame.height_ <= 0 || frame.width_ > 16384 || frame.height_ > 16384 ||
        options.default_button_ >= options.buttons_.size() ||
        (options.cancel_button_ && *options.cancel_button_ >= options.buttons_.size()) ||
        std::ranges::any_of(options.buttons_, [](const auto& text) { return text.empty(); })) {
        return {};
    }

    if (app.GetBackend() == BackendKind::APPKIT && !frame.borderless_ && !frame.layered_ &&
        !options.theme_) {
        frame.extend_content_into_titlebar_ = true;
    }
    const bool heading = app.GetBackend() == BackendKind::WINDOWS || frame.borderless_ ||
                         frame.layered_ || frame.extend_content_into_titlebar_ ||
                         frame.custom_title_bar_;
    auto panel = BuildMessage(options, frame.owner_->GetAppearance(), heading);
    if (!panel.root_ || !panel.initial_) {
        return {};
    }
    frame.height_ = panel.height_;

    auto selected = std::make_shared<std::optional<std::size_t>>();
    auto window =
        Dialog::Open(app, frame, panel.root_, [selected, receiver = std::move(completed)] {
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
    const auto actions =
        std::static_pointer_cast<ElementGroup>(panel.root_->FindViewById("actions"));
    std::size_t index = 0;
    for (const auto& child : actions->GetChildren()) {
        std::static_pointer_cast<Button>(child)->SetOnClick([resolve, index] { resolve(index); });
        ++index;
    }
    panel.BindKeys([resolve, cancel = options.cancel_button_, primary = options.default_button_](
                       bool escape) { resolve(escape ? cancel : std::optional(primary)); });
    panel.Attach(*window, frame.frame_dark_);
    closeOnFailure.Release();
    return window;
}

}
