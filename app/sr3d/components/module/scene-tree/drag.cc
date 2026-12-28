/**
 * @file drag.cc
 * @brief Pointer-locked drag preview, spring-loaded folders and edge scrolling.
 */
#include "v.h"
#include "../scene-cell/v.h"
#include "../layout/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {
constexpr float kChipHeight = 26;

/** @brief Fade only transient decoration. The pointer and its hit target never lag. */
void Appear(UI::Element& item, bool animate) {
    if (animate) {
        item.SetOpacity(.25f);
        if (!item.Animate().Opacity(1).Ease(UI::Easing::EaseOut()).Duration(90).Play()) {
            item.SetOpacity(1);
        }
    }
}
}

void SceneTreeView::BeginDrag() {
    FinishFold();
    const int i = Locate(pressed_);
    if (i < 0) {
        return;
    }
    previous_       = 0;
    dragging_       = true;
    moving_         = selection_.contains(pressed_) ? selection_ : std::set<SceneId>{pressed_};
    const auto& row = RowAt(i);
    if (!selection_.contains(pressed_)) {
        // Show exactly what will move without modifying the document on a cancelled drag.
        list_->RefreshItems(0, visible_.size());
    }
    subtree_depth_ = 0;
    chip_above_    = false;
    // A normal leaf drag needs no scan. Store blocked preorder ranges densely for groups.
    if (moving_.size() > 1 || row.entry_.kind_ == SceneKind::FOLDER) {
        blocked_.resize(model_.rows_.size());
        int         depth = -1;
        std::size_t index = 0;
        for (const auto& item : std::as_const(model_.rows_)) {
            const auto& entry = item.entry_;
            if (entry.depth_ <= depth) {
                depth = -1;
            }
            if (depth < 0 && moving_.contains(entry.id_)) {
                depth = entry.depth_;
            }
            if (depth >= 0) {
                subtree_depth_  = std::max(subtree_depth_, entry.depth_ - depth);
                blocked_[index] = true;
            }
            ++index;
        }
    }
    const auto width = std::min(178.f, width_ - 12);
    chip_width_      = width;
    auto chip        = At(0, 0, width, kChipHeight)
                    .Id("scene-drag")
                    .Radius(7)
                    .Attr("z-index", 3)
                    .Background(Tone("#191a1e", "#f8fafd"))
                    .Attr("box-shadow", "0 3px 8px #66000000, inset 0 0 0 0.5px #63ffffff")
                    .PaddingHorizontal(9)
                    .Attr("justify-content", "center")
                    .Children(Row(6).Children(
                        Icon(row.icon_, 13),
                        Build::Text(row.title_)
                            .Attr("flex-shrink", 1)
                            .Attr("max-width", moving_.size() > 1 ? 102 : 136)
                            .Attr("min-width", 0)
                            .Attr("text-overflow", "ellipsis")
                            .Attr("text-vertical-align", "ink-center")
                            .Attr("wrap", false)
                            .Color(kText)
                            .Height(20)
                            .FontSize(kBodySize),
                        Build::If(moving_.size() > 1, [&] {
                            return Label(std::to_string(moving_.size()), 11, kText, "center")
                                .PaddingHorizontal(5)
                                .Height(17)
                                .Radius(6)
                                .Background(kBlue);
                        })));
    std::string error;
    ghost_ = UI::BuildLayout(chip, {}, error);
    if (ghost_) {
        ghost_->SetAttribute("width", "auto");
        ghost_->Layout(SkSize::Make(YGUndefined, kChipHeight));
        chip_width_ = std::min(width, std::max(90.f, ghost_->GetBounds().width() + 2));
        ghost_->SetSize(std::to_string(chip_width_), std::to_string(kChipHeight));
        AddChild(ghost_);
        Invalidate();
        Appear(*ghost_, model_.animate_);
    }
    tick_ = Clock::now();
    SetFrameUpdatesEnabled(true);
}

