/**
 * @file toast.cc
 * @brief Display and dismiss temporary in-window messages without taking focus.
 */

#include "toast.h"

#include "dialog-theme.h"
#include "toast-art.h"
#include "../../builder/layout-builder.h"
#include "../attr/attributes.h"
#include "../attr/theme-session.h"
#include "../base/element-host.h"
#include "../controller/basic/button.h"
#include "../controller/basic/progress-bar.h"
#include "../controller/basic/svg.h"

#include <charconv>
#include <utility>

namespace XOS::UI {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Overlay arranging active notifications without intercepting unrelated input.
 */
class ToastStack final : public ElementGroup {
public:

    /**
     * @brief Decide whether the element itself participates in pointer hit testing.
     * @return True if the operation succeeds.
     */
    bool HitTestSelf() const noexcept override {
        return false;
    }

    /**
     * @brief Initialize the toast stack.
     */
    ToastStack() {
        SetAttribute("position", "absolute");
        SetAttribute("top", "0");
        SetAttribute("right", "0");
        SetAttribute("max-width", "100%");
        SetAttribute("padding", "16");
        SetAttribute("gap", "12");
        SetAttribute("z-index", "10000");
        SetWidth(406);
    }
};

constexpr auto kCard = R"xml(
<Flex width="100%" gap="11" corner-radius="16" background="@color/banner"
      border-width="hairline" border-color="@color/edge" padding-horizontal="15" padding-vertical="14">
  <Flex flex-direction="row" align-items="center" gap="9">
    <SvgView id="tile" width="46" height="46"/>
    <Flex flex-grow="1" flex-basis="0" min-width="0" gap="1">
      <Flex height="23" flex-direction="row" align-items="center" gap="9">
        <Label id="title" font-size="15" font-weight="600" flex-grow="1" flex-shrink="1" min-width="0"
               text-overflow="ellipsis"/>
        <Label id="meta" text-color="@color/meta" max-width="36%" text-overflow="ellipsis" font-size="12"/>
        <Button id="close" style="DialogIcon" width="20" height="20" min-height="20"
                icon="close" icon-size="14" text-color="@color/meta"/>
      </Flex>
      <Label id="message" text-color="@color/detail" font-size="13" height="21" text-overflow="ellipsis"/>
    </Flex>
  </Flex>
  <ProgressBar id="progress" margin-left="55" margin-right="3" height="5" track-height="5"
               margin-bottom="3" track-color="@color/track" progress-color="@color/bar"/>
  <Flex id="actions" flex-direction="row" justify-content="end" gap="8" margin-top="2">
    <Button id="secondary" style="DialogButton" icon="close" icon-size="12" icon-gap="5" min-width="76"
            height="30" flex-shrink="1" text-overflow="ellipsis"/>
    <Button id="primary" style="DialogPrimary" icon="check" icon-size="12" icon-gap="5" min-width="102"
            height="30" flex-shrink="1" text-overflow="ellipsis"/>
  </Flex>
</Flex>)xml";

/**
 * @brief Choose the foreground and surface colors of the toast card.
 * @param appearance Active system or application appearance.
 * @return Theme used to render the notification card.
 */
Theme CardTheme(WindowAppearance appearance) {
    Theme theme;
    Detail::InstallDialogTheme(theme, appearance);
    const bool dark     = appearance.dark_;
    const bool contrast = appearance.increased_contrast_;
    const bool opaque   = contrast || appearance.reduced_transparency_;
    theme.SetResource(
        "color/banner",
        dark ? (opaque ? "#171717" : "#FB171717") : (opaque ? "#FEFEFF" : "#FCFEFEFF"));
    theme.SetResource("color/edge", contrast ? "@color/ink" : dark ? "#2DFFFFFF" : "#F2FFFFFF");
    theme.SetResource("color/track", dark ? "#3C3C3C" : "#E3E7F0");
    theme.SetResource("color/bar", dark ? "#508BFF" : "#2667ED");
    theme.SetResource("color/meta", contrast ? "@color/ink" : dark ? "#A6A6A6" : "#676E7F");
    theme.SetResource("color/detail", contrast ? "@color/ink" : dark ? "#C5C5C5" : "#545B69");
    return theme;
}

/**
 * @brief Resolve the default notification palette for the active appearance.
 * @param dark Whether the dark appearance is active.
 * @return Default notification colors for the current appearance.
 */
const Theme& NormalPalette(bool dark) {
    if (dark) {
        static const Theme night = CardTheme({.dark_ = true});
        return night;
    }
    static const Theme day = CardTheme({});
    return day;
}

