/**
 * @file fold.cc
 * @brief Reveal full-size scene rows with one clipped, viewport-bounded branch.
 */

#include "v.h"
#include "../scene-disclosure/v.h"
#include "app/sr3d/event/scene-extent.h"
#include "include/core/SkPath.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Start a disclosure only for one visible parent in the existing document.
 * @param scene Next immutable projection, including descendants behind folded nodes.
 */
void SceneTreeView::PrepareFold(const SceneChanged& scene) {
    /*
     * Never animate the initial binding, a filter, navigation into another workspace,
     * a structural edit or a spring-loaded drag target.
     */
    if (!scene.animate_ || !model_.animate_ || metadata_update_ || dragging_ || editing_ ||
        GetWindowAppearance().reduced_motion_ || !root_arrow_ ||
        scene.rows_.size() != model_.rows_.size() || scene.render_ != model_.render_) {
        FinishFold();
        return;
    }

    /*
     * A stable preorder lets both frames share one compact interval of siblings.
     * Validate the identities before keeping any old presentation rows.
     */
    const bool root   = scene.expanded_ != model_.expanded_;
    int        parent = -1;
    const bool stable =
        model_.rows_.VisitChanges(scene.rows_, [&](auto i, const auto& old, const auto& next) {
            if (old.entry_.id_ != next.entry_.id_ || old.visible_ != next.visible_ ||
                old.entry_.depth_ != next.entry_.depth_ || old.entry_.kind_ != next.entry_.kind_) {
                return false;
            }
            if (old.entry_.expanded_ != next.entry_.expanded_) {
                if (root || !next.expandable_ || parent >= 0) {
                    return false;
                }
                parent = int(i);
            }
            return true;
        });
    if (!stable || (!root && (parent < 0 || !scene.expanded_)) || visible_.empty()) {
        FinishFold();
        return;
    }

    /*
     * Use the actual painted fraction on reversal, even across inspector remounts.
     */
    const SceneId id    = root ? 0 : scene.rows_[parent].entry_.id_;
    const int     index = root ? -1 : Locate(id);
    if (!root && (index < 0 || !list_->GetRealizedRow(index))) {
        FinishFold();
        return;
    }
    const bool opening = root ? scene.expanded_ : scene.rows_[parent].entry_.expanded_;
    if (!fold_ || fold_->id_ != id) {
        FinishFold();
        fold_.emplace();
        fold_->first_    = index + 1;
        fold_->id_       = id;
        fold_->fraction_ = opening ? 0.f : 1.f;
    }
    fold_->opening_ = opening;
    fold_->from_    = fold_->fraction_;
    fold_->start_   = {};
    scrolling_      = false;
    list_->ScrollTo(list_->GetScrollOffset());

    /*
     * Capture the outgoing children before projection. Incoming children are available
     * in Rebuild once their new ancestor continuation bits have been computed.
     */
    if (id && !opening && !fold_->strip_) {
        StageChildren();
    }
    SetFrameUpdatesEnabled(true);
    Invalidate();
}

/**
 * @brief Realize at most one screen of descendants while siblings remain virtual.
 */
void SceneTreeView::StageChildren() {
    auto&     fold  = *fold_;
    const int first = fold.first_;
    const int depth = RowAt(first - 1).entry_.depth_;
    int       end   = first;
    while (end < int(visible_.size()) && RowAt(end).entry_.depth_ > depth) {
        ++end;
    }
    fold.count_          = end - first;
    const float viewport = std::max(GetBounds().height(), kSceneRowHeight * 8);
    const int   rows     = std::min(fold.count_, int(std::ceil(viewport / kSceneRowHeight)));
    auto        strip    = std::make_shared<UI::ElementGroup>();
    strip->SetAttribute("id", "scene-branch-reveal");
    strip->SetClipToOutline(true);
    strip->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, 0);
        YGNodeStyleSetPosition(node, YGEdgeRight, kSceneInset);
        YGNodeStyleSetPosition(node, YGEdgeTop, 0);
    });

    /*
     * A fixed row pitch keeps text and glyphs at native scale throughout the crop.
     */
    for (int i = 0; i < rows; ++i) {
        auto row = std::make_shared<UI::ElementGroup>();
        row->EditLayout([](YGNodeRef node) {
            YGNodeStyleSetHeight(node, kSceneRowHeight);
            YGNodeStyleSetFlexShrink(node, 0);
        });
        BindRow(*row, first + i);
        const auto& item = RowAt(first + i);
        const auto  id   = item.entry_.id_;
        fold.ink_.emplace_back(
            row->FindViewById("scene-item-" + std::to_string(id)),
            item.expandable_ ? row->FindViewById(ArrowId(id)) : nullptr);
        strip->AddChild(std::move(row));
    }
    fold.strip_ = std::move(strip);
    AddChild(fold.strip_);

    /*
     * Preserve the scroll anchor when replacing a long open branch by a short list.
     */
    if (!fold.opening_) {
        list_->SetEndInset(rows * kSceneRowHeight);
    }
}