void SceneTreeView::Track() {
    const float y      = point_.y();
    const float height = GetBounds().height();
    if (ghost_) {
        const float x = std::clamp(point_.x() + 13, 6.f, std::max(6.f, width_ - chip_width_ - 6));
        // Leave a dead band so dragging along a boundary never flips the chip repeatedly.
        const auto room = height - y - kChipHeight;
        if (room < 17 && y >= kChipHeight + 16) {
            chip_above_ = true;
        } else if (room > 27 || y < kChipHeight + 12) {
            chip_above_ = false;
        }
        const float top = chip_above_ ? y - kChipHeight - 16 : y + 16;
        ghost_->SetTransform(SkMatrix::Translate(x, std::max(0.f, top)));
    }
    const int   i   = y >= 0 ? Hit(y) : -2;
    const auto* row = i >= 0 ? &RowAt(i) : nullptr;
    const auto  id  = row ? row->entry_.id_ : 0;
    bool valid = point_.x() >= 0 && point_.x() < width_ && y >= -kSceneRootHeight && y < height &&
                 (i < 0 || (blocked_.empty() ? id != pressed_ : !blocked_[visible_[i]]));
    SceneDrop placement = SceneDrop::INSIDE;
    if (row && !row->helper_) {
        const float fraction = (y + list_->GetScrollOffset()) / kSceneRowHeight - i;
        const bool  inside   = row->entry_.kind_ == SceneKind::FOLDER && fraction >= .22f &&
                            (fraction <= .78f || ((row->entry_.expanded_ || opened_.contains(id)) &&
                                                  i + 1 < int(visible_.size()) &&
                                                  RowAt(i + 1).entry_.depth_ > row->entry_.depth_));
        valid &= row->entry_.depth_ + int(inside) + subtree_depth_ <= SceneOutline::kMaxDepth;
        if (!inside) {
            placement = fraction < .5f ? SceneDrop::BEFORE : SceneDrop::AFTER;
        }
    }
    if (drop_ != i || target_ != id || placement_ != placement || valid != valid_) {
        const bool sameGap =
            valid && valid_ && target_ && id && drop_ >= 0 && drop_ < int(visible_.size()) &&
            placement != SceneDrop::INSIDE && placement_ != SceneDrop::INSIDE &&
            drop_ + int(placement_ == SceneDrop::AFTER) == i + int(placement == SceneDrop::AFTER) &&
            RowAt(drop_).entry_.depth_ == row->entry_.depth_;
        drop_      = i;
        target_    = id;
        placement_ = placement;
        valid_     = valid;
        hovered_   = valid && placement == SceneDrop::INSIDE ? id : 0;
        dwell_     = Clock::now();
        if (!sameGap) {
            ShowDrop();
        }
    }
}

void SceneTreeView::ShowDrop() {
    if (marker_) {
        static_cast<void>(RemoveChild(*marker_));
        marker_.reset();
    }
    if (ghost_) {
        ghost_->SetOpacity(valid_ ? 1.f : .55f);
    }
    const bool root = valid_ && drop_ == -2;
    if (auto header = collection_.lock()) {
        header->SetAttribute(
            "hover-background", root ? Tone("#27476b", "#dee9f9") : Tone("#0cffffff", "#10243d5a"));
        header->SetBackground(root ? PaintTone(0xff27476b, 0xffdaeaff) : SK_ColorTRANSPARENT);
    }
    if (!valid_ || root) {
        ShiftNeighbors(-1);
        return;
    }
    const bool folder = target_ && placement_ == SceneDrop::INSIDE;
    const int  gap    = drop_ + int(placement_ == SceneDrop::AFTER);
    ShiftNeighbors(folder || drop_ < 0 ? -1 : gap);
    const auto  depth = target_ ? RowAt(drop_).entry_.depth_ : 0;
    const float x     = SceneBranch::Body(depth, width_);
    const float w     = width_ - x - kSceneInset;
    const float top =
        drop_ < 0
            ? (point_.y() < 0 ? 1
                              : visible_.size() * kSceneRowHeight - float(list_->GetScrollOffset()))
            : drop_ * kSceneRowHeight - float(list_->GetScrollOffset());
    const float y = std::clamp(
        top + (placement_ == SceneDrop::AFTER ? kSceneRowHeight : 0),
        1.f,
        std::max(1.f, GetBounds().height() - 2));
    auto marker =
        folder
            ? At(x, top + 1, w, kSceneRowHeight - 2)
                  .Radius(6)
                  .Background("#30328dff")
                  .Attr("box-shadow", "inset 0 0 0 1px #b074baff")
            : At(x, y - 3, w, 6)
                  .Children(
                      At(2, 2.25f, w - 2, 1.5f).Radius(.75f).Background(Tone("#60a7ff", "#155eb4")),
                      At(0, .5f, 5, 5).Radius(2.5f).Background(Tone("#9bccff", "#155eb4")));
    std::string error;
    marker_ = UI::BuildLayout(marker, {}, error);
    if (marker_) {
        AddChild(marker_);
        Appear(*marker_, model_.animate_);
    }
}

/** @brief Open a small gap around a boundary without displacing hit testing or scrolling. */
void SceneTreeView::ShiftNeighbors(int gap) {
    const auto slide = [&](UI::Element& body, float dy) {
        if (!model_.animate_ ||
            !body.Animate().Move(0, dy).Ease(UI::Easing::EaseOut()).Duration(105).Play()) {
            body.SetTransform(SkMatrix::Translate(0, dy));
        }
    };
    for (const auto& ref : displaced_) {
        if (const auto item = ref.lock()) {
            slide(*item, 0);
        }
    }
    displaced_.clear();
    if (gap < 0) {
        return;
    }
    for (int i : {gap - 1, gap}) {
        if (i < 0 || i >= int(visible_.size())) {
            continue;
        }
        auto body = list_->FindViewById("scene-item-" + std::to_string(RowAt(i).entry_.id_));
        if (body) {
            displaced_.push_back(body);
            slide(*body, i == gap ? 2.f : -2.f);
        }
    }
}

