/**
 * @file v.cc
 * @brief Adaptive Chrome-style document strip. The active page flows into its tools.
 */
#include "v.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../action-layer/v.h"
#include "../icon/v.h"
#include "../window-buttons/v.h"
#include "../theme-menu/v.h"
#include "app/sr3d/event/action.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkShader.h"
#if __has_include("include/effects/SkGradient.h")
#include "include/effects/SkGradient.h"
#else
#include "include/effects/SkGradientShader.h"
#endif
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {
constexpr float kTop    = 8;
constexpr float kFoot   = 10;
constexpr float kHeight = kTabHeight - kTop;

/*
 * Share the click tolerance in logical points and the rename interval across tab counts.
 */
constexpr float kDragThreshold = 5;
constexpr auto  kRenameDelay   = std::chrono::milliseconds(420);

/**
 * @brief Respond early to a drag and ease into the slot without overshoot.
 * @return Shared easing curve for sorting and release.
 */
const UI::Easing& Glide() {
    static const auto curve =
        UI::Easing::CubicBezier(.2, .78, .26, 1).value_or(UI::Easing::EaseOut());
    return curve;
}

/**
 * @brief Keep the raised surface, reverse corners and label on one movable tab.
 * @param canvas Local tab surface.
 * @param rect Includes ten points at both ends for the curved feet.
 */
void DrawActiveTab(SkCanvas& canvas, const SkRect& rect) {
    const float   x = rect.left() + kFoot, right = rect.right() - kFoot;
    const float   y = rect.top(), base = rect.bottom();
    SkPathBuilder path;
    path.moveTo(x - kFoot, base)
        .cubicTo(x - 4, base, x, base - 4, x, base - kFoot)
        .lineTo(x, y + 11)
        .quadTo(x, y, x + 11, y)
        .lineTo(right - 11, y)
        .quadTo(right, y, right, y + 11)
        .lineTo(right, base - kFoot)
        .cubicTo(right, base - 4, right + 4, base, right + kFoot, base)
        .close();
    SkPaint paint;
    paint.setAntiAlias(true);
    const SkPoint stops[] = {
        {x,    y},
        {x, base}
    };
    const std::array<SkColor, 3> colors{
        PaintTone(0xff353538, 0xffffffff),
        PaintTone(0xff2b2b2e, 0xfffefeff),
        PaintTone(0xff27272a, 0xfffcfcfd)};
#if __has_include("include/effects/SkGradient.h")
    std::array<SkColor4f, 3> linear;
    std::ranges::transform(colors, linear.begin(), SkColor4f::FromColor);
    const SkGradient gradient(SkGradient::Colors(linear, SkTileMode::kClamp), {});
    paint.setShader(SkShaders::LinearGradient(stops, gradient));
#else
    paint.setShader(
        SkGradientShader::MakeLinear(stops, colors.data(), nullptr, 3, SkTileMode::kClamp));
#endif
    paint.setDither(true);
    canvas.drawPath(path.detach(), paint);
    paint.setShader(nullptr);
    SkPathBuilder lip;
    lip.moveTo(x + 1, y + 6)
        .quadTo(x + 3, y + .5f, x + 11, y + .5f)
        .lineTo(right - 11, y + .5f)
        .quadTo(right - 3, y + .5f, right - 1, y + 6);
    paint.setColor(0x2effffff);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(.65f);
    canvas.drawPath(lip.detach(), paint);
}

int Find(const TabList& list, TabId id) {
    const auto found = std::ranges::find(list.items_, id, &TabCaption::id_);
    return found == list.items_.end() ? -1 : int(found - list.items_.begin());
}

// Keep an entire UTF-8 code point for a collapsed named page.
std::string FirstLetter(std::string_view title) {
    size_t end = 1;
    while (end < title.size() && (static_cast<unsigned char>(title[end]) & 0xc0) == 0x80) {
        ++end;
    }
    return std::string(title.substr(0, end));
}

/**
 * @brief Share type metrics and ellipsis handling between the preview and final title.
 * @param name Displayed document name.
 * @param width Available title width.
 * @param color Foreground color for the current state.
 * @return A single, optically centered line.
 */
Node TitleLabel(const std::string& name, float width, Key color) {
    return Build::Text(name)
        .Height(22)
        .Width(width)
        .FontSize(kBodySize)
        .Attr("text-vertical-align", "ink-center")
        .Attr("text-overflow", "ellipsis")
        .Attr("wrap", false)
        .Color(color);
}

Node Caption(const TabCaption& item, float width, bool current) {
    if (item.number_ && width < 108) {
        const auto  suffix = std::to_string(item.number_);
        const float tail   = std::min(width, 8.f * suffix.size() + 3);
        const auto  color  = current ? kText : kMuted;
        return Row(3).Width(width).Children(
            Label("@untitledScene", kBodySize, color)
                .Attr("text-overflow", "ellipsis")
                .Attr("text-vertical-align", "ink-center")
                .Attr("max-width", std::max(0.f, width - tail - 3)),
            TitleLabel(suffix, tail, color));
    }
    return TitleLabel(item.name_, width, current ? kText : kMuted);
}

/**
 * @brief Map a real page to its display slot without changing pointer hit boundaries.
 * @param index Original page index.
 * @param incoming Reserved insertion boundary, if any.
 * @return Visual slot in the projected strip.
 */
int DisplaySlot(int index, std::optional<int> incoming) {
    return index + (incoming && index >= *incoming);
}

/**
 * @brief Recess the pending title into the strip, distinct from the raised current page.
 * @param row Final layout after the incoming page becomes active.
 * @param title Actual document title, including any user rename.
 * @return A non-interactive placeholder aligned with the final tab text.
 */
Node Landing(const TabLayout& row, const std::string& title) {
    const float width = row.Width(row.active_);
    const float inset = std::min(4.f, width * .1f);
    auto        slot  = At(row.Left(row.active_) + inset, kTop + 2, width - 2 * inset, kHeight - 4)
                    .Id("tab-landing")
                    .Attr("z-index", 2)
                    .Radius(9)
                    .Background(Tone("#1b293b", "#dee9f9"))
                    .Attr(
                        "box-shadow",
                        "inset 0 1px 3px #60000000, inset 0 0 0 0.5px #7875acfa,"
                        " 0 0.5px 0 #17ffffff")
                    .Attr("window-drag", false);
    if (width > 36) {
        const float text = width - 2 * inset - 16;
        slot.Children(At(8, 5, text, 22).Children(TitleLabel(title, text, Tone("#b7d6ff", "#155eb4"))));
    }
    return slot;
}

Node Small(Key icon, Key title, const Click& action) {
    return Glyph(icon, title, action)
        .Width(kTabActionSize)
        .Height(kTabActionSize)
        .Radius(8)
        .Attr("hover-border-color", "transparent")
        .Attr("pressed-border-color", "transparent");
}
}