/**
 * @brief Map a compact viewport slot back to the target document projection.
 * @param index Zero-based compact list slot.
 * @return Uncompressed index in the visible preorder.
 */
int SceneTreeView::LogicalRow(int index) const {
    return fold_ && fold_->opening_ && index >= fold_->first_ ? index + fold_->count_ : index;
}

/**
 * @brief Move realized siblings, reveal the branch and synchronize the divider.
 */
void SceneTreeView::DisplayFold() {
    auto&       fold     = *fold_;
    const float fraction = fold.fraction_;
    const int   folded   = fold.id_ ? int(visible_.size()) - (fold.opening_ ? fold.count_ : 0) : 0;
    const int   expanded = fold.id_ ? folded + fold.count_ : int(visible_.size());
    constexpr float header = kSectionHeight + kSceneRootHeight + kSceneInset;
    events_->Publish(SceneExtent{
        header + std::min(8, folded) * kSceneRowHeight,
        header + std::min(8, expanded) * kSceneRowHeight,
        fraction});

    /*
     * The root already has a clipped viewport. A manually enlarged panel retains
     * its height, so clip its rows explicitly as well.
     */
    const float opacity = 1.f - (1.f - fraction) * (1.f - fraction);
    if (!fold.strip_) {
        if (const auto parent = std::dynamic_pointer_cast<UI::ElementGroup>(collection_.lock())) {
            if (const auto guide = parent->FindViewById("scene-root-guide")) {
                guide->SetOpacity(opacity);
            }
        }
        list_->SetOpacity(opacity);
        const float height =
            std::max(GetBounds().height(), std::min(8, expanded) * kSceneRowHeight);
        list_->SetClipPath(SkPath::Rect(SkRect::MakeWH(width_, height * fraction)));
        return;
    }

    /*
     * A new viewport can only expose the first screen of a large branch. Snap
     * both sides of the moving seam to the same physical pixel.
     */
    const float scale = std::max(1.f, GetLayoutScale().height());
    const float full  = float(fold.strip_->GetChildren().size()) * kSceneRowHeight;
    const float gap   = std::round(full * fraction * scale) / scale;
    fold.gap_         = gap;
    list_->SetEndInset(gap);
    const float top = float(fold.first_ * double(kSceneRowHeight) - list_->GetScrollOffset());
    fold.strip_->SetTransform(SkMatrix::Translate(0, top));
    /*
     * Fade the trailing row before its glyphs cross the seam. Fully uncovered
     * siblings keep their contrast and the guide lines stay at native scale.
     */
    float remaining = gap;
    for (const auto& [body, arrow] : fold.ink_) {
        const float part  = std::clamp((remaining / kSceneRowHeight - .55f) / .45f, 0.f, 1.f);
        const float alpha = opacity * part * part * (3.f - 2.f * part);
        if (body) {
            body->SetOpacity(alpha);
        }
        if (arrow) {
            arrow->SetOpacity(alpha);
        }
        remaining -= kSceneRowHeight;
    }
    fold.strip_->EditLayout([gap](YGNodeRef node) { YGNodeStyleSetHeight(node, gap); });
    for (int i = fold.first_; i < folded; ++i) {
        auto row = list_->GetRealizedRow(i);
        if (!row) {
            break;
        }
        row->SetTransform(SkMatrix::Translate(0, gap));
    }
}

/**
 * @brief Commit the target geometry and release the bounded branch preview.
 */
void SceneTreeView::FinishFold() {
    if (!fold_) {
        return;
    }
    fold_->fraction_ = fold_->opening_ ? 1.f : 0.f;
    DisplayFold();
    auto strip = std::move(fold_->strip_);
    fold_.reset();
    if (strip) {
        static_cast<void>(RemoveChild(*strip));
        RefreshList();
        list_->SetEndInset(0);
    } else {
        list_->ClearClipPath();
        list_->SetOpacity(1);
        SetVisible(model_.expanded_);
    }
    Invalidate();
}
}
