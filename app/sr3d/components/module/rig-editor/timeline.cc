/**
 * @file timeline.cc
 * @brief Native actions over the retained document timeline. Its ruler keeps pointer capture.
 */
#include "v.h"
#include "../transform-field/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../section/v.h"
#include "../icon/v.h"
#include "common/format/format.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {

Node RigTimeline(const RigView& v, const Dispatch& send, float width) {
    using Op            = RigOp;
    auto       cmd      = [&](Op op) { return Bind(send, Command::RIG_ACTION, int(op)); };
    bool       keyed    = std::ranges::binary_search(v.keys_, v.frame_);
    const bool ranged   = v.preview_end_ >= 0;
    const int  end      = ranged ? v.preview_end_ : v.end_;
    const bool small    = width < 760;
    auto       controls = Row(2).Children(
        Glyph("physics-rewind", "@timeFirst", Bind(send, Command::RIG_FRAME, v.preview_start_))
            .Height(28),
        Glyph("chevron-left", "@timePrev", cmd(Op::PREVIOUS)).Height(28),
        Glyph(
            v.playing_ && v.reverse_ ? "physics-pause" : "rig-reverse",
            v.playing_ && v.reverse_ ? "@timePause" : "@timeBack",
            cmd(Op::REVERSE),
            v.playing_ && v.reverse_)
            .Height(28),
        Glyph(
            v.playing_ && !v.reverse_ ? "physics-pause" : "play",
            v.playing_ && !v.reverse_ ? "@timePause" : "@timePlay",
            cmd(Op::PLAY),
            v.playing_ && !v.reverse_)
            .Id("rig-play")
            .Height(28),
        Glyph("chevron-right", "@timeNext", cmd(Op::NEXT)).Height(28),
        Glyph("rig-end", "@timeLast", Bind(send, Command::RIG_FRAME, end)).Height(28),
        Glyph("refresh-cw", "@rigLoop", cmd(Op::LOOP), v.loop_).Height(28));
    auto time = Build::Column().Height(26).Width(58).OnCreate<UI::ElementGroup>(
        [send, value = v.frame_, last = v.end_](auto& host) {
            auto field = std::make_shared<TransformField>("rig-time", Translate("@timeScrub"));
            host.AddChild(field);
            field->BindInteger(
                value, 0, last, "", [send](float next) { send(Command::RIG_FRAME, int(next)); });
        });
    return Row(6).Height(30).Enabled(!v.busy_).Children(
        Build::If(
            !v.Sequence(),
            [&] {
                return Glyph("rig-graph", "@timeCurves", cmd(Op::CURVES), v.graph_)
                    .Id("rig-curves")
                    .Height(26);
            }),
        Build::If(
            v.source_.parent_ >= 0,
            [&] {
                return small ? Glyph("arrow-left", "@rigReturn", cmd(Op::RETURN_SEQUENCE), true)
                                   .Height(26)
                             : Button("@rigReturn", cmd(Op::RETURN_SEQUENCE), "arrow-left", kBlue)
                                   .Id("rig-return")
                                   .Height(26);
            }),
        Build::If(
            v.source_.parent_ < 0,
            [&] {
                return Glyph(
                           "square-stack",
                           v.Sequence() ? "@rigSource" : "@rigSequence",
                           cmd(Op::SEQUENCE),
                           v.Sequence())
                    .Height(26);
            }),
        Build::If(
            !small,
            [&] {
                return Row(6)
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Children(
                        Label((*v.clips_)[v.clip_], kBodySize, kText)
                            .Grow(1)
                            .Attr("flex-basis", 0)
                            .Attr("text-overflow", "ellipsis"),
                        Build::If(
                            width > 940,
                            [&] {
                                return Label(std::to_string(v.fps_) + " fps", kCaptionSize, kMuted);
                            }),
                        SectionRule(true),
                        std::move(time),
                        Label("/ " + std::to_string(v.end_), kBodySize, kMuted));
            }),
        std::move(controls),
        Build::If(small, [&] { return std::move(time); }),
        Build::If(
            ranged,
            [&] {
                return Glyph("action-cancel", "@rigClearRange", cmd(Op::CLEAR_RANGE)).Height(26);
            }),
        Row(6)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Attr("justify-content", "end")
            .Children(
                Build::If(
                    v.Sequence(),
                    [&] {
                        return Row(2).Children(
                            Glyph("rig-solo", "@rigSolo", cmd(Op::STRIP_SOLO), v.strip_ == v.solo_)
                                .Height(26),
                            Glyph("copy", "@rigCopyStrip", cmd(Op::COPY_STRIP)).Height(26),
                            Glyph(
                                "physics-pause",
                                "@rigMute",
                                cmd(Op::MUTE_STRIP),
                                v.strips_[v.strip_].muted_)
                                .Height(26),
                            Glyph("tree-trash", "@timeDelete", cmd(Op::REMOVE_STRIP))
                                .Height(26)
                                .Enabled(v.strips_.size() > 1));
                    }),
                Build::If(
                    !v.Sequence() && !v.graph_ && width > 1040,
                    [&] {
                        return Row(2).Children(
                            Glyph("copy", "@rigCopyKeys", cmd(Op::COPY_KEYS)).Height(26),
                            Glyph("pbr-paste", "@rigPasteKeys", cmd(Op::PASTE_KEYS))
                                .Height(26)
                                .Enabled(v.keys_copied_),
                            SectionRule(true));
                    }),
                Build::If(
                    !small && !v.Sequence(),
                    [&] {
                        return Button(
                                   "@rigAuto",
                                   cmd(Op::AUTO_KEY),
                                   "circle-check",
                                   v.auto_key_ ? kBlue : kField)
                            .Id("rig-auto")
                            .Height(26);
                    }),
                Build::If(
                    small && !v.Sequence(),
                    [&] {
                        return Glyph("circle-check", "@rigAuto", cmd(Op::AUTO_KEY), v.auto_key_)
                            .Height(26);
                    }),
                Build::If(
                    !small && !v.Sequence(),
                    [&] {
                        return Button(
                                   "@rigInsert", cmd(Op::INSERT), "diamond", keyed ? kBlue : kField)
                            .Id("rig-insert")
                            .Height(26);
                    }),
                Build::If(
                    small && !v.Sequence(),
                    [&] {
                        return Glyph("diamond", "@timeInsert", cmd(Op::INSERT), keyed).Height(26);
                    }),
                Build::If(!v.Sequence(), [&] {
                    return Glyph("tree-trash", "@timeDelete", cmd(Op::ERASE)).Height(26);
                })));
}