TabsView::TabsView(const std::shared_ptr<UI::Window>& window, std::shared_ptr<WindowEvents> events)
    : window_(window), events_(std::move(events)) {
    animate_ = !window->GetAppearance().reduced_motion_;
    client_  = window->GetAppearance().client_title_bar_required_ && window->HasCaptionButtons();
    SetAttribute("id", "tabs");
    SetAttribute("position", "absolute");
    SetWindowDrag(false);
    SetSize("100%", "43");
}

int TabsView::Index(TabId id) const {
    return Find(list_, id);
}

/**
 * @brief Read the caption already localized by the source window.
 * @param id Document to preview.
 * @return Borrowed caption or an empty view for a closed document.
 */
Key TabsView::Title(TabId id) const {
    const int index = Index(id);
    return index < 0 ? Key{} : Key(list_.items_[index].name_);
}

void TabsView::Present(TabList list, bool force) {
    if (!force && list == list_) {
        return;
    }
    auto before = std::exchange(list_, std::move(list));
    if (width_ > 0) {
        Compose(before, layout_);
    }
}

void TabsView::OnLayout() {
    const auto  window = window_.lock();
    const float inset  = window ? window->GetTitleBarButtonsBounds().right() : 0;
    const float width  = GetBounds().width();
    if (width > 0 && (width != width_ || inset_ != inset)) {
        width_ = width;
        inset_ = inset;
        if (editing_) {
            Commit(true);
        }
        Compose(list_, layout_);
    }
}