/**
 * @brief Check whether the progress indicator accepts the requested value.
 * @param value New property value.
 * @return True if the operation succeeds.
 */
bool ValidProgress(float value) {
    return value >= 0 && value <= 1;
}

constexpr auto kMaxDuration = 24h;

}

/**
 * @brief Visual children retained by a visible notification card.
 */
struct Toast::Content {
    /**
     * @brief Palette selected for the notification kind.
     */
    ThemeBindings colors_;

    /**
     * @brief Shared card retained while the toast needs it.
     */
    std::shared_ptr<ElementGroup> card_;

    /**
     * @brief Shared tile retained while the toast needs it.
     */
    std::shared_ptr<SvgView> tile_;

    /**
     * @brief Main notification heading.
     */
    std::shared_ptr<Label> title_;

    /**
     * @brief Optional detail displayed below the heading.
     */
    std::shared_ptr<Label> message_;

    /**
     * @brief Auxiliary text displayed alongside the message.
     */
    std::shared_ptr<Label> meta_;

    /**
     * @brief Dismiss button for the active notification.
     */
    std::shared_ptr<Button> close_;

    /**
     * @brief Button confirming the main action.
     */
    std::shared_ptr<Button> primary_;

    /**
     * @brief Button triggering the alternate notification action.
     */
    std::shared_ptr<Button> secondary_;

    /**
     * @brief Available actions in their presentation order.
     */
    std::shared_ptr<Element> actions_;

    /**
     * @brief Progress indicator shown while a completion fraction is available.
     */
    std::shared_ptr<ProgressBar> progress_;

    /**
     * @brief System appearance used when resolving the card theme.
     */
    WindowAppearance appearance_;

    /**
     * @brief Previous focus target to restore when the card closes.
     */
    std::weak_ptr<Element> restore_focus_;

    /**
     * @brief Optional graphic displayed beside the notification text.
     */
    std::optional<ToastOptions::Kind> artwork_;
};

/**
 * @brief Initialize the toast.
 */
Toast::Toast() : content_(std::make_shared<Content>()) {
    SetWidth(374);
    SetAttribute("max-width", "100%");
    auto& c = *content_;

    /*
     * Share only the immutable declaration and defaults. Each card owns its bindings.
     */
    const auto&       defaults = NormalPalette(false);
    static const auto layout   = [] {
        std::string error;
        return ParseLayoutXml(kCard, error);
    }();
    if (!layout) {
        return;
    }
    std::string error;
    c.card_ = std::dynamic_pointer_cast<ElementGroup>(
        BuildLayout(*layout, {.theme_ = &defaults, .theme_bindings_ = &c.colors_}, error));
    if (!c.card_) {
        return;
    }
    const auto find = [&](const char* id) {
        auto view = c.card_->FindViewById(id);
        view->SetAttribute("id", "");
        return view;
    };
    c.tile_       = std::static_pointer_cast<SvgView>(find("tile"));
    c.title_      = std::static_pointer_cast<Label>(find("title"));
    c.message_    = std::static_pointer_cast<Label>(find("message"));
    c.meta_       = std::static_pointer_cast<Label>(find("meta"));
    c.close_      = std::static_pointer_cast<Button>(find("close"));
    c.primary_    = std::static_pointer_cast<Button>(find("primary"));
    c.secondary_  = std::static_pointer_cast<Button>(find("secondary"));
    c.actions_    = find("actions");
    c.progress_   = std::static_pointer_cast<ProgressBar>(find("progress"));
    const bool zh = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
    c.close_->SetAttribute("accessibility-label", zh ? "关闭通知" : "Close notification");
    c.close_->SetTooltip(zh ? "关闭" : "Close");
    const auto bind = [&](Button& button, Result result) {
        button.SetOnClick([weak = std::weak_ptr(c.card_), result] {
            if (const auto card = weak.lock()) {
                if (auto* toast = dynamic_cast<Toast*>(card->GetParent())) {
                    toast->Finish(result);
                }
            }
        });
    };
    bind(*c.close_, Result::CLOSED);
    bind(*c.primary_, Result::PRIMARY);
    bind(*c.secondary_, Result::SECONDARY);
    c.card_->AddEventListener(
        "key-command", EventPhase::BUBBLE, [weak = std::weak_ptr(c.card_)](ViewEvent& e) {
            const auto command = std::get_if<TextCommand>(&e.GetValue());
            if (!command || *command != TextCommand::ESCAPE) {
                return;
            }
            if (const auto card = weak.lock()) {
                if (auto* toast = dynamic_cast<Toast*>(card->GetParent())) {
                    e.PreventDefault();
                    toast->Dismiss();
                }
            }
        });
    SetCornerRadius(16);
    SetShadow({0, 5}, 9, 0x26102750);
    AddChild(c.card_);
    Refresh();
}