/** @brief Settle the moved item in its final parent, respecting reduced motion. */
void SceneTreeView::Land() {
    const auto id = std::exchange(landing_, 0);
    if (!model_.animate_) {
        return;
    }
    auto body = list_->FindViewById("scene-item-" + std::to_string(id));
    if (body) {
        body->SetOpacity(.65f);
        body->SetTransform(SkMatrix::Translate(landing_offset_ == 0 ? -7.f : 0.f, landing_offset_));
        if (!body->Animate()
                 .Move(0, 0)
                 .Opacity(1)
                 .Ease(UI::Easing::EaseOut())
                 .Duration(150)
                 .Play()) {
            body->SetTransform(SkMatrix::I());
            body->SetOpacity(1);
        }
    }
}

void SceneTreeView::StopDrag(bool commit) {
    if (auto header = collection_.lock()) {
        header->SetAttribute("hover-background", Tone("#0cffffff", "#10243d5a"));
        header->SetBackground(SK_ColorTRANSPARENT);
    }
    ShiftNeighbors(-1);
    if (commit && valid_ && dragging_) {
        cursor_ = anchor_ = pressed_;
        refocus_          = true;
        const auto start  = Locate(pressed_);
        landing_offset_   = placement_ == SceneDrop::INSIDE ? 0 : start < drop_ ? -6.f : 6.f;
        if (events_->TryPost(SceneRequest{Kind::MOVE, target_, moving_, {}, placement_})) {
            landing_ = pressed_;
            SetFrameUpdatesEnabled(true);
        }
    }
    for (auto* overlay : {&marker_, &ghost_}) {
        if (*overlay) {
            static_cast<void>(RemoveChild(**overlay));
            overlay->reset();
        }
    }
    const bool restore = dragging_ && !selection_.contains(pressed_);
    dragging_ = valid_ = false;
    pressed_ = target_ = hovered_ = 0;
    drop_                         = -1;
    moving_.clear();
    blocked_.clear();
    if (!opened_.empty()) {
        opened_.clear();
        Rebuild();
    } else if (restore) {
        list_->RefreshItems(0, visible_.size());
    }
    Invalidate();
}

/**
 * @brief Drive disclosure and scrolling from one monotonic clock.
 * @param now Current UI frame time.
 * @return True while another frame is needed.
 */
bool SceneTreeView::OnFrame(Clock::time_point now) {
    if (fold_) {
        /*
         * Shorten a reversal in proportion to the distance left. The polynomial
         * starts promptly, then approaches the stop with zero speed and acceleration.
         */
        const float target   = fold_->opening_ ? 1.f : 0.f;
        const float duration = .1f + .1f * std::abs(target - fold_->from_);
        const float elapsed  = std::chrono::duration<float>(now - fold_->start_).count();
        const float t        = std::clamp(elapsed / duration, 0.f, 1.f);
        const float tail     = 1.f - t;
        fold_->fraction_ = std::lerp(target, fold_->from_, tail * tail * tail * (1.f + 2.f * t));
        if (t >= 1 || GetWindowAppearance().reduced_motion_) {
            FinishFold();
        } else {
            DisplayFold();
        }
    }
    if (!fold_ && pending_ && GetBounds().height() > 0) {
        ScrollPending();
    }
    if (landing_) {
        Land();
    }
    if (scrolling_) {
        const auto phase =
            std::clamp(std::chrono::duration<double>(now - start_).count() / .145, 0., 1.);
        const auto tail = 1. - phase;
        list_->ScrollTo(destination_ + (from_ - destination_) * tail * tail * tail);
        scrolling_ = phase < 1;
    }
    if (dragging_) {
        const auto elapsed =
            std::clamp(std::chrono::duration<double>(now - tick_).count(), 0., .04);
        tick_            = now;
        const float h    = GetBounds().height();
        const float y    = point_.y();
        const float band = std::min(24.f, h * .28f);
        if (band > 0 && y >= 0 && point_.x() >= 0 && point_.x() < width_) {
            const float speed = std::clamp((y - h + band) / band, 0.f, 1.f) -
                                std::clamp((band - y) / band, 0.f, 1.f);
            const auto offset = list_->GetScrollOffset();
            if (speed != 0) {
                list_->ScrollTo(offset + 510 * speed * std::abs(speed) * elapsed);
                if (offset != list_->GetScrollOffset()) {
                    const auto old = marker_;
                    Track();
                    if (marker_ && old == marker_) {
                        const float dy = float(offset - list_->GetScrollOffset());
                        marker_->SetTransform(
                            SkMatrix::Translate(0, marker_->GetTransform().getTranslateY() + dy));
                    }
                }
            }
        }
        if (hovered_ && drop_ >= 0 && now - dwell_ > std::chrono::milliseconds(450) &&
            !RowAt(drop_).entry_.expanded_ && opened_.insert(hovered_).second) {
            Rebuild();
            Track();
            ShowDrop();
        }
    }
    const bool running = dragging_ || scrolling_ || fold_.has_value();
    if (!running) {
        SetFrameUpdatesEnabled(false);
    }
    return running;
}
}
