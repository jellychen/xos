/**
 * @file v.cc
 * @brief Constrain the single-column brush library to an independent scroll view.
 */

#include "v.h"
#include "m.h"
#include "../layout/v.h"
#include "../scroll-pane/v.h"
#include "../brush-button/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include "components/ui/backend/key-event.h"
#include "components/ui/view/controller/basic/text-field.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Constrain the single-column brush library to an independent scroll view.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node BrushRail(const State& state, const Dispatch& send) {
    /*
     * SVG stamps remain in the scroll content, never in the document viewport.
     */
    auto brushes = Build::Column().Gap(kBrushGap).Padding(kBrushGap);
    brushes.Children(
        At(kBrushGap, kBrushGap + BrushTop(BrushSlot(state.brush_)), kBrushButton, kBrushButton)
            .Id("brush-active")
            .Background(kBlue)
            .Radius(kBrushButton * .5f)
            .Attr("box-shadow", "inset 0 1px 0 #25ffffff"));
    /*
     * Keep the primary tool mounted so releasing Shift restores its exact
     * selection without scrolling a long brush library.
     */
    brushes.Children(At(kBrushGap, kBrushGap + BrushTop(BrushSlot(0)), kBrushButton, kBrushButton)
                         .Id("brush-smooth-preview")
                         .Background(Tone("#70d5ba", "#167c69"))
                         .Radius(kBrushButton * .5f)
                         .Attr("opacity", 0));
    for (const int index : kBrushOrder) {
        if (std::binary_search(kGroupStarts.begin(), kGroupStarts.end(), BrushSlot(index))) {
            brushes.Children(Build::Column()
                                 .Width(kBrushButton)
                                 .Height(kBrushGap)
                                 .Attr("align-items", "center")
                                 .Attr("justify-content", "center")
                                 .Children(Build::Column().Width(20).Height(1).Background(
                                     Tone("#38ffffff", "#24000000"))));
        }
        brushes.Children(
            BrushButton(index, "@brush" + std::to_string(index), send, index == state.brush_)
                .Id("sculpt-brush-" + std::to_string(index))
                .Enabled(index != 17 || !state.HasSculptLevels())
                .IconSize(28)
                .Radius(kBrushButton * .5f)
                .Width(kBrushButton)
                .Height(kBrushButton));
    }
    /*
     * Reserve a transparent, separate gutter for the overlay thumb. A 36-point
     * button remains centered with four points of padding on either side.
     */
    constexpr float kBody   = kBrushButton + 2 * kBrushGap;
    constexpr float kGutter = 12;
    return Build::Column()
        .Height("100%")
        .Width(kBody + kGutter)
        .Children(
            At(0, 0, kBody, 0).Height("100%").Background(Tone("#202124", "#fcfcfd")).Radius(9),
            Row(0)
                .Height(kShelfHeight)
                .PaddingHorizontal(4)
                .Children(
                    RailButton(
                        "grid3x3", "@browseBrushes", Bind(send, Command::BRUSH_LIBRARY, 0), false)
                        .Id("brush-library")
                        .Width(kBrushButton)
                        .Height(32)
                        .Radius(6)
                        .Attr("button-color", kField)),
            ScrollPane("brushes")
                .Grow(1)
                .Attr("flex-basis", 0)
                .Width("100%")
                .Children(std::move(brushes)));
}

namespace {
constexpr int kPage = 15;
constexpr std::array
    kTabs{"@brushBuild", "@brushRefine", "@brushMove", "@brushUtils", "@brushPaint", "@brushSim"};

int Group(int id) {
    return std::upper_bound(kGroupStarts.begin(), kGroupStarts.end(), BrushSlot(id)) -
           kGroupStarts.begin();
}

std::string Fold(std::string_view text) {
    std::string value;
    for (char c : text) {
        if (c != ' ' && c != '-' && c != '_') {
            value += c >= 'A' && c <= 'Z' ? char(c + 32) : c;
        }
    }
    return value;
}
}

BrushShelf::BrushShelf(Dispatch send) : send_(std::move(send)) {
    SetSize("100%", "100%");
    SetAttribute("position", "absolute");
    SetAttribute("left", "0");
    SetAttribute("top", "0");
    SetZIndex(1101);
    SetAuxiliaryDragEnabled(true);
    SetPointerHandler([this](const UI::PointerEvent& e) {
        if (e.type_ == UI::PointerEvent::Type::UP && !card_.contains(e.x_, e.y_)) {
            Close();
        }
        if (e.type_ == UI::PointerEvent::Type::CANCEL) {
            Close();
        }
        return true;
    });
    SetVisible(false);
}

