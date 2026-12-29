/**
 * @file overlay.cc
 * @brief Inline naming, a searchable document switcher and explicit unsaved-close choices.
 */
#include "v.h"
#include "../layout/v.h"
#include "../icon/v.h"
#include "../base/mesh-count.h"
#include "../scene-layer/v.h"
#include "components/ui/view/controller/basic/image.h"
#include "../label/v.h"
#include "../button/v.h"
#include "../scroll-pane/v.h"
#include "components/ui/backend/key-event.h"
#include "components/ui/view/controller/container/scroll-view.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
namespace {
using Kind = TabIntent::Kind;

std::string Fold(std::string text) {
    for (auto& c : text) {
        if (c >= 'A' && c <= 'Z') {
            c = char(c - 'A' + 'a');
        }
    }
    return text;
}

Node Entry(Key placeholder) {
    return Build::Input(Translate(placeholder))
        .Id("tab-editor")
        .Attr("accessibility-label", Translate(placeholder))
        .Attr("text-color", Tone("#ffffff", "#212733"))
        .Attr("accent-color", Tone("#82b6ff", "#155eb4"))
        .Attr("outline-width", .5f)
        .Attr("border-width", 0)
        .Attr("max-length", 180)
        .FontSize(kBodySize)
        .Radius(6)
        .Background(Tone("#161618", "#ffffff"))
        .Attr("focus-background", Tone("#161618", "#ffffff"))
        .PaddingHorizontal(7)
        .Height(27);
}

Node Panel() {
    return Build::Column().Padding(10).Gap(7).Radius(12).Background(Tone("#262629", "#ffffff")).Attr(
        "box-shadow", Tone("0 12px 26px -4px #90000000, inset 0 0 0 0.5px #60ffffff",
             "0 10px 24px -4px #38223145, inset 0 0 0 0.5px #3324374b"));
}

Click Request(const std::shared_ptr<WindowEvents>& events, Kind kind, TabId id = 0) {
    return [events, kind, id] { static_cast<void>(events->TryPost(TabIntent{kind, id})); };
}

constexpr float kPreviewWidth = 256;

/**
 * @brief Preserve camera framing, including both halves of a repair comparison.
 * @param frame Last completed viewport images for this document.
 * @return A single, clipped display surface for the card.
 */
Node PreviewCanvas(const ViewportPreview& frame) {
    constexpr float inner = kPreviewWidth - 14;
    const float     pane  = frame.comparison_ ? inner / 2 : inner;
    const float     height =
        std::clamp(pane * frame.primary_->height() / frame.primary_->width(), 118.f, 168.f);
    auto row = Row(0)
                   .Width(inner)
                   .Height(height)
                   .Radius(9)
                   .Attr("box-shadow", "0 0.5px 0 #16ffffff, 0 -0.5px 0 #99000000")
                   .Attr("clip-to-outline", true)
                   .Background(Tone("#101010", "#f9fafb"));
    for (const auto& image : {frame.primary_, frame.comparison_}) {
        if (!image) {
            continue;
        }
        row.Children(Build::Column().Width(pane).Height(height).Children(
            SceneLayer("backdrop", 0, 0, pane, height).Opacity(CurrentPalette().light_ ? .12f : .72f),
            Build::View("ImageView")
                .Width(pane)
                .Height(height)
                .OnCreate<UI::ImageView>([image](UI::ImageView& view) {
                    view.SetImage(image);
                    view.SetFit(UI::ImageView::Fit::CONTAIN);
                })));
    }
    return row;
}

/**
 * @brief Identify a background page without activating it or attaching a second renderer.
 * @param tab Metadata and last presented frame from the same document.
 * @param left Horizontal anchor in window points.
 * @return Non-interactive declaration, with a text fallback before the first frame.
 */
Node PreviewCard(const TabCaption& tab, float left) {
    auto header = Row(7)
                      .PaddingHorizontal(6)
                      .Attr("min-height", 26)
                      .Children(Build::Text(tab.name_)
                                    .FontSize(13)
                                    .Color(Tone("#f5f5f7", "#202329"))
                                    .Grow(1)
                                    .Attr("flex-basis", 0)
                                    .Attr("wrap", true)
                                    .Attr("text-vertical-align", "ink-center"));
    if (tab.dirty_) {
        header.Children(Build::Column().Width(6).Height(6).Radius(3).Background(Tone("#65a8ff", "#155eb4")));
    }
    auto card = Build::Column()
                    .Id("tab-preview")
                    .Attr("position", "absolute")
                    .Attr("top", kTabHeight + 6)
                    .Attr("left", left)
                    .Width(kPreviewWidth)
                    .Radius(15)
                    .Padding(7)
                    .Gap(5)
                    .Background(Tone("#101011", "#ffffff"))
                    .Attr(
                        "box-shadow",
                        Tone("inset 0 0.5px 0 #36ffffff, inset 0 0 0 0.5px #24ffffff, "
                             "inset 0 13px 26px -13px #14ffffff, "
                             "0 1px 4px 0 #8c000000, 0 12px 24px -5px #a8000000",
                             "inset 0 0 0 0.5px #3324374b, 0 1px 3px #20172a41, "
                             "0 10px 24px -4px #38223145"))
                    .Children(std::move(header));
    if (tab.preview_.primary_) {
        card.Children(PreviewCanvas(tab.preview_));
    }
    auto footer = Row(6).Height(23).PaddingHorizontal(6).Children(
        Icon(tab.icon_, 13).Opacity(.8f),
        Label(tab.mode_, kCaptionSize, Tone("#d6d6da", "#424b56")).Attr("text-vertical-align", "ink-center"),
        Space());
    if (tab.triangles_) {
        footer.Children(Label(
                            MeshCount(tab.triangles_) + " " + Translate("@triangles"),
                            kCaptionSize,
                            kMuted,
                            "right")
                            .Attr("text-vertical-align", "ink-center"));
    }
    card.Children(std::move(footer));
    return card;
}

Node Shield(const std::shared_ptr<WindowEvents>& events) {
    return Build::Column()
        .Attr("position", "absolute")
        .Width("100%")
        .Height("100%")
        .Children(Build::Button("")
                      .Width("100%")
                      .Height("100%")
                      .Attr("position", "absolute")
                      .Attr("button-color", "transparent")
                      .Attr("raised", false)
                      .Attr("focusable", false)
                      .Attr("focus-ring-width", 0)
                      .OnClick(Request(events, Kind::CANCEL)));
}
}