void TabsView::Compose(const TabList& before, TabLayout old) {
    /*
     * A change of gesture ownership starts a fresh double-click sequence. Never
     * interrupt a captured multi-tab gesture when it leaves one tab behind.
     */
    const bool changed = before.items_.size() != list_.items_.size();
    if (changed) {
        incoming_.reset();
        incoming_title_.clear();
        previous_ = 0;
    }
    const float left     = inset_ + 90;
    const float trailing = width_ - TabActionRight(client_, 0);

    /*
     * Use the same action strip for layout and hit testing.
     */
    constexpr float kActions = kTabActionCount * kTabActionPitch - kTabActionGap;
    const float     tools    = trailing - kActions;
    const int   active   = Index(list_.active_);
    layout_         = TabLayout::Fit(left, tools - left - 50, int(list_.items_.size()), active);
    const auto send = ActionPublisher(events_);
    const auto request = [events = events_](Kind kind, TabId id = 0) {
        return [events, kind, id] { static_cast<void>(events->TryPost(TabIntent{kind, id})); };
    };
    /*
     * No window-move target may overlap the logical tab lane. This includes
     * the unpainted top inset and tabs compressed to a single tick.
     */
    const float logo    = inset_ + 13;
    const auto  display = incoming_ ? layout_.WithIncoming(*incoming_) : layout_;
    const float plus    = display.Left(display.count_) + 7;
    HideTip();
    auto row =
        At(0, 0, width_, kTabHeight)
            .Children(
                At(plus + 28, 0, std::max(0.f, tools - plus - 28), kTabHeight).WindowDrag(),
                At(inset_, 0, logo - inset_, kTabHeight).WindowDrag(),
                At(logo + 58, 0, left - logo - 58, kTabHeight).WindowDrag(),
                At(logo, 9, 58, 30)
                    .Center()
                    .Children(
                        Icon("wordmark", 46).Height(14),
                        ActionLayer("Sr3D", Bind(send, Command::APP_MENU)).Id("application")),
                At(plus, 11, 28, 28)
                    .Id("tab-new-slot")
                    .Children(Small("plus", "@tabNew", request(Kind::NEW)).Id("tab-new")),
                At(tools, kTabActionTop, kActions, kTabActionSize)
                    .Children(Row(kTabActionGap).Children(
                        Glyph("ai-spark", "@aiAssistant", request(Kind::ASSISTANT, list_.active_),
                              list_.assistant_)
                            .Id("tab-assistant")
                            .Width(kTabActionSize)
                            .Height(kTabActionSize)
                            .Radius(8)
                            .IconSize(17),
                        Small("theme", Translate("@uiTheme") + " · " + Translate(ThemeCaption()),
                              Bind(send, Command::THEME_MENU))
                            .Id("theme"),
                        Small("languages", "@language", Bind(send, Command::LANGUAGE_MENU))
                            .Id("language"),
                        Small("chevron-down", "@tabAll", request(Kind::LIST))
                            .Id("tab-all")
                            .Attr("button-color", Tone("#252527", "#eef0f3"))
                            .IconSize(15))),
                Build::If(client_, [&] {
                    return WindowButtonSlot(width_);
                }));
    if (incoming_) {
        row.Children(Landing(display, incoming_title_));
    }
    for (int i = 0; i < layout_.count_; ++i) {
        const auto& item = list_.items_[i];
        const int   slot = DisplaySlot(i, incoming_);
        const float x = display.Left(slot), w = display.Width(slot);
        const bool  current = item.id_ == list_.active_;
        const auto  suffix  = std::to_string(item.id_);
        if (w < 16) {
            continue;
        }
        const bool mini     = w < 55;
        const bool closable = w >= 94;
        /*
         * Reserve the concave corners inside the moving group's paint bounds.
         * Its content, close button and hit slots keep their logical coordinates.
         */
        const float foot = current ? kFoot : 0;
        auto        tab  = At(x - foot, kTop, w + 2 * foot, kHeight)
                       .Id("tab-" + suffix)
                       .Attr("accessibility-label", item.name_)
                       .Attr("window-drag", false);
        if (current) {
            tab.Attr("z-index", 1)
                .Children(Build::Canvas(DrawActiveTab)
                              .Attr("position", "absolute")
                              .Attr("left", 0)
                              .Attr("top", 0)
                              .Width(w + 2 * foot)
                              .Height(kHeight));
        }
        const float padding = w < 106 ? 5 : 11;
        auto        content =
            At(foot + 1, 2, w - 2, kHeight - 4)
                .Radius(std::min(8.f, w / 4))
                .Attr("hover-background", current || incoming_ ? "transparent" : Tone("#24ffffff", "#20243d5a"))
                .Transition()
                .Center();
        if (mini) {
            const auto ordinal =
                item.number_ ? std::to_string(item.number_) : FirstLetter(item.name_);
            content.Children(Build::Text(ordinal)
                                 .FontSize(w < 25 ? 10 : kCaptionSize)
                                 .Color(kMuted)
                                 .Attr("wrap", false)
                                 .Attr("text-align", "center")
                                 .Attr("text-vertical-align", "ink-center")
                                 .Width(w - 1)
                                 .Height(20));
        } else {
            content.Children(Row(0).Width(w - 2).PaddingHorizontal(padding).Children(
                Caption(item, w - 2 * padding - 2 - (closable ? 22 : 0), current)));
        }
        tab.Children(std::move(content));
        if (i > 0 && !current && i - 1 != active) {
            tab.Children(At(0, 10, 1, 15)
                             .Id("tab-divider-" + suffix)
                             .Opacity(incoming_ == i ? 0 : 1)
                             .Background(Tone("#39393d", "#bbc1ca")));
        }
        if (!closable) {
            if (item.dirty_) {
                tab.Children(At(w / 2 - 1.5f, 28, 3, 3).Radius(1.5f).Background(Tone("#65a8ff", "#155eb4")));
            }
            row.Children(std::move(tab));
            continue;
        }
        auto close = Small("close", "@close", request(Kind::CLOSE, item.id_))
                         .Id("tab-close-" + suffix)
                         .IconSize(10)
                         .Width(20)
                         .Height(20)
                         .Radius(10)
                         .Attr("hover-background", incoming_ ? "transparent" : Tone("#4a4a50", "#d0d6df"));
        if (item.dirty_) {
            tab.Children(
                At(foot + w - (w < 106 ? 16 : 21), 14, 7, 7).Radius(4).Background(Tone("#65a8ff", "#155eb4")));
            close.Opacity(0).Attr("hover-opacity", incoming_ ? 0 : 1);
        } else if (!current) {
            close.Opacity(.65f);
        }
        tab.Children(At(foot + w - (w < 106 ? 23 : 28), 7.5f, 20, 20).Children(std::move(close)));
        row.Children(std::move(tab));
    }
    std::string error;
    auto        next = std::dynamic_pointer_cast<UI::ElementGroup>(UI::BuildLayout(row, {}, error));
    if (!next) {
        return;
    }
    if (client_) {
        if (const auto window = window_.lock()) {
            AttachWindowButtons(*next, *window, send);
        }
    }
    const bool reordered =
        !changed && &before != &list_ &&
        !std::ranges::equal(before.items_, list_.items_, {}, &TabCaption::id_, &TabCaption::id_);
    const bool moving  = incoming_ || preview_origin_ || reordered;
    const auto offsets = moving ? MotionOffsets(before, old, display) : std::vector<float>{};
    preview_origin_    = incoming_;
    if (strip_) {
        static_cast<void>(RemoveChild(*strip_));
    }
    strip_ = std::move(next);
    InsertChild(0, strip_);
    active_card_ = FindViewById("tab-" + std::to_string(list_.active_));
    Invalidate();
    if (dragging_ && pressed_ == list_.active_) {
        /*
         * A narrow background tab expands on activation. Keep the press point
         * under the pointer even when the previous active tab was to its left.
         */
        if (before.active_ != list_.active_ && old.count_ == layout_.count_) {
            grab_ = std::clamp(down_.x() - layout_.Left(active), 0.f, layout_.Width(active));
        }
        marker_.reset();
        return;
    }
    if (moving) {
        SettleRow(offsets);
        return;
    }
    if (layout_.width_ < 24 || !animate_ || !old.count_ || &before == &list_) {
        return;
    }
    for (int i = 0; i < layout_.count_; ++i) {
        const auto  id    = list_.items_[i].id_;
        const int   was   = Find(before, id);
        const bool  fresh = was < 0 || was >= old.count_;
        const float dx    = fresh ? 0 : old.Left(was) - layout_.Left(i);
        const auto  card  = FindViewById("tab-" + std::to_string(id));
        if (!card ||
            (!fresh && std::abs(dx) < .5f && (id != list_.active_ || id == before.active_))) {
            continue;
        }
        card->SetTransform(SkMatrix::Translate(std::clamp(dx, -180.f, 180.f), fresh ? 5 : 0));
        card->SetOpacity(fresh ? .15f : .78f);
        if (!card->Animate()
                 .Move(0, 0)
                 .Opacity(1)
                 .Ease(UI::Easing::EaseOut())
                 .Duration(155)
                 .Play()) {
            card->SetTransform(SkMatrix::I());
            card->SetOpacity(1);
        }
    }
}