void BrushShelf::Validate(const State& state, SkRect canvas) {
    if (frame_ && (canvas_ != canvas || !state.SculptSurface() || state.menu_ != Menu::NONE ||
                   active_ != state.brush_ || levels_ != state.HasSculptLevels())) {
        Close();
    }
}

void BrushShelf::Close() {
    if (!frame_) {
        return;
    }
    SetVisible(false);
    search_->SetOnTextChanged({});
    search_.reset();
    if (list_) {
        static_cast<void>(RemoveChild(*list_));
    }
    list_.reset();
    static_cast<void>(RemoveChild(*frame_));
    frame_.reset();
}

void BrushShelf::Choose(int id) {
    if (!frame_ || (levels_ && id == 17)) {
        return;
    }
    Close();
    if (id != active_) {
        send_(Command::BRUSH, id);
    }
}

void BrushShelf::Open(const State& state, SkRect canvas, SkPoint pointer) {
    if (frame_) {
        return;
    }
    const float width = std::min(600.f, canvas.width() - 16), height = 336;
    if (width < 360 || canvas.height() < height + 16) {
        return;
    }
    if (!canvas.contains(pointer.x(), pointer.y())) {
        pointer = {canvas.centerX(), canvas.centerY()};
    }
    const float x =
        std::clamp(pointer.x() - width * .5f, canvas.left() + 8, canvas.right() - width - 8);
    const float y =
        std::clamp(pointer.y() - height * .5f, canvas.top() + 8, canvas.bottom() - height - 8);
    canvas_   = canvas;
    card_     = SkRect::MakeXYWH(x, y, width, height);
    active_   = state.brush_;
    levels_   = state.HasSculptLevels();
    auto card = At(x, y, width, height)
                    .Padding(12)
                    .Radius(12)
                    .Background(kPanel)
                    .Attr("box-shadow", "0 6px 22px #55000000")
                    .Attr("border-color", Tone("#45454b", "#c7cbd1"))
                    .Attr("border-width", 1)
                    .Children(Row(8).Height(32).Children(
                        Icon("search", 16),
                        Build::Input(Translate("@brushFind"))
                            .Id("brush-find")
                            .Grow(1)
                            .Attr("text-color", kText)
                            .Attr("max-length", 80)
                            .Attr("border-width", 0)
                            .Attr("outline-width", .5f)
                            .FontSize(kBodySize)
                            .Height(30)
                            .Background(kField)
                            .Attr("focus-background", kField)
                            .Radius(6)
                            .PaddingHorizontal(8),
                        Glyph("close", "Esc", [this] { Close(); }).Width(28).Height(28)));
    auto       row    = Row(5).Height(32);
    const bool recent = std::ranges::any_of(
        state.recent_brushes_, [this](int id) { return id >= 0 && !(levels_ && id == 17); });
    if (recent) {
        row.Children(Label("@recentBrushes", kCaptionSize, kMuted));
    } else {
        row.Children(Label(
            "F  " + Translate("@radius") + "    ⇧ F  " + Translate("@strength"),
            kCaptionSize,
            kMuted));
    }
    for (int id : state.recent_brushes_) {
        if (id >= 0 && !(levels_ && id == 17)) {
            row.Children(
                BrushButton(
                    id, "@brush" + std::to_string(id), [this](Command, int i) { Choose(i); }, false)
                    .Id("shelf-recent-" + std::to_string(id))
                    .IconSize(23)
                    .Width(30)
                    .Height(30));
        }
    }
    row.Children(Space(), Label("↑ ↓   ↵    Esc", kCaptionSize, kMuted));
    card.Children(Build::Column()
                      .Attr("position", "absolute")
                      .Attr("left", 12)
                      .Attr("bottom", 6)
                      .Width(width - 24)
                      .Height(32)
                      .Children(std::move(row)));
    std::string error;
    auto view = std::dynamic_pointer_cast<UI::ElementGroup>(UI::BuildLayout(card, {}, error));
    if (!view) {
        return;
    }
    auto search = std::dynamic_pointer_cast<UI::TextField>(view->FindViewById("brush-find"));
    if (!search || !AddChild(view)) {
        return;
    }
    frame_  = std::move(view);
    search_ = std::move(search);
    search_->SetOnTextChanged([this](UI::TextField& field) {
        if (!field.HasMarkedText()) {
            Filter(field.GetText(), Group(active_));
        }
    });
    SetVisible(true);
    Filter({}, Group(active_));
    search_->RequestFocus();
}