void UpdateRigTimeline(UI::ElementGroup& root, const RigView& v) {
    if (v.transform_) {
        using Tool = RigView::Tool;
        if (auto hint = root.FindViewById("rig-hint")) {
            auto        tool = *v.transform_;
            std::string text = Translate(
                tool == Tool::SCALE    ? "@scale"
                : tool == Tool::ROTATE ? "@rotation"
                                       : "@rigMove");
            if (unsigned(v.constraint_) < 3) {
                text += "  ·  " + Translate(v.local_axis_ ? "@localAxes" : "@global");
                text += " ";
                text += "XYZ"[v.constraint_];
            }
            text += Common::Format("  {:.3f}", v.amount_);
            text += tool == Tool::SCALE ? "×" : tool == Tool::ROTATE ? "°" : "";
            text += "     " + Translate(v.Posing() ? "@rigDragHint" : "@rigConfirmHint");
            if (v.tween_ != RigTweenMode::NONE) {
                constexpr std::array labels{
                    "", "@rigTween", "@rigPush", "@rigRelax", "@rigNeighbor"};
                text = Translate(labels[int(v.tween_)]) +
                       Common::Format("    {:.1f}%     ", v.amount_ * 100.) +
                       Translate("@rigTweenHint") + "    " + Translate("@rigConfirmHint");
            }
            hint->SetTextContent(text);
        }
    }
    if (!v.Painting() && !v.bones_.empty()) {
        if (!v.bound_) {
            if (auto length =
                    std::dynamic_pointer_cast<TransformField>(root.FindViewById("rig-field-18"))) {
                length->Present(float(v.length_), true, false);
            }
        }
        if (v.HasIK()) {
            if (auto influence =
                    std::dynamic_pointer_cast<TransformField>(root.FindViewById("rig-field-22"))) {
                influence->Present(float(v.ik_influence_), true, false);
            }
            for (int i = 0; i < 3; ++i) {
                if (auto pole = std::dynamic_pointer_cast<TransformField>(
                        root.FindViewById("rig-field-" + std::to_string(i + 23)))) {
                    pole->Present(float(v.channels_[i + 12]), true, false);
                }
            }
        }
        const int count = v.Posing() ? (v.HasIK() ? 12 : 9) : 7;
        for (int i = 0; i < count; ++i) {
            if (auto field = std::dynamic_pointer_cast<TransformField>(
                    root.FindViewById("rig-field-" + std::to_string(i)))) {
                field->Present(float(v.channels_[i]), true, false);
            }
        }
    }
    if (auto time = std::dynamic_pointer_cast<TransformField>(root.FindViewById("rig-time"))) {
        time->Present(float(v.frame_), true, false);
    }
}
}