/**
 * @brief Keep compressed pages visible on either side of the reserved title.
 * @param canvas Current window surface.
 * @param rect Bounds of this strip.
 */
void TabsView::OnDraw(SkCanvas& canvas, const SkRect& rect) {
    const int index = Index(list_.active_);
    if (index < 0 || !layout_.count_) {
        return;
    }
    const int  source  = marker_ ? Index(pressed_) : -1;
    const auto display = incoming_ ? layout_.WithIncoming(*incoming_) : layout_;
    if (display.width_ < 16) {
        SkPaint tick;
        tick.setAntiAlias(true);
        for (int i = 0; i < layout_.count_; ++i) {
            if (i == index && !incoming_) {
                continue;
            }
            const auto& tab = list_.items_[i];
            const bool  hot = tab.id_ == hovered_ || i == index;
            tick.setColor(hot ? 0xffe5e5ec : tab.dirty_ ? 0xff70abff : 0xff717178);
            const float w      = std::min(hot ? 6.f : 2.f, display.width_ * .58f);
            const float offset = marker_ ? layout_.Shift(i, source, *marker_) : 0;
            canvas.drawRoundRect(
                SkRect::MakeXYWH(
                    rect.left() + display.Left(DisplaySlot(i, incoming_)) + offset +
                        (display.width_ - w) * .5f,
                    rect.top() + (hot ? 12 : 17),
                    w,
                    hot ? 26 : 16),
                w * .4f,
                2,
                tick);
        }
    }
}