void TabsView::HideTip() {
    if (hovered_) {
        hovered_ = 0;
        SetAnimationLoop({});
        Invalidate();
    }
    if (tooltip_) {
        if (auto* parent = dynamic_cast<UI::ElementGroup*>(tooltip_->GetParent())) {
            static_cast<void>(parent->RemoveChild(*tooltip_));
        }
        tooltip_.reset();
    }
}

/**
 * @brief Wait for deliberate hover, then track neighbouring cards without a second delay.
 * @param phase Pointer routing phase in this window.
 * @param event Window-local pointer sample.
 */
void TabsView::Hover(UI::Window::PointerPhase phase, const UI::PointerEvent& event) {
    using Type = UI::PointerEvent::Type;
    if (pressed_ || incoming_ || overlay_ || phase == UI::Window::PointerPhase::LEAVE ||
        event.type_ != Type::MOVE) {
        HideTip();
        return;
    }
    const int  index = layout_.HitTab(event.x_, event.y_);
    const auto id =
        index < 0 || list_.items_[index].id_ == list_.active_ ? TabId{} : list_.items_[index].id_;
    if (id == hovered_) {
        return;
    }
    const bool tracking = bool(tooltip_);
    HideTip();
    if (!id) {
        return;
    }
    hovered_ = id;
    Invalidate();
    if (tracking) {
        RevealTip();
        return;
    }
    /*
     * The new card is a sibling inserted during this strip's frame callback.
     * Keep this clock alive through the reveal so the first paint never stalls
     * on a translucent frame when the rest of the window is idle.
     */
    SetAnimationLoop([this](double seconds) {
        constexpr double delay = .30;
        if (seconds < delay) {
            return;
        }
        if (!tooltip_) {
            RevealTip();
        }
        if (!tooltip_ || !animate_) {
            SetAnimationLoop({});
            return;
        }
        const float t         = float(std::min(1., (seconds - delay) / .145));
        const float remaining = (1 - t) * (1 - t) * (1 - t);
        tooltip_->SetOpacity(1.f - .72f * remaining);
        tooltip_->SetTransform(SkMatrix::Translate(0, -4 * remaining));
        if (t >= 1) {
            SetAnimationLoop({});
        }
    });
}

