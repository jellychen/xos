/**
 * @file v.cc
 * @brief Adjust the shared mask and choose which side receives a brush stroke.
 */
#include "v.h"
#include "../section/v.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../action-layer/v.h"
#include "../label/v.h"
#include "app/sr3d/model/sculpt-channels.h"
#include <array>

namespace XOS::Sr3d::Detail {
Node SculptMask(const State& state, const Dispatch& send) {
    const bool mask   = HasLayer(state.objects_[state.active_].version_, SculptLayer::MASK);
    const auto action = [&](Key key, Key icon, ChannelEdit edit) {
        return Button(key, Bind(send, Command::SCULPT_CHANNEL, int(edit)), icon, kField)
            .IconSize(15)
            .IconGap(5)
            .Grow(1)
            .Attr("flex-basis", 0)
            .PaddingHorizontal(3)
            .Height(27)
            .Enabled(
                !state.channel_busy_ &&
                (mask || edit == ChannelEdit::INVERT_MASK || edit == ChannelEdit::BOUNDARY_MASK));
    };
    // Keep icon and caption together even when Yoga divides a narrow row into thirds.
    const auto modes = [&] {
        auto row = Row(2).Padding(2).Radius(7).Background(kChrome);
        for (int i = 0; i < 3; ++i) {
            const auto title = std::array{"@maskProtect", "@maskOnly", "@maskIgnore"}[i];
            const auto icon  = std::array{"mask-guard", "mask-inside", "mask-ignore"}[i];
            row.Children(Row(4)
                             .Grow(1)
                             .Attr("flex-basis", 0)
                             .Height(26)
                             .Radius(5)
                             .Background(state.mask_ == i ? kSelected : "transparent")
                             .Attr("justify-content", "center")
                             .Children(
                                 Icon(icon, 13),
                                 Label(title, kCaptionSize, kText, "center")
                                     .Attr("text-vertical-align", "ink-center"),
                                 ActionLayer(title, Bind(send, Command::MASK_MODE, i)).Radius(5)));
        }
        return row;
    };
    constexpr std::array names{"@maskBrush", "@maskBox", "@maskOval", "@maskLasso"};
    const bool           editing = state.brush_ == 37;
    const auto           tools   = [&] {
        auto                 row = Row(3);
        constexpr std::array icons{"brush", "square-dashed", "mask-ellipse", "mask-lasso"};
        for (int i = 0; i < 4; ++i) {
            row.Children(
                Glyph(
                    icons[i], names[i], Bind(send, Command::MASK_SHAPE, i), state.mask_shape_ == i)
                    .Width(29)
                    .Height(28)
                    .IconSize(16)
                    .Grow(1));
        }
        row.Children(SectionRule(true));
        for (int i = 0; i < 2; ++i) {
            const bool active = state.invert_brush_ == bool(i);
            row.Children(Glyph(
                             i ? "minus" : "plus",
                             i ? "@maskSubtract" : "@maskAdd",
                             [send, active] {
                                 if (!active) {
                                     send(Command::INVERT_BRUSH, 0);
                                 }
                             },
                             active)
                             .Width(28)
                             .Height(28)
                             .IconSize(15));
        }
        return Build::Column().Gap(4).Children(
            std::move(row),
            Label(
                state.mask_shape_ ? (state.mask_through_ ? "@maskThrough" : "@maskFrontHint")
                                  : "@maskHint",
                kCaptionSize,
                state.mask_shape_ && state.mask_through_ ? Tone("#ffbf75", "#9a4705") : kMuted)
                .Attr("wrap", true)
                .Height("auto"));
    };
    auto       panel = SectionSurface().Id("sculpt-mask").Attr("padding-bottom", 10);
    const auto key   = editing ? "@returnBrush" : "@editMask";
    const int  resume =
        state.return_brush_ == 17 && state.HasSculptLevels() ? 6 : state.return_brush_;
    const auto tip = editing ? Translate("@brush" + std::to_string(resume)) : Translate(key);
    panel.Children(Row(7)
                       .Height(kSectionHeight)
                       .Children(
                           Icon("square-dashed", 16),
                           Label(editing ? names[state.mask_shape_] : "@mask", kHeadingSize)
                               .Grow(1)
                               .Attr("flex-shrink", 1),
                           Button(
                               Translate(key) + "  M",
                               Bind(send, Command::TOGGLE_MASK),
                               editing ? "arrow-left" : "brush")
                               .Id("mask-switch")
                               .Height(24)
                               .IconSize(14)
                               .IconGap(4)
                               .PaddingHorizontal(5)
                               .FontSize(kCaptionSize)
                               .Color(kAccent)
                               .Attr("accessibility-label", tip + "  M")));
    panel.Children(SectionRule());
    auto body = Build::Column()
                    .Attr("padding-top", 6)
                    .Gap(6)
                    .Children(Build::If(editing, tools), Build::If(mask, modes));
    if (editing && !mask) {
        body.Children(Row(6).Children(
            action("@maskBorder", "edge", ChannelEdit::BOUNDARY_MASK),
            action("@maskAll", "mask-invert", ChannelEdit::INVERT_MASK)));
    } else if (editing) {
        body.Children(
            Row(6).Children(
                action("@maskBorder", "edge", ChannelEdit::BOUNDARY_MASK),
                action(
                    Translate("@maskToGroup") + " " + std::to_string(state.paint_group_),
                    "square-stack",
                    ChannelEdit::MASK_TO_GROUP)),
            Row(6).Children(
                action("@maskInvert", "mask-invert", ChannelEdit::INVERT_MASK),
                action("@maskClear", "erase", ChannelEdit::CLEAR_MASK)),
            Row(6).Children(
                action("@maskGrow", "mask-grow", ChannelEdit::GROW),
                action("@maskShrink", "mask-shrink", ChannelEdit::SHRINK)),
            Row(6).Children(
                action("@maskSoften", "mask-soften", ChannelEdit::SOFTEN),
                action("@maskSharpen", "mask-sharpen", ChannelEdit::SHARPEN)));
    }
    panel.Children(std::move(body));
    return panel;
}
}