void BrushShelf::Filter(std::string query, int group) {
    const auto needle = Fold(query);
    group_            = needle.empty() ? group : -1;
    matches_.clear();
    cursor_ = 0;
    for (int id : kBrushOrder) {
        if (levels_ && id == 17) {
            continue;
        }
        if (needle.empty()) {
            if (Group(id) != group) {
                continue;
            }
            if (id == active_) {
                cursor_ = int(matches_.size());
            }
        } else {
            const auto english = TS::Sculpter::kPresets[size_t(kBrushes[id])].name_;
            if (Fold(Translate("@brush" + std::to_string(id))).find(needle) == std::string::npos &&
                Fold(english).find(needle) == std::string::npos) {
                continue;
            }
        }
        matches_.push_back(id);
    }
    Refresh();
}

void BrushShelf::Refresh() {
    const float w      = card_.width() - 24;
    const int   start  = cursor_ / kPage * kPage;
    const int   rows   = (std::min(kPage, int(matches_.size()) - start) + 2) / 3;
    const float height = 116.f + 44.f * rows;
    if (height != card_.height()) {
        card_ = SkRect::MakeXYWH(card_.x(), card_.y(), card_.width(), height);
        frame_->SetHeight(height);
    }
    auto content = At(card_.x() + 12, card_.y() + 53, w, 32.f + 44.f * rows).Gap(6);
    auto tabs    = Row(3).Height(30);
    if (group_ >= 0) {
        for (int i = 0; i < int(kTabs.size()); ++i) {
            tabs.Children(Button(
                              kTabs[i],
                              [this, i] {
                                  Filter({}, i);
                                  search_->RequestFocus();
                              },
                              {},
                              group_ == i ? kBlue : kField)
                              .Id("shelf-tab-" + std::to_string(i))
                              .PaddingHorizontal(2)
                              .Width((w - 15) / 6));
        }
    } else {
        tabs.Children(
            Label(matches_.empty() ? "@brushNone" : "@brushMatches", kBodySize, kMuted),
            Label(std::to_string(matches_.size()), kBodySize, kText),
            Space());
        if (matches_.size() > kPage) {
            for (int dir : {-1, 1}) {
                const int dest = (cursor_ / kPage + dir) * kPage;
                tabs.Children(Glyph(
                                  dir < 0 ? "chevron-left" : "chevron-right",
                                  dir < 0 ? "PgUp" : "PgDn",
                                  [this, dest] {
                                      cursor_ = dest;
                                      Refresh();
                                      search_->RequestFocus();
                                  })
                                  .Enabled(dest >= 0 && dest < int(matches_.size()))
                                  .Width(32));
            }
        }
    }
    content.Children(std::move(tabs));
    for (int i = start; i < std::min(start + kPage, int(matches_.size())); i += 3) {
        auto row = Row(3).Height(38);
        for (int j = i; j < std::min(i + 3, int(matches_.size())); ++j) {
            const int id = matches_[j];
            row.Children(NamedBrush(
                             id, [this, id] { Choose(id); }, cursor_ == j)
                             .Id("shelf-brush-" + std::to_string(id))
                             .Width((w - 6) / 3));
        }
        content.Children(std::move(row));
    }
    std::string error;
    auto        view = UI::BuildLayout(content, {}, error);
    if (!view) {
        return;
    }
    if (list_) {
        static_cast<void>(RemoveChild(*list_));
    }
    list_ = view;
    static_cast<void>(AddChild(view));
}

bool BrushShelf::HandleKey(const UI::KeyEvent& key) {
    if (!key.pressed_ || !search_ || search_->HasMarkedText()) {
        return false;
    }
    const auto k = key.symbol_;
    if (k == 27 || k == 0xff1b) {
        Close();
        return true;
    }
    if (k == 13 || k == 0xff0d || k == 0xff8d) {
        if (!matches_.empty()) {
            Choose(matches_[cursor_]);
        }
        return true;
    }
    int delta = 0;
    if (k == 0xff52 || k == 0xf700) {
        delta = -1;
    }
    if (k == 0xff54 || k == 0xf701) {
        delta = 1;
    }
    if (k == 0xff55 || k == 0xf72c) {
        delta = -kPage;
    }
    if (k == 0xff56 || k == 0xf72d) {
        delta = kPage;
    }
    if (!delta) {
        return false;
    }
    if (!matches_.empty()) {
        cursor_ = std::clamp(cursor_ + delta, 0, int(matches_.size()) - 1);
        Refresh();
    }
    return true;
}
}