void TabsView::RevealTip() {
    const int index = Index(hovered_);
    auto*     root  = dynamic_cast<UI::ElementGroup*>(GetParent());
    if (index < 0 || !root || overlay_ || pressed_) {
        return;
    }
    const auto& tab = list_.items_[index];
    if (tab.id_ == list_.active_) {
        return;
    }
    const float center = layout_.Left(index) + layout_.Width(index) * .5f;
    const float left =
        std::clamp(center - kPreviewWidth * .5f, 12.f, std::max(12.f, width_ - kPreviewWidth - 12));
    std::string error;
    tooltip_ = UI::BuildLayout(PreviewCard(tab, left), {}, error);
    if (!tooltip_) {
        return;
    }
    root->AddChild(tooltip_);
}

void TabsView::Display(Node node) {
    auto* root = dynamic_cast<UI::ElementGroup*>(GetParent());
    if (!root) {
        return;
    }
    std::string error;
    overlay_ = UI::BuildLayout(node, {}, error);
    if (overlay_) {
        root->AddChild(overlay_);
    }
}

void TabsView::Dismiss() {
    HideTip();
    editing_ = confirm_ = 0;
    matches_.clear();
    editor_.reset();
    if (overlay_) {
        if (auto* parent = dynamic_cast<UI::ElementGroup*>(overlay_->GetParent())) {
            static_cast<void>(parent->RemoveChild(*overlay_));
        }
        overlay_.reset();
    }
}

void TabsView::Rename(TabId id) {
    const int index = Index(id);
    if (index < 0) {
        return;
    }
    Dismiss();
    editing_                = id;
    const auto& name        = list_.items_[index].name_;
    const float editorWidth = std::max(180.f, layout_.width_ - 10);
    Display(At(std::min(layout_.Left(index) + 5, width_ - editorWidth - 10), 12, editorWidth, 27)
                .Children(Entry("@tabRename").Width("100%")));
    auto* root = dynamic_cast<UI::ElementGroup*>(GetParent());
    if (!root || !overlay_) {
        Dismiss();
        return;
    }
    editor_ = std::dynamic_pointer_cast<UI::TextField>(root->FindViewById("tab-editor"));
    if (!editor_) {
        Dismiss();
        return;
    }
    static_cast<void>(editor_->SetText(name));
    editor_->SetSelection(0, name.size());
    auto weak = std::weak_ptr<TabsView>(std::static_pointer_cast<TabsView>(shared_from_this()));
    editor_->AddEventListener("blur", [weak](UI::ViewEvent&) {
        if (auto view = weak.lock()) {
            view->Commit(true);
        }
    });
    editor_->AddEventListener("key-command", [weak](UI::ViewEvent& event) {
        const auto key  = std::get_if<UI::TextCommand>(&event.GetValue());
        auto       view = weak.lock();
        if (!view || !view->editor_ || view->editor_->HasMarkedText() || !key) {
            return;
        }
        if (*key == UI::TextCommand::ENTER || *key == UI::TextCommand::ESCAPE) {
            event.PreventDefault();
            view->Commit(*key == UI::TextCommand::ENTER);
        }
    });
    editor_->RequestFocus();
}

void TabsView::Commit(bool accept) {
    if (!editing_ || !editor_) {
        return;
    }
    auto name = editor_->GetText();
    name.erase(0, name.find_first_not_of(" \t\r\n"));
    name.erase(name.find_last_not_of(" \t\r\n") + 1);
    const auto id = editing_;
    Dismiss();
    if (accept && !name.empty()) {
        static_cast<void>(events_->TryPost(TabIntent{Kind::RENAME, id, {}, std::move(name)}));
    }
}

