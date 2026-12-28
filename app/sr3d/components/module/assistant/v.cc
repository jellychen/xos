/**
 * @file v.cc
 * @brief Native chat overlay, dock and compact launcher for one Sr3D document.
 */

#include "v.h"
#include "../base/state.h"
#include "../button/v.h"
#include "../form-field/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../scroll-pane/v.h"
#include "../toggle-cell/v.h"
#include "components/file-selector/file-selector.h"
#include "components/ui/intl/localization-manager.h"
#include "components/ui/view/controller/ext/markdown-view.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkRRect.h"
#include "components/ui/view/controller/basic/text-field.h"
#include "components/ui/view/controller/container/scroll-view.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>

namespace XOS::Sr3d::Detail {
namespace {
using Action = AssistantAction;
using Ai::Tool;

/**
 * @brief Build a compact keyboard-accessible action with an SVG icon.
 * @param id Stable identifier within this document.
 * @param icon Bundled SVG resource name.
 * @param title Translation key for the accessible button name.
 * @param click Action copied into the control.
 * @param active Whether to use the selected appearance.
 * @return Owned button declaration.
 */
Node HeaderButton(Key id, Key icon, Key title, const Click& click, bool active = false) {
    return Glyph(icon, title, click, active)
        .Id(id)
        .Width(26)
        .Height(26)
        .IconSize(15)
        .Radius(6)
        .Attr("raised", false);
}

/**
 * @brief Present untrusted literal text with native line wrapping.
 * @param text Borrowed UTF-8 content.
 * @param color Text color from the active palette.
 * @return Owned text declaration.
 */
Node Paragraph(Key text, Key color) {
    return Build::Text(text)
        .FontSize(kBodySize)
        .Color(color)
        .Attr("wrap", true)
        .Height("auto")
        .Attr("flex-shrink", 1);
}

/**
 * @brief Display selectable Markdown without a file or network image resolver.
 * @param text Borrowed UTF-8 content.
 * @return Native document declaration with a plain text fallback.
 */
Node Markdown(Key text) {
    /*
     * Use the native selector and shaping implementation without resolving remote URLs.
     */
    auto              document = std::make_shared<UI::MarkdownView>();
    UI::MarkdownStyle style;
    style.body_size_     = kHeadingSize;
    style.paragraph_gap_ = 6;
    if (!CurrentPalette().light_) {
        style.body_color_      = 0xffededee;
        style.link_color_      = 0xff86bcff;
        style.code_color_      = 0xffbfdaff;
        style.code_background_ = 0xff34363b;
        style.marker_color_    = 0xffb4b5bc;
        style.rule_color_      = 0xff454549;
    }
    if (!document->SetMarkdownStyle(std::move(style)) || !document->SetMarkdown(text)) {
        return Paragraph(text, kText);
    }
    return Build::Column().OnCreate<UI::ElementGroup>(
        [document](UI::ElementGroup& slot) { slot.AddChild(document); });
}

/**
 * @brief Fit a retained raster inside rounded preview bounds.
 * @param image Reference with a validated preview.
 * @param width Preview width in logical points.
 * @param height Preview height in logical points.
 * @return Canvas declaration retaining only the thumbnail.
 */
Node Thumbnail(const Ai::Attachment& image, float width, float height) {
    return Build::Canvas([preview = image.thumbnail_](SkCanvas& canvas, const SkRect& rect) {
               const auto target = SkRect::Make(preview->dimensions());
               const auto matrix = SkMatrix::RectToRect(target, rect, SkMatrix::kCenter_ScaleToFit);
               const auto destination = matrix.mapRect(target);
               canvas.save();
               canvas.clipRRect(SkRRect::MakeRectXY(destination, 5, 5), true);
               canvas.drawImageRect(
                   preview, destination, SkSamplingOptions(SkFilterMode::kLinear), nullptr);
               canvas.restore();
           })
        .Width(width)
        .Height(height)
        .Attr("accessibility-label", Translate("@aiImage"));
}

}

/**
 * @brief Create a document-scoped panel and subscribe to its own event bus.
 * @param events Document event bus, borrowed weakly for asynchronous delivery.
 */
AssistantView::AssistantView(const std::shared_ptr<WindowEvents>& events)
    : events_(events), session_(events, Translate) {
    SetAttribute("id", "assistant");
    SetAttribute("position", "absolute");
    SetVisible(false);

    /*
     * Swallow unused panel space so a press or wheel cannot reach the canvas underneath.
     */
    SetPointerHandler([](const UI::PointerEvent&) { return true; });
    changes_ = events->Subscribe<Ai::ThreadChanged>(
        [this](const Ai::ThreadChanged& event) { PresentThread(event.thread_); });
    actions_ = events->Subscribe<Action>([this](Action action) { Change(action); });
}

/**
 * @brief Borrow the current view for control callbacks.
 * @return Weak reference that cannot keep a closed document alive.
 */
std::weak_ptr<AssistantView> AssistantView::Weak() {
    return std::static_pointer_cast<AssistantView>(shared_from_this());
}

/**
 * @brief Post a presentation request after the current control callback.
 * @param action Requested change of placement or visibility.
 * @return Deferred callback with a weak document reference.
 */
Click AssistantView::Switch(Action action) const {
    return [channel = events_, action] {
        if (const auto events = channel.lock()) {
            static_cast<void>(events->TryPost(action));
        }
    };
}

/**
 * @brief Apply a presentation request while retaining the last expanded placement.
 * @param action Requested change of placement or visibility.
 */
void AssistantView::Change(Action action) {
    Remember();
    grip_.reset();

    /*
     * Compare placement and visibility separately so repeated actions do not reset the editor.
     */
    const auto before = model_.Placement();
    const bool shown  = Open();
    model_.Change(action);
    if (shown == Open() && before == model_.Placement()) {
        return;
    }
    refresh_ = true;
    if (!Open()) {
        SetVisible(false);
        settings_         = false;
        session_.Editor() = {};
        if (panel_) {
            static_cast<void>(RemoveChild(*panel_));
            panel_.reset();
            feed_.reset();
        }
    }
    if (const auto events = events_.lock()) {
        events->Publish(AssistantChanged{});
    }
    if (Open() && model_.Placement() != Mode::COLLAPSED) {
        if (auto input = FindViewById("ai-input")) {
            input->RequestFocus();
        }
    }
}

/**
 * @brief Refresh scene counts and reconcile layout, language and appearance.
 * @param size Native client dimensions in logical points.
 * @param canvas Visible viewport in client coordinates.
 * @param state Current scene statistics and navigation availability.
 */
void AssistantView::Arrange(SkSize size, SkRect canvas, const State& state) {
    session_.SetScene(
        state.objects_.size(),
        state.selected_objects_.size(),
        state.triangles_,
        CanOrbit(state.page_) && state.menu_ == Menu::NONE);
    if (!Open()) {
        return;
    }
    size_   = size;
    canvas_ = canvas;
    motion_ = state.animate_ && !GetWindowAppearance().reduced_motion_;
    Position();

    /*
     * Retain native text composition until a presentation, palette or locale change.
     */
    const auto locale = UI::LocalizationManager::GetInstance().GetLocale();
    if (refresh_ || light_ != CurrentPalette().light_ || locale_ != locale) {
        if (!refresh_) {
            Remember();
        }
        locale_ = locale;
        light_  = CurrentPalette().light_;
        Mount();
    }
}

/**
 * @brief Update the absolute panel bounds only when the rectangle changes.
 */
void AssistantView::Position() {
    /*
     * Avoid invalidating the inspector and canvas when only scene counts change.
     */
    const auto next = model_.Bounds(size_, canvas_);
    if (rect_ == next) {
        return;
    }
    rect_ = next;
    EditLayout([next](YGNodeRef node) {
        YGNodeStyleSetPosition(node, YGEdgeLeft, next.left());
        YGNodeStyleSetPosition(node, YGEdgeTop, next.top());
        YGNodeStyleSetWidth(node, next.width());
        YGNodeStyleSetHeight(node, next.height());
    });
}

/**
 * @brief Move the floating panel without rebuilding its input field.
 * @param event Pointer sample in panel coordinates.
 * @return True if the gesture is consumed by the title bar.
 */
bool AssistantView::Drag(const UI::PointerEvent& event) {
    using Type = UI::PointerEvent::Type;
    if (model_.Placement() != Mode::FLOATING) {
        return false;
    }
    if (event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::PRIMARY) {
        grip_ = SkPoint::Make(event.x_, event.y_);
        return true;
    }
    if (!grip_ || event.type_ == Type::SCROLL) {
        return false;
    }
    if (event.type_ == Type::MOVE) {
        const auto origin = GetBounds();
        model_.Move(SkPoint::Make(
            std::round(origin.left() + event.x_ - grip_->x()),
            std::round(origin.top() + event.y_ - grip_->y())));
        Position();
    } else if (event.type_ == Type::CANCEL || event.type_ == Type::UP) {
        grip_.reset();
    }
    return true;
}

/**
 * @brief Build the title, drag surface and conversation controls.
 * @return Owned header declaration.
 */
Node AssistantView::Header() {
    /*
     * Only the flexible title region participates in dragging. Buttons retain their own hits.
     */
    const bool floating = model_.Placement() == Mode::FLOATING;
    const auto weak     = Weak();
    auto       title    = Row(7)
                     .Id("ai-grip")
                     .Grow(1)
                     .Attr("flex-basis", 0)
                     .Height(36)
                     .Children(Icon("ai-spark", 17), Label("Sr3D AI", kHeadingSize, kText));
    if (floating) {
        title.OnCreate<UI::Element>([weak](UI::Element& bar) {
            bar.SetCursorStyle("grab");
            bar.SetPointerHandler([weak](const UI::PointerEvent& event) {
                const auto view = weak.lock();
                return view && view->Drag(event);
            });
        });
    }
    return Row(1).Height(44).PaddingHorizontal(10).Children(
        std::move(title),
        HeaderButton(
            "ai-history",
            "ai-history",
            "@aiHistory",
            [weak] {
                if (auto view = weak.lock()) {
                    view->Remember();
                    view->settings_         = false;
                    view->session_.Editor() = {};
                    view->history_          = !view->history_;
                    view->Mount();
                }
            }),
        HeaderButton(
            "ai-new",
            "ai-new",
            "@aiNew",
            [weak] {
                if (auto view = weak.lock()) {
                    view->StartChat();
                }
            }),
        floating ? HeaderButton("ai-dock", "panel-right", "@aiDock", Switch(Action::DOCK))
                 : HeaderButton("ai-float", "ai-float", "@aiFloat", Switch(Action::FLOAT)),
        HeaderButton("ai-collapse", "minus", "@aiCollapse", Switch(Action::COLLAPSE)),
        HeaderButton("ai-close", "close", "@close", Switch(Action::CLOSE)).IconSize(12));
}

/**
 * @brief Build the compact launcher with direct placement shortcuts.
 * @return Owned minimized panel declaration.
 */
Node AssistantView::Capsule() {
    return Row(2)
        .Id("ai-capsule")
        .PaddingHorizontal(5)
        .Height(36)
        .Radius(18)
        .Background(kPanel)
        .Attr("box-shadow", "inset 0 0 0 0.5px #42ffffff, 0 3px 10px #32000000")
        .Children(
            Button(
                session_.Current().Busy() ? "@aiWorking" : "Sr3D AI",
                Switch(Action::RESTORE),
                "ai-spark")
                .Id("ai-restore")
                .Attr("accessibility-label", Translate("@aiRestore"))
                .Grow(1)
                .Radius(14)
                .Height(28),
            Build::Column().Width(1).Height(13).Background(Tone("#48484c", "#c9cdd1")),
            HeaderButton("ai-dock", "panel-right", "@aiDock", Switch(Action::DOCK)),
            HeaderButton("ai-float", "ai-float", "@aiFloat", Switch(Action::FLOAT)));
}

/**
 * @brief Attach a local image only if the initiating document and conversation still match.
 */
void AssistantView::PickImage() {
    Remember();

    /*
     * Native pickers can run a nested event loop. Check the initiating thread on return.
     */
    const auto id   = session_.Current().id_;
    const auto file = FileSelector::SelectFile({
        .extensions_ = {"png", "jpg", "jpeg"},
          .title_ = Translate("@aiImage")
    });
    if (!Open() || session_.Current().id_ != id || !FindViewById("ai-input")) {
        return;
    }
    if (file) {
        session_.Attach(file.GetValue());
    } else if (file.GetError() == std::errc::operation_canceled) {
        return;
    } else {
        session_.RemoveImage();
        session_.Current().image_error_ = "@aiImageError";
    }
    Mount();
    if (auto input = FindViewById("ai-input")) {
        input->RequestFocus();
    }
}

/**
 * @brief Show the pending thumbnail or localized validation feedback.
 * @return Owned preview declaration with a remove action.
 */
Node AssistantView::Reference() {
    /*
     * Removal is scoped to the current draft, including a rejected reference.
     */
    const auto& thread = session_.Current();
    auto        remove = HeaderButton("ai-remove", "close", "@aiRemove", [weak = Weak()] {
                      if (auto view = weak.lock()) {
                          view->Remember();
                          view->session_.RemoveImage();
                          view->Mount();
                          if (auto input = view->FindViewById("ai-input")) {
                              input->RequestFocus();
                          }
                      }
                  }).IconSize(11);
    if (!thread.image_error_.empty()) {
        return Row(6).Padding(4).Children(
            Paragraph(Translate(thread.image_error_), kText).Grow(1), std::move(remove));
    }

    /*
     * Show original pixel dimensions but retain just the preview in the layout tree.
     */
    const auto& image = *thread.image_;
    const auto  dimensions =
        std::to_string(image.size_.width()) + " × " + std::to_string(image.size_.height());
    return Row(7)
        .Id("ai-preview")
        .Padding(4)
        .Radius(8)
        .Background(Tone("#252527", "#eef1f4"))
        .Children(
            Thumbnail(image, 54, 42),
            Build::Column().Grow(1).Gap(3).Children(
                Label(image.mime_ == "image/png" ? "PNG" : "JPEG", kBodySize, kText),
                Label(dimensions, kCaptionSize, kMuted)),
            std::move(remove));
}

/**
 * @brief Build the draft field, attachment command and send or stop controls.
 * @return Owned composer declaration.
 */
Node AssistantView::Composer() {
    /*
     * Both the Return action and arrow button follow the same validation path.
     */
    const auto weak   = Weak();
    const auto submit = [weak] {
        if (auto view = weak.lock()) {
            view->Submit();
        }
    };

    /*
     * Let the native field manage selection and composition without drawing a second border.
     */
    auto input = FormField("ai-input", "@aiPrompt", "", submit)
                     .Height(46)
                     .PaddingHorizontal(5)
                     .PaddingVertical(5)
                     .FontSize(kHeadingSize)
                     .Attr("max-length", 4096)
                     .Attr("multiline", true)
                     .Attr("outline-width", 0)
                     .Attr("border-width", 0)
                     .Background("transparent")
                     .Attr("hover-background", "transparent")
                     .Attr("focus-background", "transparent");

    /*
     * Leave enough room for the send button even with a long model ID.
     */
    auto provider = Button(
                        session_.Configured() ? session_.Model() : "@aiSettings",
                        [weak] {
                            if (auto view = weak.lock()) {
                                view->ShowSettings(true);
                            }
                        },
                        "settings2")
                        .Id("ai-settings")
                        .IconSize(14)
                        .FontSize(kCaptionSize)
                        .Height(26)
                        .PaddingHorizontal(6)
                        .Attr("flex-shrink", 1)
                        .Attr("accessibility-label", Translate("@aiSettings"))
                        .Attr("text-overflow", "ellipsis");
    return Build::Column().Padding(10).Children(
        Build::Column()
            .Id("ai-composer")
            .Padding(8)
            .Radius(13)
            .Background(Tone("#303034", "#ffffff"))
            .Attr("box-shadow", Tone("inset 0 0 0 0.5px #42ffffff", "inset 0 0 0 1px #d5dce6"))
            .Children(
                Build::If(
                    session_.Current().image_.has_value() ||
                        !session_.Current().image_error_.empty(),
                    [this] { return Reference(); }),
                std::move(input),
                Row(4).Height(30).Children(
                    HeaderButton(
                        "ai-image",
                        "pbr-image",
                        "@aiImage",
                        [weak] {
                            if (auto view = weak.lock()) {
                                view->PickImage();
                            }
                        })
                        .IconSize(17),
                    std::move(provider),
                    Space(),
                    Build::Column().Width(28).Height(28).Children(
                        At(0, 0, 28, 28)
                            .Id("ai-send-slot")
                            .Children(Glyph("ai-send", "@aiSend", submit, true)
                                          .Id("ai-send")
                                          .Width(28)
                                          .Height(28)
                                          .IconSize(16)
                                          .Radius(14)),
                        At(0, 0, 28, 28)
                            .Id("ai-stop-slot")
                            .Children(Glyph(
                                          "ai-stop",
                                          "@aiStop",
                                          [weak] {
                                              if (auto view = weak.lock()) {
                                                  view->session_.Interrupt();
                                              }
                                          },
                                          true)
                                          .Id("ai-stop")
                                          .Width(28)
                                          .Height(28)
                                          .IconSize(16)
                                          .Radius(14))))));
}

/**
 * @brief Capture the text selection and scroll offset before replacing controls.
 */
void AssistantView::Remember() {
    if (settings_) {
        ReadSettings();
        return;
    }
    if (history_ || !panel_) {
        return;
    }

    /*
     * Keep cursor endpoints and scroll offset separate from the message history.
     */
    auto& thread = session_.Current();
    if (const auto field = std::dynamic_pointer_cast<UI::TextField>(FindViewById("ai-input"))) {
        thread.draft_  = field->GetText();
        thread.anchor_ = field->GetSelectionAnchor();
        thread.caret_  = field->GetSelectionCaret();
    }
    if (const auto scroll = std::dynamic_pointer_cast<UI::ScrollView>(feed_)) {
        thread.scroll_ = scroll->GetScrollOffset();
    }
}

/**
 * @brief Rebuild the visible shell while retaining conversation state.
 */
void AssistantView::Mount() {
    /*
     * The collapsed launcher omits all document and credential fields.
     */
    const bool collapsed = model_.Placement() == Mode::COLLAPSED;
    const bool floating  = model_.Placement() == Mode::FLOATING;
    auto       node =
        collapsed
                  ? Capsule()
                  : Build::Column()
                  .Id("ai-panel")
                  .Width("100%")
                  .Height("100%")
                  .Radius(floating ? 15 : kPanelRadius)
                  .Background(floating ? Tone("#202023", "#f7f8fa") : kPanel)
                  .Attr("clip-to-outline", true)
                  .Attr(
                      "box-shadow",
                      floating ? Tone(
                                     "inset 0 0 0 0.7px #52ffffff, 0 8px 24px #42000000",
                                     "inset 0 0 0 0.7px #c4cbd7, 0 8px 24px #24000000")
                                     : "inset 0 0 0 0.5px #12ffffff")
                  .Children(
                      Header(),
                      Divider(),
                      Build::Column().Id("ai-lane").Grow(1).Attr("flex-basis", 0),
                      Build::If(!history_ && !settings_, [this] { return Composer(); }),
                      Build::If(floating, [] {
                          return At(0, 5, 1, 3)
                              .Width("100%")
                              .Center()
                              .Children(Build::Column().Width(32).Height(3).Radius(1.5f).Background(
                                  Tone("#56565b", "#bec5d0")));
                      }));

    /*
     * Retain the previous panel if the replacement layout cannot be constructed.
     */
    std::string error;
    auto        next = UI::BuildLayout(node, {}, error);
    if (!next) {
        std::cerr << "Sr3D assistant layout: " << error << '\n';
        return;
    }
    if (panel_) {
        static_cast<void>(RemoveChild(*panel_));
    }
    panel_ = std::move(next);
    feed_.reset();
    AddChild(panel_);
    SetVisible(true);
    if (refresh_ && motion_) {
        panel_->SetTransform(
            SkMatrix::Translate(!floating && !collapsed ? 6 : 0, floating ? 7 : 0));
        panel_->SetOpacity(.48f);
        if (!panel_->Animate()
                 .Move(0, 0)
                 .Opacity(1)
                 .Ease(UI::Easing::EaseOut())
                 .Duration(155)
                 .Play()) {
            panel_->SetTransform(SkMatrix::I());
            panel_->SetOpacity(1);
        }
    }
    refresh_ = false;
    if (collapsed) {
        return;
    }

    /*
     * Restore draft text before installing the change callback to avoid duplicate updates.
     */
    const auto field = std::dynamic_pointer_cast<UI::TextField>(FindViewById("ai-input"));
    if (field) {
        const auto& thread = session_.Current();
        static_cast<void>(field->SetText(thread.draft_));
        field->SetSelection(thread.anchor_, thread.caret_);
        field->SetOnTextChanged([weak = Weak()](UI::TextField& input) {
            if (auto view = weak.lock()) {
                view->session_.Current().draft_ = input.GetText();
                view->UpdateButton();
            }
        });
    }
    UpdateButton();
    Feed(false);
}

/**
 * @brief Reflect composing and in-flight states without replacing the text editor.
 */
void AssistantView::UpdateButton() {
    /*
     * Overlay the stop control in the same slot so busy state never changes layout.
     */
    const auto& thread = session_.Current();
    if (const auto button = FindViewById("ai-send")) {
        button->SetEnabled(
            !thread.Busy() && thread.image_error_.empty() &&
            (thread.image_ || !Ai::Trim(thread.draft_).empty()));
        FindViewById("ai-send-slot")->SetVisible(!thread.Busy());
        FindViewById("ai-stop-slot")->SetVisible(thread.Busy());
    }
}

/**
 * @brief Refresh the visible conversation without revealing another thread.
 * @param id Stable identifier within this document.
 */
void AssistantView::PresentThread(Ai::Id id) {
    if (id != session_.Current().id_) {
        return;
    }
    session_.Current().scroll_ = std::numeric_limits<float>::max();
    if (!Open() || settings_ || history_) {
        return;
    }
    if (model_.Placement() == Mode::COLLAPSED) {
        Mount();
        return;
    }
    UpdateButton();
    Feed(true);
}

/**
 * @brief Replace just the scrollable lane, keeping the draft and focus intact.
 * @param reveal Whether to scroll to the newly appended item.
 */
void AssistantView::Feed(bool reveal) {
    /*
     * The dock may have been removed while a request was pending.
     */
    auto lane = std::dynamic_pointer_cast<UI::ElementGroup>(FindViewById("ai-lane"));
    if (!lane) {
        return;
    }

    /*
     * Replace the scrollable transcript independently of the active text input.
     */
    auto node = ScrollPane("ai-messages")
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Children(settings_ ? Settings() : Messages());
    std::string error;
    auto        next = UI::BuildLayout(node, {}, error);
    if (!next) {
        std::cerr << "Sr3D assistant thread: " << error << '\n';
        return;
    }
    if (feed_) {
        static_cast<void>(lane->RemoveChild(*feed_));
    }
    feed_ = std::move(next);
    lane->AddChild(feed_);
    if (const auto scroll = std::dynamic_pointer_cast<UI::ScrollView>(feed_)) {
        scroll->ScrollTo(
            history_ || settings_ ? 0
            : reveal              ? std::numeric_limits<float>::max()
                                  : session_.Current().scroll_);
    }
}

/**
 * @brief Expose the three supported local actions before the first message.
 * @return Owned list of local actions.
 */
Node AssistantView::Suggestions() {
    /*
     * Local actions never send the pending prompt or reference to the provider.
     */
    const auto suggestion = [weak = Weak()](Key id, Key icon, Tool tool) {
        return Button(
                   Ai::Session::Caption(tool),
                   [weak, tool] {
                       if (auto view = weak.lock()) {
                           view->Submit(tool);
                       }
                   },
                   icon,
                   Tone("#2d2d30", "#edf0f4"))
            .Id(id)
            .Height(34)
            .Radius(8)
            .IconSize(15)
            .IconGap(9)
            .Attr("text-align", "left")
            .Attr("raised", false);
    };
    return Build::Column().Gap(12).Children(
        Build::Column().Height(22),
        Icon("ai-spark", 26, kBlueFill),
        Label("@aiWelcome", kDisplaySize, kText).Attr("wrap", true).Height("auto"),
        Paragraph(Translate(session_.Configured() ? "@aiConnectedHint" : "@aiHint"), kMuted),
        Build::Column().Gap(6).Children(
            suggestion("ai-stats", "mesh", Tool::STATS),
            suggestion("ai-fit", "frame-all", Tool::FRAME),
            suggestion("ai-reset", "rotate-ccw", Tool::RESET)));
}

/**
 * @brief Render one entry according to its trusted semantic role.
 * @param item Transcript entry borrowed during composition.
 * @return Owned layout description for one transcript item.
 */
Node AssistantView::Message(const Ai::Item& item) {
    using Ai::Kind;
    if (item.kind_ == Kind::USER_MESSAGE) {
        return Build::Column()
            .Attr("align-self", "end")
            .Attr("max-width", "90%")
            .PaddingVertical(8)
            .PaddingHorizontal(12)
            .Radius(12)
            .Background(Tone("#353539", "#e4ecf9"))
            .Gap(6)
            .Children(
                Build::If(
                    item.image_.has_value(), [&item] { return Thumbnail(*item.image_, 128, 88); }),
                Build::If(!item.text_.empty(), [&item] { return Paragraph(item.text_, kText); }));
    }

    /*
     * Bind icons to known roles. The provider cannot supply asset names.
     */
    const auto icon = item.tool_ == Tool::STATS           ? "mesh"
                      : item.tool_ == Tool::FRAME         ? "frame-all"
                      : item.tool_ == Tool::RESET         ? "rotate-ccw"
                      : item.kind_ == Kind::AGENT_MESSAGE ? "ai-spark"
                                                          : "info";
    return Row(8)
        .Attr("align-items", "start")
        .Children(
            Icon(icon, 15),
            Build::Column()
                .Grow(1)
                .Attr("flex-basis", 0)
                .Children(
                    item.kind_ == Kind::AGENT_MESSAGE
                        ? Markdown(item.text_)
                        : Paragraph(item.text_, item.kind_ == Kind::NOTICE ? kMuted : kText)));
}

/**
 * @brief Present either the conversation picker or the active transcript.
 * @return Owned scroll contents.
 */
Node AssistantView::Messages() {
    /*
     * Use one scroll container for either the history picker or the active transcript.
     */
    const auto weak = Weak();
    auto       body = Build::Column().Gap(12).PaddingHorizontal(14).PaddingVertical(16);
    if (history_) {
        body.Children(Row(6).Children(
            Label("@aiHistory", kHeadingSize, kText).Grow(1),
            HeaderButton("ai-back", "chevron-left", "@aiBack", [weak] {
                if (auto view = weak.lock()) {
                    view->Recall(view->session_.Current().id_);
                }
            })));
        bool empty = true;
        for (const auto& thread : session_.Threads()) {
            if (thread.Empty()) {
                continue;
            }
            empty = false;
            body.Children(
                Button(
                    "",
                    [weak, id = thread.id_] {
                        if (auto view = weak.lock()) {
                            view->Recall(id);
                        }
                    },
                    thread.Busy() ? "ai-spark" : "ai-history")
                    .Id("ai-recall-" + std::to_string(thread.id_))
                    .Attr("text", thread.Title().empty() ? Translate("@aiImage") : thread.Title())
                    .Attr("text-align", "left")
                    .Attr("text-overflow", "ellipsis"));
        }
        if (empty) {
            body.Children(Label("@aiNoHistory", kBodySize, kMuted));
        }
        return body;
    }

    /*
     * Render each result once. Call metadata remains available for protocol replay.
     */
    const auto& thread = session_.Current();
    if (thread.turns_.empty()) {
        return body.Children(Suggestions());
    }
    for (const auto& turn : thread.turns_) {
        for (const auto& item : turn.items_) {
            if (item.kind_ != Ai::Kind::TOOL_CALL) {
                body.Children(Message(item).Id("ai-item-" + std::to_string(item.id_)));
            }
        }
        body.Children(Build::Column().Height(2));
    }
    if (thread.Busy()) {
        body.Children(
            Row(7)
                .Id("ai-working")
                .Children(
                    Icon("ai-spark", 16, kBlueFill), Label("@aiThinking", kBodySize, kMuted)));
    }
    return body;
}

/**
 * @brief Save the current draft before opening a new conversation.
 */
void AssistantView::StartChat() {
    Remember();
    session_.Start();
    Recall(session_.Current().id_);
}

/**
 * @brief Restore a saved conversation and return focus to its composer.
 * @param id Stable identifier within this document.
 */
void AssistantView::Recall(Ai::Id id) {
    session_.Resume(id);
    history_          = false;
    settings_         = false;
    session_.Editor() = {};
    Mount();
    if (auto input = FindViewById("ai-input")) {
        input->RequestFocus();
    }
}

/**
 * @brief Send the active draft only after IME composition and configuration are complete.
 * @param local Explicit operation for a suggestion, or NONE for normal input.
 */
void AssistantView::Submit(Ai::Tool local) {
    /*
     * Wait for IME composition to finish before handling Return.
     */
    const auto field = std::dynamic_pointer_cast<UI::TextField>(FindViewById("ai-input"));
    if (!field || field->HasMarkedText() || session_.Current().Busy()) {
        return;
    }

    /*
     * A local suggestion must leave the draft and its reference untouched.
     */
    const auto text =
        local == Tool::NONE ? Ai::Trim(field->GetText()) : Translate(Ai::Session::Caption(local));
    const bool hasImage = local == Tool::NONE && session_.Current().image_.has_value();
    if ((text.empty() && !hasImage) ||
        (local == Tool::NONE && !session_.Current().image_error_.empty())) {
        return;
    }
    if (local == Tool::NONE) {
        if (!session_.Configured()) {
            local = hasImage ? Tool::NONE : session_.Lookup(text);
            if (local == Tool::NONE) {
                ShowSettings(true);
                return;
            }
        }
        static_cast<void>(field->SetText(""));
        session_.Current().draft_.clear();
        session_.Current().caret_ = session_.Current().anchor_ = 0;
    }
    session_.Submit(text, local);
    if (hasImage) {
        Mount();
    }
    if (auto input = FindViewById("ai-input")) {
        input->RequestFocus();
    }
}

/**
 * @brief Switch between the provider form and the conversation.
 * @param visible True to edit settings, false to return to the composer.
 */
void AssistantView::ShowSettings(bool visible) {
    if (visible) {
        Remember();
        auto& editor  = session_.Editor();
        editor.url_   = session_.Address();
        editor.model_ = session_.Model();
        editor.tools_ = session_.Tools();
    } else {
        session_.Editor() = {};
    }
    history_  = false;
    settings_ = visible;
    Mount();
    if (auto field = FindViewById(visible ? "ai-url" : "ai-input")) {
        field->RequestFocus();
    }
}

/**
 * @brief Collect form values locally without serializing or logging credentials.
 */
void AssistantView::ReadSettings() {
    /*
     * Only the settings form can read a credential. The transcript never receives it.
     */
    auto&      editor = session_.Editor();
    const auto read   = [this](Key id, std::string& text) {
        if (auto input = std::dynamic_pointer_cast<UI::TextField>(FindViewById(id))) {
            text = input->GetText();
        }
    };
    read("ai-url", editor.url_);
    read("ai-model", editor.model_);
    read("ai-token", editor.token_);
}

/**
 * @brief Validate edited fields and focus the first invalid control.
 */
void AssistantView::ApplySettings() {
    ReadSettings();

    /*
     * Validation errors keep the editor open with its existing input.
     */
    const auto error = session_.Configure(std::move(session_.Editor()));
    if (error.empty()) {
        ShowSettings(false);
        return;
    }
    if (auto hint = FindViewById("ai-setting-hint")) {
        hint->SetTextContent(Translate(error));
    }

    /*
     * Focus the rejected field so a correction takes one step.
     */
    auto input = FindViewById(
        error == "@aiBadUrl"     ? "ai-url"
        : error == "@aiBadModel" ? "ai-model"
                                 : "ai-token");
    if (input) {
        input->RequestFocus();
    }
}

/**
 * @brief Build connection fields and the optional permission for scene tools.
 * @return Owned settings form using a masked credential field.
 */
Node AssistantView::Settings() {
    /*
     * Use weak actions so the form cannot retain the owning tab.
     */
    const auto weak  = Weak();
    const auto apply = [weak] {
        if (auto view = weak.lock()) {
            view->ApplySettings();
        }
    };
    const auto close = [weak] {
        if (auto view = weak.lock()) {
            view->ShowSettings(false);
        }
    };

    /*
     * Initialize the masked input without copying its value into declarative attributes.
     */
    const auto field = [apply](Key id, Key label, Key hint, Key value, bool password = false) {
        return Build::Column().Gap(4).Children(
            Label(label, kBodySize, kText),
            FormField(id, hint, "", apply)
                .Height(33)
                .PaddingHorizontal(9)
                .Attr("accessibility-label", Translate(label))
                .Attr("input-type", password ? "password" : "text")
                .Attr("max-length", password ? 4096 : 2048)
                .OnCreate<UI::TextField>(
                    [value](UI::TextField& input) { static_cast<void>(input.SetText(value)); }));
    };

    /*
     * Only model and URL have visible defaults. A retained key is represented by a hint.
     */
    const auto& edit     = session_.Editor();
    auto        settings = Build::Column().Gap(10).PaddingHorizontal(14).PaddingVertical(12);
    settings.Children(
        Row(6).Children(
            Icon("settings2", 16),
            Label("@aiSettings", kHeadingSize, kText).Grow(1),
            HeaderButton("ai-back", "chevron-left", "@aiBack", close)),
        field("ai-url", "@aiUrl", "https://api.openai.com/v1", edit.url_),
        field("ai-model", "@aiModel", "@aiModelHint", edit.model_),
        field(
            "ai-token",
            "@aiToken",
            session_.Configured() ? "@aiRetain" : "API key",
            edit.token_,
            true),
        ToggleCell(
            "@aiTools",
            edit.tools_,
            [weak] {
                if (auto view = weak.lock()) {
                    view->ReadSettings();
                    auto& editor  = view->session_.Editor();
                    editor.tools_ = !editor.tools_;
                    view->Feed(false);
                }
            },
            "mesh")
            .Id("ai-allow-tools"),
        Paragraph(Translate("@aiPrivacy"), kMuted).Id("ai-setting-hint"),
        Primary("@aiApply", "check", apply).Id("ai-apply").Height(33));
    if (session_.Configured()) {
        settings.Children(Button(
                              "@aiDisconnect",
                              [weak] {
                                  if (auto view = weak.lock()) {
                                      view->session_.Disconnect();
                                      view->ShowSettings(false);
                                  }
                              },
                              "close")
                              .Id("ai-disconnect")
                              .IconSize(10));
    }
    return settings;
}

}
