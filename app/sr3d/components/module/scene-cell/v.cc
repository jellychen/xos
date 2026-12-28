/**
 * @file v.cc
 * @brief Compact rows with a stable action column and small vector glyphs.
 */
#include "v.h"
#include "../layout/v.h"
#include "../icon/v.h"
#include "../scene-disclosure/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../material-kind/v.h"
#include "common/format/format.h"

namespace XOS::Sr3d::Detail {

Node SceneCell(
    const SceneChanged& scene,
    const SceneRow&     item,
    const SceneBranch&  branch,
    float               width,
    const SceneAction&  action) {
    using Kind          = SceneRequest::Kind;
    const auto& entry   = item.entry_;
    const bool  folder  = entry.kind_ == SceneKind::FOLDER;
    const bool  light   = entry.kind_ == SceneKind::LIGHT;
    const float inset   = SceneBranch::Body(entry.depth_, width);
    const bool  muted   = item.hidden_ || item.excluded_;
    const auto  control = [&](Key icon, Key tip, Kind intent) {
        return Glyph(icon, tip, [action, intent] { action(intent); })
            .Id(std::string(icon) + "-" + std::to_string(entry.id_))
            .IconSize(intent == Kind::REMOVE ? 13.f : 10.5f)
            .Width(26)
            .Height(24)
            .Enabled(!item.excluded_ && (!folder || item.count_ > 0));
    };
    auto body =
        Row(0)
            .Height(kSceneRowHeight - 3)
            .Attr("padding-left", 5)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Id("scene-item-" + std::to_string(entry.id_))
            .Attr("accessibility-label", item.title_)
            .Radius(6)
            .Background(item.selected_ ? kSelected : "transparent")
            .Attr("hover-background", item.selected_ ? kSelected : Tone("#343437", "#dde2e9"))
            .Attr("pressed-background", item.selected_ ? kSelected : Tone("#343437", "#dde2e9"))
            .Transition();
    if (item.selected_) {
        body.Attr("box-shadow", "inset 0 0.5px 0 #26ffffff");
    }
    const Key glyph = folder && !branch.expandable_ ? "tree-folder" : Key(item.icon_);
    body.Children(
        Icon(glyph, 14).Opacity(
            muted            ? .55f
            : item.selected_ ? 1.f
                             : .94f),
        Build::Column().Width(7),
        Build::Text(item.title_)
            .Id("scene-caption-" + std::to_string(entry.id_))
            .Grow(1)
            .Attr("flex-basis", 0)
            .Attr("min-width", 0)
            .FontSize(kBodySize)
            .Height(22)
            .Color(muted ? Tone("#96979d", "#6b737e") : kText)
            .Attr("wrap", false)
            .Attr("text-vertical-align", "ink-center")
            .Attr("text-overflow", "ellipsis"));
    if (folder) {
        body.Children(Label(
                          std::to_string(item.count_),
                          kCaptionSize,
                          item.selected_ ? kText : kMuted,
                          "center")
                          .Attr("min-width", 26));
    }
    if (light) {
        body.Children(
            Build::Column()
                .Width(7)
                .Height(7)
                .Radius(3.5f)
                .Background(Common::Format("#{:06X}", item.tint_))
                .Opacity(muted ? .35f : 1.f),
            Build::Column().Width(6));
    }
    if (item.finish_) {
        body.Children(FinishBall(*item.finish_, 14));
    }
    if (!item.material_.empty() && width - inset >= 244) {
        body.Children(Label(item.material_, kCaptionSize, item.selected_ ? kText : kMuted)
                          .Attr("max-width", 70)
                          .Attr("text-overflow", "ellipsis")
                          .PaddingHorizontal(4));
    }
    if (!item.helper_) {
        body.Children(control(
            item.mixed_    ? "tree-partial"
            : item.hidden_ ? "tree-hidden"
                           : "tree-eye",
            item.hidden_ ? "@show" : "@sceneHide",
            Kind::VISIBILITY));
        if (!scene.render_) {
            if (!folder && !light) {
                body.Children(control(
                    item.locked_ ? "tree-lock" : "tree-unlock",
                    item.locked_ ? "@sceneUnlock" : "@sceneLock",
                    Kind::LOCK));
            } else if (light) {
                body.Children(control("tree-trash", "@remove", Kind::REMOVE));
            } else {
                body.Children(Build::Column().Width(26));
            }
        }
    }
    auto row = Row(0).Height(kSceneRowHeight).Width("100%");
    row.Children(branch.Guides(width), Build::Column().Width(inset), std::move(body));
    if (branch.expandable_) {
        row.Children(
            At(inset - 15, 3, 18, 22)
                .Children(SceneDisclosure(
                    entry.id_, item.title_, entry.expanded_, [action] { action(Kind::EXPAND); })));
    }
    return row;
}
}