void TabsView::Confirm(TabId id) {
    const int index = Index(id);
    if (index < 0) {
        return;
    }
    Dismiss();
    confirm_   = id;
    auto panel = Panel().Width(420).Padding(18).Gap(12).Children(
        Label("@tabConfirm", kDialogTitleSize),
        Build::Text(list_.items_[index].name_)
            .FontSize(kBodySize)
            .Color(kMuted)
            .Height(22)
            .Attr("wrap", false)
            .Attr("text-overflow", "ellipsis"),
        Row(8).Children(
            Button("@tabDiscard", Request(events_, Kind::DISCARD, id), "close", kField)
                .Id("tab-discard"),
            Space(),
            Button("@cancel", Request(events_, Kind::CANCEL), "undo2", kField),
            Button("@projectSave", Request(events_, Kind::SAVE, id), "save", kBlue)));
    Display(Shield(events_)
                .Background("#65000000")
                .Center()
                .Children(Fade(std::move(panel), animate_)));
}

void TabsView::ShowList(bool canTransfer) {
    Dismiss();
    const auto count = int(list_.items_.size());
    auto       menu =
        Panel()
            .Attr("position", "absolute")
            .Attr("top", kTabHeight)
            .Attr("right", TabActionRight(client_, 0))
            .Width(302)
            .Children(
                Row(8).Children(
                    Label("@tabAll", kHeadingSize),
                    Space(),
                    Label(std::to_string(count), kCaptionSize, kMuted)),
                Entry("@search").Width("100%"),
                ScrollPane("tab-results").Height(std::min(9, count) * 32),
                Build::If(count > 1 || canTransfer, [&] {
                    auto commands = Build::Column().Gap(2).Children(
                        Build::Column().Height(1).Background(Tone("#39393d", "#bbc1ca")));
                    if (count > 1) {
                        commands.Children(Button(
                                              "@tabDetach",
                                              Request(events_, Kind::DETACH, list_.active_),
                                              "maximize")
                                              .Id("tab-detach"));
                    }
                    if (canTransfer) {
                        commands.Children(Button(
                                              "@tabTransfer",
                                              Request(events_, Kind::TRANSFER, list_.active_),
                                              "chevron-right")
                                              .Id("tab-transfer"));
                    }
                    return commands;
                }));
    Display(Shield(events_).Children(Fade(std::move(menu), animate_)));
    auto* root = dynamic_cast<UI::ElementGroup*>(GetParent());
    if (!root || !overlay_) {
        Dismiss();
        return;
    }
    editor_ = std::dynamic_pointer_cast<UI::TextField>(root->FindViewById("tab-editor"));
    if (!editor_) {
        Dismiss();
        return;
    }
    match_ = std::max(Index(list_.active_), 0);
    Filter({});
    auto weak = std::weak_ptr<TabsView>(std::static_pointer_cast<TabsView>(shared_from_this()));
    editor_->AddEventListener("key-command", [weak](UI::ViewEvent& event) {
        auto       view = weak.lock();
        const auto key  = std::get_if<UI::TextCommand>(&event.GetValue());
        if (!view || !view->editor_ || view->editor_->HasMarkedText() || !key) {
            return;
        }
        using KeyCommand  = UI::TextCommand;
        const auto symbol = *key == KeyCommand::ENTER    ? 13u
                            : *key == KeyCommand::ESCAPE ? 27u
                            : *key == KeyCommand::UP     ? 0xff52u
                            : *key == KeyCommand::DOWN   ? 0xff54u
                                                         : 0u;
        if (symbol && view->Shortcut({.symbol_ = symbol, .pressed_ = true})) {
            event.PreventDefault();
        }
    });
    editor_->SetOnTextChanged([weak](UI::TextField& field) {
        if (auto view = weak.lock()) {
            view->match_ = 0;
            view->Filter(field.GetText());
        }
    });
    editor_->RequestFocus();
}