/**
 * @brief Read a final index from the stationary layout, independent of temporary transforms.
 * @param x Window-local pointer coordinate.
 * @param id Stable identifier of the captured document.
 * @param previous Last applied document index, even after a reversal.
 * @return Final index after moving the document, or -1 after removal.
 */
int TabsView::SortIndex(float x, TabId id, int previous) const {
    const int index = Index(id);
    if (index < 0) {
        return -1;
    }
    return layout_.Destination(index, x - grab_, previous);
}

/**
 * @brief Slide only neighbours which crossed a midpoint since the last sample.
 * @param next Insertion boundary before removal, or empty to restore the original strip.
 */
void TabsView::ShiftCards(std::optional<int> next) {
    const int source = Index(pressed_);
    if (source < 0 || layout_.width_ < 16 || !strip_) {
        return;
    }
    for (int i = 0; i < layout_.count_; ++i) {
        const float old = marker_ ? layout_.Shift(i, source, *marker_) : 0.f;
        const float dx  = next ? layout_.Shift(i, source, *next) : 0.f;
        if (old == dx) {
            continue;
        }
        Slide("tab-" + std::to_string(list_.items_[i].id_), dx);
    }
}

/**
 * @brief Carry visible positions across release, including partially completed neighbour slides.
 * @param before Original captions in model order.
 * @param old Original hit layout.
 * @param display Projected layout of the new row.
 * @return Per-page transform offsets and the offset for the new-tab control.
 */