/**
 * @brief Update the notification surface for the active appearance.
 * @param appearance Active system or application appearance.
 */
void Toast::ApplySurface(WindowAppearance appearance) {
    auto& c = *content_;
    if (!c.card_ || (c.appearance_.dark_ == appearance.dark_ &&
                     c.appearance_.increased_contrast_ == appearance.increased_contrast_ &&
                     c.appearance_.reduced_transparency_ == appearance.reduced_transparency_)) {
        return;
    }
    if (appearance.increased_contrast_ || appearance.reduced_transparency_) {
        if (!c.colors_.Apply(CardTheme(appearance))) {
            return;
        }
    } else if (!c.colors_.Apply(NormalPalette(appearance.dark_))) {
        return;
    }
    c.appearance_ = appearance;
    SetShadow({0, 5}, 9, appearance.dark_ ? 0x63000000 : 0x26102750);
    if (options_.kind_ == ToastOptions::Kind::SUCCESS) {
        c.artwork_.reset();
    }
    Refresh();
}

/**
 * @brief Refresh the visible card using its current appearance.
 */
void Toast::Refresh() {
    auto& c = *content_;
    if (!c.card_) {
        return;
    }
    if (options_.kind_ != c.artwork_) {
        using Kind          = ToastOptions::Kind;
        constexpr auto info = R"svg(<svg width="46" height="46" xmlns="http://www.w3.org/2000/svg">
          <defs><linearGradient id="b" x1="0" y1="0" x2=".3" y2="1"><stop stop-color="#70B8FF"/>
          <stop offset="1" stop-color="#164BE8"/></linearGradient></defs>
          <rect x="1" y="1" width="40" height="40" rx="10" fill="url(#b)"/>
          <path fill="white" d="M11 13q0-2 2-2h16q2 0 2 2v12q0 2-2 2h-9l-6 5v-5h-1q-2 0-2-2Z"/>
          <path stroke="#3478F7" stroke-width="2" stroke-linecap="round" d="M16 17h10M16 21h6"/></svg>)svg";
        std::string    svg  = options_.kind_ == Kind::INFO ? info
                                                           : Detail::kToastArtwork
                                                             [options_.kind_ == Kind::SUCCESS ? 0
                                                                  : options_.kind_ == Kind::BACKUP ? 1
                                                                                                   : 2];
        if (options_.kind_ == Kind::SUCCESS) {
            svg.replace(svg.find("SURFACE"), 7, c.appearance_.dark_ ? "#171717" : "#FEFEFF");
        }
        if (c.tile_->SetSvg(svg)) {
            c.artwork_ = options_.kind_;
        }
    }
    c.title_->SetText(options_.title_);
    c.progress_->SetAttribute("accessibility-label", options_.title_);
    c.meta_->SetText(options_.meta_);
    c.meta_->SetVisible(!options_.meta_.empty());
    c.message_->SetText(options_.message_);
    c.message_->SetVisible(!options_.message_.empty());
    c.progress_->SetVisible(options_.progress_.has_value());
    if (options_.progress_) {
        c.progress_->SetValue(*options_.progress_);
    }
    c.primary_->SetText(options_.action_);
    c.primary_->SetVisible(!options_.action_.empty());
    c.secondary_->SetText(options_.secondary_);
    c.secondary_->SetVisible(!options_.secondary_.empty());
    c.actions_->SetVisible(!options_.action_.empty() || !options_.secondary_.empty());
}

/**
 * @brief Update the progress.
 * @param value Progress to apply.
 * @return True if the change to progress was accepted.
 */
bool Toast::SetProgress(std::optional<float> value) {
    if (value && !ValidProgress(*value)) {
        return false;
    }
    if (options_.progress_ == value) {
        return true;
    }
    options_.progress_ = value;
    if (auto& bar = content_->progress_) {
        bar->SetVisible(value.has_value());
        if (value) {
            bar->SetValue(*value);
        }
    }
    return true;
}

/**
 * @brief Apply a declarative property or delegate an inherited attribute to the base view.
 * @param name Attribute name from the layout declaration.
 * @param value New property value.
 * @return True if the property was recognized and accepted.
 */
