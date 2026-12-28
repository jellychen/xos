/**
 * @file v.cc
 * @brief Select a vertex color or face label and run masked surface edits.
 */
#include "v.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "../brush-value/v.h"
#include "../property-cell/v.h"
#include "../section/v.h"
#include "../label/v.h"
#include "app/sr3d/model/sculpt-channels.h"
#include "common/format/format.h"
#include <array>

namespace XOS::Sr3d::Detail {
Node SculptPaint(const State& state, const Dispatch& send) {
    const auto& version = state.objects_[state.active_].version_;
    const auto  action  = [&](Key label, Key icon, ChannelEdit edit, bool enabled, bool accent) {
        return Button(
                   label,
                   Bind(send, Command::SCULPT_CHANNEL, int(edit)),
                   icon,
                   accent ? kBlue : kField)
            .IconSize(15)
            .IconGap(4)
            .Height(28)
            .Grow(1)
            .Attr("flex-basis", 0)
            .PaddingHorizontal(3)
            .Enabled(enabled && !state.channel_busy_);
    };
    auto                 chips  = Row(5);
    const bool           groups = state.brush_ == 38;
    constexpr std::array palette{
        0xe15a59, 0xf09045, 0xf4cb59, 0x56bc86, 0x4f96eb, 0x966edc, 0x485061, 0xf2f3f5};
    constexpr std::array labels{
        0x51c7ff, 0xff7830, 0x63f28c, 0xd67dff, 0xffd42e, 0xff4d87, 0x26f2e0, 0x8c91ff};
    for (int i = 0; i < 8; ++i) {
        const auto hex   = Common::Format("#{:06x}", groups ? labels[i] : palette[i]);
        const auto title = groups ? std::to_string(i + 1) : hex;
        const bool current =
            groups ? state.paint_group_ == i + 1 : state.paint_color_ == palette[i];
        const auto choose = Bind(
            send,
            groups ? Command::PAINT_GROUP : Command::PAINT_COLOR,
            groups ? i + 1 : palette[i]);
        auto chip = groups ? NumberButton(i + 1, choose, hex)
                           : Button("", choose, current ? "paint-check" : "paint-drop", hex);
        chips.Children(chip.IconSize(16)
                           .Attr("icon-color", "original")
                           .Id("swatch-" + std::to_string(i))
                           .PaddingHorizontal(0)
                           .Height(26)
                           .Grow(1)
                           .Attr("flex-basis", 0)
                           .Attr("accessibility-label", title)
                           .Attr("border-width", .5f)
                           .Attr("border-color", current ? "#ffffff" : "transparent")
                           .Attr("hover-background", hex)
                           .Attr("focus-background", hex)
                           .Attr("pressed-background", hex)
                           .Attr("raised", false));
    }
    if (groups) {
        const bool available = HasLayer(version, SculptLayer::GROUP);
        return Section(
                   "@brush38",
                   "square-stack",
                   Build::Column().Gap(8).Children(
                       std::move(chips),
                       Row(6).Children(
                           action(
                               "@groupToMask",
                               "mask-inside",
                               ChannelEdit::GROUP_MASK,
                               available,
                               true),
                           action(
                               "@groupClear",
                               "erase",
                               ChannelEdit::CLEAR_GROUPS,
                               available,
                               false))))
            .Id("sculpt-groups");
    }
    auto       rgb   = Row(5);
    const auto color = Common::Format("#{:06x}", state.paint_color_);
    rgb.Children(Build::Column()
                     .Width(23)
                     .Height(24)
                     .Background(color)
                     .Radius(6)
                     .Attr("border-width", 1)
                     .Attr("border-color", Tone("#35ffffff", "#20243d5a"))
                     .Attr("accessibility-label", color));
    for (int i = 0; i < 3; ++i) {
        auto name    = std::array{"R", "G", "B"}[i];
        auto command = std::array{Command::PAINT_RED, Command::PAINT_GREEN, Command::PAINT_BLUE}[i];
        rgb.Children(
            Label(name, kCaptionSize, kMuted).Width(11),
            BrushValue(name, (state.paint_color_ >> (16 - 8 * i)) & 255, 0, 255, "", command, send)
                .Grow(1)
                .Attr("flex-basis", 0));
    }
    return Section(
               "@paintColor",
               "palette",
               Build::Column().Gap(8).Children(
                   std::move(chips),
                   std::move(rgb),
                   Row(6).Children(
                       action("@paintFill", "paint-fill", ChannelEdit::FILL_COLOR, true, true),
                       action(
                           "@paintClear",
                           "erase",
                           ChannelEdit::CLEAR_COLOR,
                           HasLayer(version, SculptLayer::COLOR),
                           false))))
        .Id("sculpt-paint");
}
}