std::vector<float> TabsView::MotionOffsets(const TabList& before, TabLayout old, TabLayout display)
    const {
    if (!animate_ || !strip_ || !old.count_ || old.room_ != layout_.room_ ||
        old.left_ != layout_.left_) {
        return {};
    }
    const auto from   = preview_origin_ ? old.WithIncoming(*preview_origin_) : old;
    const auto offset = [this](Key id, float dx) {
        const auto card = FindViewById(id);
        return card ? dx + card->GetTransform().getTranslateX() : 0.f;
    };
    std::vector<float> offsets(layout_.count_ + 1);
    for (int i = 0; i < layout_.count_; ++i) {
        const int slot = DisplaySlot(i, incoming_);
        if (display.Width(slot) < 16) {
            continue;
        }
        const auto  id  = list_.items_[i].id_;
        const int   was = &before == &list_ ? i : Find(before, id);
        const float x   = display.Left(slot);
        if (was >= 0) {
            const auto start = from.Left(DisplaySlot(was, preview_origin_));
            offsets[i]       = offset("tab-" + std::to_string(id), start - x);
        } else if (preview_origin_ && id == list_.active_) {
            offsets[i] = offset("tab-landing", from.Left(*preview_origin_) - x);
        }
    }
    offsets.back() = offset("tab-new-slot", from.Left(from.count_) - display.Left(display.count_));
    return offsets;
}

/**
 * @brief Continue only unfinished slides, preserving the visual order on a quick release.
 * @param offsets Differences between the last painted and final positions.
 */
void TabsView::SettleRow(const std::vector<float>& offsets) {
    if (offsets.empty()) {
        return;
    }
    const auto settle = [this](Key id, float dx) {
        if (const auto card = FindViewById(id)) {
            card->SetTransform(SkMatrix::Translate(dx, 0));
            Slide(id, 0);
        }
    };
    for (int i = 0; i < layout_.count_; ++i) {
        if (std::abs(offsets[i]) >= .5f) {
            settle("tab-" + std::to_string(list_.items_[i].id_), offsets[i]);
        }
    }
    if (std::abs(offsets.back()) >= .5f) {
        settle("tab-new-slot", offsets.back());
    }
}

/**
 * @brief Apply a horizontal transform without disturbing an in-flight opacity transition.
 * @param id Group to move.
 * @param dx Target horizontal offset in points.
 * @param travel Maximum visual travel after a jump, or zero for a normal slide.
 */
void TabsView::Slide(Key id, float dx, float travel) {
    const auto card = FindViewById(id);
    if (!card) {
        return;
    }
    const float residual = card->GetTransform().getTranslateX() - dx;
    if (animate_ && travel > 0 && std::abs(residual) > travel) {
        card->StopAnimations();
        card->SetOpacity(1);
        card->SetTransform(SkMatrix::Translate(dx + std::copysign(travel, residual), 0));
    }
    const float distance = std::abs(dx - card->GetTransform().getTranslateX());
    const int   duration = int(std::clamp(80.f + .24f * distance, 80.f, 125.f));
    if (!animate_ || !card->Animate().Move(dx, 0).Ease(Glide()).Duration(duration).Play()) {
        card->SetTransform(SkMatrix::Translate(dx, 0));
    }
}

/**
 * @brief Keep the same visual groups across midpoints, even when the user reverses rapidly.
 * @param slot New destination boundary.
 */