bool Toast::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "surface-color") {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        auto appearance = content_->appearance_;
        appearance.dark_ =
            SkColorGetR(*color) * 3 + SkColorGetG(*color) * 6 + SkColorGetB(*color) < 1280;
        ApplySurface(appearance);
        return true;
    }
    if (name == "progress") {
        if (value.empty()) {
            return SetProgress({});
        }
        const auto number = Detail::ParseNumber(value);
        return number && SetProgress(*number);
    }
    if (name == "duration-ms") {
        if (value.empty()) {
            return false;
        }
        unsigned int                    milliseconds = 0;
        const auto                      end          = value.data() + value.size();
        const auto                      parsed = std::from_chars(value.data(), end, milliseconds);
        const std::chrono::milliseconds duration(milliseconds);
        if (parsed.ec != std::errc{} || parsed.ptr != end || duration > kMaxDuration) {
            return false;
        }
        if (duration != options_.duration_) {
            SetDuration(duration);
        }
        return true;
    }
    if (name == "kind") {
        using Kind = ToastOptions::Kind;
        Kind kind;
        if (value == "info") {
            kind = Kind::INFO;
        } else if (value == "success") {
            kind = Kind::SUCCESS;
        } else if (value == "backup") {
            kind = Kind::BACKUP;
        } else if (value == "invite") {
            kind = Kind::INVITE;
        } else {
            return false;
        }
        if (std::exchange(options_.kind_, kind) != kind) {
            Refresh();
        }
        return true;
    }
    auto* field = name == "title"       ? &options_.title_
                  : name == "message"   ? &options_.message_
                  : name == "meta"      ? &options_.meta_
                  : name == "action"    ? &options_.action_
                  : name == "secondary" ? &options_.secondary_
                                        : nullptr;
    if (!field) {
        return ElementGroup::SetAttribute(name, value);
    }
    if (*field == value) {
        return true;
    }
    *field = value;
    Refresh();
    return true;
}

/**
 * @brief Attach a transient notification to the owner window.
 * @param owner Owner associated with the operation.
 * @param title User-visible title.
 * @return Shared toast attached to the owner, or null if it cannot be shown.
 */
std::shared_ptr<Toast> Toast::Show(Element& owner, std::string_view title) {
    return Show(owner, ToastOptions{.title_ = std::string(title)});
}

/**
 * @brief Attach a transient notification to the owner window.
 * @param owner Owner associated with the operation.
 * @param options Configuration for this request.
 * @param callback Handler for subsequent notifications.
 * @return Shared toast attached to the owner, or null if it cannot be shown.
 */
std::shared_ptr<Toast> Toast::Show(Element& owner, ToastOptions options, Callback callback) {
    const auto host = owner.GetElementHost();
    if (!host || host->GetWindow()->IsClosed() || options.title_.empty() ||
        (options.progress_ && !ValidProgress(*options.progress_)) ||
        (options.duration_ && (*options.duration_ < 0ms || *options.duration_ > kMaxDuration))) {
        return {};
    }
    const auto root = std::dynamic_pointer_cast<ElementGroup>(host->GetRoot());
    if (!root) {
        return {};
    }
    auto toast = std::make_shared<Toast>();
    if (!toast->content_->card_) {
        return {};
    }
    toast->options_                 = std::move(options);
    toast->callback_                = std::move(callback);
    toast->content_->restore_focus_ = host->GetFocusedElement();
    const auto appearance           = host->GetWindow()->GetAppearance();
    toast->ApplySurface(appearance);
    if (const auto session = host->GetThemeSession()) {
        if (const auto color = session->GetTheme().Resolve("@color/panel")) {
            if (toast->SetAttribute("surface-color", *color)) {
                session->GetBindings().Add(toast, "surface-color", "@color/panel", *color);
            }
        }
    }
    toast->Refresh();
    std::shared_ptr<ToastStack> stack;
    for (const auto& child : root->GetChildren()) {
        stack = std::dynamic_pointer_cast<ToastStack>(child);
        if (stack) {
            break;
        }
    }
    if (!stack) {
        stack = std::make_shared<ToastStack>();
        if (!root->AddChild(stack)) {
            return {};
        }
    }
    if (!stack->InsertChild(0, toast)) {
        if (stack->GetChildren().empty()) {
            stack->Remove();
        }
        return {};
    }
    const auto& o           = toast->options_;
    const bool  interactive = o.progress_ || !o.action_.empty() || !o.secondary_.empty();
    toast->SetDuration(o.duration_.value_or(interactive ? 0ms : 5000ms));
    if (!appearance.reduced_motion_ && host->GetWindow()->HasVSync()) {
        toast->SetOpacity(0);
        if (!toast->AnimateOpacity(1, 140ms)) {
            toast->SetOpacity(1);
        }
    }
    if (stack->GetChildren().size() > 3) {
        const auto oldest = std::dynamic_pointer_cast<Toast>(stack->GetChildren().back());
        if (oldest) {
            oldest->Finish(Result::REPLACED);
        }
    }
    return toast;
}