void TabsView::Filter(std::string query) {
    auto* root = dynamic_cast<UI::ElementGroup*>(GetParent());
    if (!root) {
        return;
    }
    auto pane = std::dynamic_pointer_cast<UI::ScrollView>(root->FindViewById("tab-results"));
    if (!pane) {
        return;
    }
    matches_.clear();
    query     = Fold(std::move(query));
    auto rows = Build::Column().Width("100%");
    for (const auto& item : list_.items_) {
        if (!query.empty() && Fold(item.name_).find(query) == std::string::npos) {
            continue;
        }
        const bool selected = int(matches_.size()) == match_;
        matches_.push_back(item.id_);
        auto entry = Button(
                         "",
                         Request(events_, Kind::SELECT, item.id_),
                         item.id_ == list_.active_ ? "check" : "file-box",
                         selected ? kBlue : "transparent")
                         .Attr("text", item.name_)
                         .Attr("accessibility-label", item.name_)
                         .Attr("text-align", "left")
                         .Attr("hover-border-color", "transparent")
                         .Attr("text-overflow", "ellipsis")
                         .Grow(1)
                         .Attr("flex-basis", 0)
                         .IconSize(14);
        rows.Children(Row(4).Height(32).Children(
            std::move(entry),
            Glyph("close", "@close", Request(events_, Kind::CLOSE, item.id_))
                .Width(24)
                .Height(24)
                .IconSize(10)
                .Attr("hover-border-color", "transparent")));
    }
    if (matches_.empty()) {
        rows.Children(Label("@tabNone", kBodySize, kMuted, "center"));
    }
    std::string error;
    auto        next = UI::BuildLayout(rows, {}, error);
    if (!next) {
        return;
    }
    if (!pane->GetChildren().empty()) {
        static_cast<void>(pane->RemoveChild(*pane->GetChildren().front()));
    }
    pane->EditLayout([this](YGNodeRef node) {
        YGNodeStyleSetHeight(node, 32.f * std::clamp(int(matches_.size()), 1, 9));
    });
    pane->AddChild(next);
    pane->ScrollTo(std::max(0, match_ - 4) * 32.f);
}

bool TabsView::Shortcut(const UI::KeyEvent& key, bool reserveNumber) {
    if (!key.pressed_) {
        return false;
    }
    const auto k        = key.symbol_;
    const bool escape   = k == 27 || k == 0xff1b;
    const bool enter    = k == 13 || k == 0xff0d || k == 0xff8d;
    const bool modifier = (key.super_ || key.control_) && !key.alt_;
    if (editor_ && editor_->HasMarkedText()) {
        return false;
    }
    if (editing_) {
        if (escape || enter) {
            Commit(enter);
            return true;
        }
        return false;
    }
    if (overlay_) {
        if (escape) {
            return events_->TryPost(TabIntent{Kind::CANCEL});
        }
        if (confirm_) {
            return !enter && k != 9 && k != 0xff09;
        }
        if (enter) {
            return matches_.empty() || events_->TryPost(TabIntent{Kind::SELECT, matches_[match_]});
        }
        if ((k == 0xff52 || k == 0xff54 || k == 0xf700 || k == 0xf701) && !matches_.empty()) {
            int direction = (k == 0xff52 || k == 0xf700) ? -1 : 1;
            match_        = std::clamp(match_ + direction, 0, int(matches_.size()) - 1);
            Filter(editor_->GetText());
            return true;
        }
        return false;
    }
    if (escape && pressed_) {
        CancelDrag();
        return true;
    }
    if (!modifier || pressed_) {
        return false;
    }
    if (k == 9 || k == 0xff09 || k == 0xfe20) {
        Step(key.shift_ ? -1 : 1);
        return true;
    }
    if (k == 't' || k == 'T' || k == 'n' || k == 'N') {
        return events_->TryPost(TabIntent{Kind::NEW});
    }
    if (k == 'w' || k == 'W') {
        return events_->TryPost(TabIntent{Kind::CLOSE, list_.active_});
    }
    if ((k == 'a' || k == 'A') && key.shift_) {
        return events_->TryPost(TabIntent{Kind::LIST});
    }
    if (!reserveNumber && k >= '1' && k <= '9' && !list_.items_.empty()) {
        const auto index = k == '9' ? list_.items_.size() - 1 : k - '1';
        if (index < list_.items_.size()) {
            return events_->TryPost(TabIntent{Kind::SELECT, list_.items_[index].id_});
        }
    }
    return false;
}
}