void TabsView::MovePreview(int slot) {
    const int previous = *incoming_;
    incoming_          = slot;
    const int  origin  = *preview_origin_;
    const auto row     = layout_.WithIncoming(origin);
    /*
     * Moving across several slots in one sample must not sweep the title
     * over unrelated tabs. Keep just the final part of that displacement.
     */
    const float travel = std::abs(slot - previous) > 1 || row.width_ < 16
                             ? std::clamp(row.width_ * .3f, 6.f, 24.f)
                             : 0.f;
    if (row.width_ >= 16) {
        const auto divider = [this](int index, float opacity) {
            if (index < layout_.count_) {
                const auto id = std::to_string(list_.items_[index].id_);
                if (const auto line = FindViewById("tab-divider-" + id)) {
                    line->SetOpacity(opacity);
                }
            }
        };
        divider(previous, 1);
        divider(slot, 0);
        const int end      = std::max(previous, slot);
        const int boundary = slot + (slot > origin);
        for (int i = std::min(previous, slot); i < end; ++i) {
            const int index = DisplaySlot(i, origin);
            Slide(
                "tab-" + std::to_string(list_.items_[i].id_),
                row.Shift(index, origin, boundary),
                travel);
        }
    }
    Slide("tab-landing", (slot - origin) * row.width_, travel);
    Invalidate();
}

/**
 * @brief Fit the strip on arrival and departure. Subsequent motion reuses the same tree.
 * @param slot Insertion boundary in the stationary strip, or empty to restore it.
 * @param title Localized document name.
 */
void TabsView::Preview(std::optional<int> slot, Key title) {
    if (slot == incoming_ && (!slot || title == incoming_title_)) {
        return;
    }
    if (slot && incoming_ && preview_origin_ && title == incoming_title_) {
        MovePreview(*slot);
        return;
    }
    incoming_       = slot;
    incoming_title_ = title;
    Compose(list_, layout_);
    if (animate_ && slot) {
        if (const auto landing = FindViewById("tab-landing")) {
            landing->SetOpacity(.12f);
            if (!landing->Animate().Opacity(1).Ease(UI::Easing::EaseOut()).Duration(120).Play()) {
                landing->SetOpacity(1);
            }
        }
    }
}

/**
 * @brief Slide the actual active card under the cursor without rebuilding the document tree.
 * @param x Pointer position in logical points, or empty when leaving this strip.
 * @param incoming Name of the document being offered by a different window.
 */
void TabsView::MarkDrop(std::optional<float> x, Key incoming) {
    Preview(x && !incoming.empty() ? std::optional<int>(IncomingSlot(*x)) : std::nullopt, incoming);
    const bool         local = dragging_ && pressed_ && pressed_ == list_.active_ && active_card_;
    std::optional<int> next;
    if (x && local && !incoming_) {
        const int   source = layout_.active_;
        const float right  = layout_.Left(layout_.count_) - layout_.Width(source);
        const float left   = std::clamp(*x - grab_, layout_.left_, std::max(layout_.left_, right));
        if (!marker_) {
            active_card_->StopAnimations();
            active_card_->SetOpacity(1);
        }
        active_card_->SetTransform(SkMatrix::Translate(left - layout_.Left(source), 0));
        next = layout_.SortSlot(source, left, marker_.value_or(-1));
    }
    if (next != marker_) {
        ShiftCards(next);
        marker_ = next;
        Invalidate();
    }
}

/**
 * @brief Settle the raised tab into its final slot, preserving the last displayed position.
 * @param x Final window-local pointer position in points.
 */
void TabsView::Settle(float x) {
    if (!active_card_ || !layout_.count_) {
        return;
    }
    const float right = layout_.Left(layout_.count_) - layout_.Width(layout_.active_);
    const float left  = std::clamp(x - grab_, layout_.left_, std::max(layout_.left_, right));
    const float dx    = left - layout_.Left(layout_.active_);
    active_card_->StopAnimations();
    active_card_->SetOpacity(1);
    active_card_->SetTransform(SkMatrix::Translate(dx, 0));
    Slide("tab-" + std::to_string(list_.active_), 0);
}

void TabsView::CancelDrag(bool restore) {
    if (dragging_) {
        if (restore && marker_ && pressed_ == list_.active_ && active_card_) {
            Settle(
                layout_.Left(layout_.active_) + active_card_->GetTransform().getTranslateX() +
                grab_);
        }
        MarkDrop({});
        if (restore) {
            events_->Publish(TabDrag{0, {}});
        }
    }
    pressed_  = 0;
    dragging_ = false;
}

void TabsView::Step(int direction) {
    const int n = int(list_.items_.size());
    if (n > 1) {
        const auto& item = list_.items_[(Index(list_.active_) + direction + n) % n];
        static_cast<void>(events_->TryPost(TabIntent{Kind::SELECT, item.id_}));
    }
}