/**
 * @brief Update the duration.
 * @param duration Duration for duration.
 */
void Toast::SetDuration(std::chrono::milliseconds duration) {
    options_.duration_ = duration;
    paused_            = {};
    expiry_            = {};
    SetFrameUpdatesEnabled(duration > 0ms);
    if (duration > 0ms) {
        InvalidateAppearance();
    }
}

/**
 * @brief Apply the interaction state for a pointer entering the view.
 */
void Toast::OnPointerEnter() noexcept {
    if (expiry_ != Window::Clock::time_point{} && paused_ == Window::Clock::time_point{}) {
        paused_ = Window::Clock::now();
    }
}

/**
 * @brief Clear transient hover feedback when the pointer leaves.
 */
void Toast::OnPointerLeave() noexcept {
    /*
     * Hover on a plain label need not repaint. Ensure the deferred deadline is re-armed.
     */
    if (paused_ != Window::Clock::time_point{}) {
        InvalidateAppearance();
    }
}

/**
 * @brief Advance pending work at the host frame timestamp.
 * @return True when another animation frame is needed.
 */
bool Toast::OnFrame(Window::Clock::time_point) {
    if (finished_ || !options_.duration_ || *options_.duration_ <= 0ms) {
        return false;
    }
    const auto now = Window::Clock::now();
    if (expiry_ == Window::Clock::time_point{}) {
        expiry_ = now + *options_.duration_;
    }
    bool pause = GetStates().Has(ElementState::HOVER);
    if (const auto host = GetElementHost()) {
        const auto focused = host->GetFocusedElement();
        for (auto* p = focused.get(); p && !pause; p = p->GetParent()) {
            pause = p == this;
        }
    }
    if (pause) {
        if (paused_ == Window::Clock::time_point{}) {
            paused_ = now;
        }
        return false;
    }
    if (paused_ != Window::Clock::time_point{}) {
        expiry_ += now - paused_;
        paused_ = {};
    }
    if (now < expiry_) {
        InvalidateAt(expiry_);
    } else {
        Finish(Result::TIMEOUT);
    }
    return false;
}

/**
 * @brief Request dismissal of the active transient message.
 */
void Toast::Dismiss() {
    Finish(Result::CLOSED);
}

/**
 * @brief Remove the toast and complete its dismissal callback.
 * @param result Receives the result of the operation.
 */
void Toast::Finish(Result result) {
    if (!IsVisible() || std::exchange(finished_, true)) {
        return;
    }
    const auto keepAlive = weak_from_this().lock();
    SetFrameUpdatesEnabled(false);
    const bool  action = result == Result::PRIMARY || result == Result::SECONDARY;
    const char* reason = result == Result::PRIMARY     ? "primary"
                         : result == Result::SECONDARY ? "secondary"
                         : result == Result::TIMEOUT   ? "timeout"
                         : result == Result::REPLACED  ? "replaced"
                                                       : "closed";
    if (action && !EmitEvent("action", reason)) {
        finished_ = false;
        SetFrameUpdatesEnabled(options_.duration_.value_or(0ms) > 0ms);
        return;
    }
    auto callback = std::move(callback_);
    static_cast<void>(EmitEvent("dismissed", reason));
    const auto host    = GetElementHost();
    const auto focused = host ? host->GetFocusedElement() : nullptr;
    bool       restore = false;
    for (auto* p = focused.get(); p && !restore; p = p->GetParent()) {
        restore = p == this;
    }
    auto* stack = dynamic_cast<ToastStack*>(GetParent());
    if (stack) {
        const auto parent = stack->weak_from_this().lock();
        Remove();
        if (stack->GetChildren().empty()) {
            stack->Remove();
        }
    } else {
        SetVisible(false);
        finished_ = false;
    }
    if (restore && host->GetFocusedElement() == focused) {
        if (const auto previous = content_->restore_focus_.lock();
            previous && previous->GetElementHost() == host) {
            previous->RequestFocus();
        }
    }
    if (callback) {
        callback(result);
    }
}

}