/**
 * @brief Preserve native movement on desktops that do not publish window positions.
 * @param id Only document in this window at press time.
 * @param point Location in strip points.
 * @return True when this press must bypass document dragging.
 */
bool TabsView::BeginCompositorMove(TabId id, SkPoint point) {
    const auto window = window_.lock();
    if (!window || window->GetDesktopClientBounds() || window->SupportsSurfaceDrag()) {
        return false;
    }
    /*
     * A compositor may keep mouse-up after BeginMove. Recognize a second press
     * before native caption double-click handling, even without that release.
     * Wayland exposes no desktop coordinates, so local distance still applies.
     */
    const auto now = Clock::now();
    if (previous_ == id && now - click_ < kRenameDelay &&
        SkPoint::Distance(point, down_) <= kDragThreshold) {
        previous_ = 0;
        return events_->TryPost(TabIntent{Kind::RENAME, id});
    }
    previous_ = id;
    click_    = now;
    down_     = point;
    return window->BeginMove();
}

/**
 * @brief Decide gesture ownership on press and retain it until release or cancellation.
 * @param event Pointer sample in strip points.
 * @return True if the tab strip consumed this event.
 */
bool TabsView::OnPointer(const UI::PointerEvent& event) {
    using Type       = UI::PointerEvent::Type;
    const auto point = SkPoint::Make(event.x_, event.y_);
    const auto now   = Clock::now();
    if (pressed_ && event.type_ == Type::SCROLL) {
        return true;
    }
    if (event.type_ == Type::SCROLL && layout_.width_ < 196) {
        if (now - scroll_ > std::chrono::milliseconds(160)) {
            wheel_ = 0;
        }
        scroll_ = now;
        wheel_ += std::abs(event.scroll_x_) > std::abs(event.scroll_y_) ? event.scroll_x_
                                                                        : event.scroll_y_;
        if (std::abs(wheel_) >= 24) {
            const int direction = wheel_ > 0 ? 1 : -1;
            wheel_              = 0;
            const int next      = Index(list_.active_) + direction;
            if (next >= 0 && next < int(list_.items_.size())) {
                Step(direction);
            }
        }
        return true;
    }
    if (event.type_ == Type::DOWN && layout_.count_) {
        HideTip();
        const int i = layout_.HitTab(event.x_, event.y_);
        if (i < 0) {
            return false;
        }
        const auto id = list_.items_[i].id_;
        if (event.button_ == UI::PointerEvent::Button::MIDDLE) {
            return events_->TryPost(TabIntent{Kind::CLOSE, id});
        }
        if (event.button_ != UI::PointerEvent::Button::PRIMARY) {
            return false;
        }
        /*
         * Only decide this on DOWN. Detaching one of two tabs leaves a single
         * page in the source while the original document drag is still live.
         */
        if (layout_.count_ == 1 && BeginCompositorMove(id, point)) {
            return true;
        }
        grab_    = event.x_ - layout_.Left(i);
        pressed_ = id;
        down_    = point;
        return true;
    }
    if (!pressed_) {
        return false;
    }
    if (event.type_ == Type::CANCEL) {
        CancelDrag();
        return true;
    }
    if (SkPoint::Distance(point, down_) > kDragThreshold) {
        dragging_ = true;
    }
    if (event.type_ == Type::MOVE && dragging_) {
        events_->Publish(TabDrag{
            pressed_, point, {layout_.left_ + grab_, down_.y()}
        });
    }
    if (event.type_ == Type::UP) {
        const bool twice = previous_ == pressed_ && now - click_ < kRenameDelay;
        const auto kind  = dragging_ ? Kind::DROP : twice ? Kind::RENAME : Kind::SELECT;
        previous_        = kind == Kind::SELECT ? pressed_ : 0;
        click_           = now;
        static_cast<void>(events_->TryPost(TabIntent{
            kind, pressed_, point, {},
               {layout_.left_ + grab_, down_.y()}
        }));
        CancelDrag(false);
    }
    return true;
}
}
