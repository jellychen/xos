/**
 * @file v.cc
 * @brief Single-object rigging. Keep hierarchy and commit actions visible across tools.
 */
#include "v.h"
#include "../button/v.h"
#include "../form-field/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../scroll-pane/v.h"
#include "../section/v.h"
#include "../transform-field/v.h"
#include "components/ui/view/controller/container/list-view.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {
using Op = RigOp;

Click Act(const Dispatch& send, Op op) {
    return Bind(send, Command::RIG_ACTION, int(op));
}

Node Flexible() {
    return Build::Column().Grow(1).Attr("flex-basis", 0);
}

Node Option(Key title, Key icon, const Dispatch& send, Op op, bool selected = false) {
    const auto action = (op == Op::DUAL || op == Op::STRIP_ADD || op == Op::DESIGN) && selected
                            ? Click([] {})
                            : Act(send, op);
    return Button(title, action, icon, selected ? kBlue : kField)
        .Grow(1)
        .Attr("flex-basis", 0)
        .PaddingHorizontal(4)
        .IconSize(14)
        .Height(28);
}

Node Metric(Key title, size_t n, bool warning = false) {
    return Row(6).Height(22).Children(
        Label(title, kBodySize, kMuted),
        Flexible(),
        Label(
            std::to_string(n),
            kBodySize,
            warning && n ? Tone("#ffac74", "#a94b0a") : kText,
            "right"));
}

Node Field(
    int             i,
    Key             name,
    double          value,
    const Dispatch& send,
    int             lo   = 0,
    int             hi   = 0,
    Key             unit = "") {
    return Flexible().Height(27).OnCreate<UI::ElementGroup>(
        [i, label = Translate(name), value, send, lo, hi, unit = std::string(unit)](
            UI::ElementGroup& host) {
            auto field = std::make_shared<TransformField>("rig-field-" + std::to_string(i), label);
            host.AddChild(field);
            auto commit = [send, i](float next) {
                if (std::isfinite(next)) {
                    if (i == 33) {
                        send(
                            Command::RIG_CONTROL,
                            5135 + int(std::lround(std::clamp(next, -135.f, 135.f))));
                        return;
                    }
                    if (i == 32) {
                        send(
                            Command::RIG_CONTROL,
                            4100 + int(std::lround(std::clamp(next, -100.f, 100.f))));
                        return;
                    }
                    send(
                        Command::RIG_FIELD,
                        int(std::lround(std::clamp(next, -67000.f, 67000.f) * 1000.f)) * 32 + i);
                }
            };
            if (hi > lo) {
                field->BindInteger(int(value), lo, hi, unit, commit);
            } else {
                field->BindScalar(float(value), commit);
            }
        });
}

Node Scalar(
    int             i,
    Key             label,
    double          value,
    const Dispatch& send,
    int             lo   = 0,
    int             hi   = 0,
    Key             unit = "") {
    return Row(6).Height(29).Children(
        Label(label, kBodySize, kMuted).Width("36%"), Field(i, label, value, send, lo, hi, unit));
}

Node Channels(Key title, int offset, const RigView& v, const Dispatch& send, int field = -1) {
    auto row = Row(5);
    for (int a = 0; a < 3; ++a) {
        constexpr std::array colors{"#e07686", "#84bd72", "#66a3f7"};
        std::string          name(1, "XYZ"[a]);
        row.Children(Flexible().Gap(2).Children(
            Build::Column().Height(2).Radius(1).Background(colors[a]),
            Field((field < 0 ? offset : field) + a, name, v.channels_[offset + a], send)));
    }
    return Build::Column().Gap(3).Children(Label(title, kBodySize, kMuted), std::move(row));
}

Node Hierarchy(const RigView& v, const Dispatch& send) {
    auto             rows = Build::Column();
    std::vector<int> levels;
    for (int i = 0; i < int(v.bones_.size()); ++i) {
        auto& b = v.bones_[i];
        levels.push_back(b.parent_ < 0 ? 0 : levels[b.parent_] + 1);
        bool active = i == v.active_,
             unused = v.Painting() && std::ranges::find(v.unused_, i) != v.unused_.end();
        auto line   = Row(4).Height(28).Radius(5).PaddingHorizontal(5);
        if (b.selected_ || active) {
            line.Background(active ? Tone("#304969", "#d6e7ff") : Tone("#253447", "#e3edfa"));
            line.Children(Build::Column().Width(2).Height(15).Radius(1).Background(
                active ? kBlue : Tone("#6584aa", "#99b6d7")));
        }
        if (b.parent_ >= 0) {
            line.Children(
                Build::Column().Width(9 * std::min(6, levels.back() - 1)), Icon("tree-elbow", 12));
        }
        line.Children(
            Button(v.names_[i], Bind(send, Command::RIG_SELECT, i), b.goal_ ? "diamond" : "bone")
                .Id("rig-bone-" + std::to_string(i))
                .OnCreate<UI::Element>([i, send, paint = v.Painting()](UI::Element& item) {
                    if (!paint) {
                        item.SetPointerHandler([i, send](const UI::PointerEvent& e) {
                            if (e.type_ == UI::PointerEvent::Type::DOWN && e.extend_selection_ &&
                                e.button_ == UI::PointerEvent::Button::PRIMARY) {
                                send(Command::RIG_SELECT, -1 - i);
                                return true;
                            }
                            return false;
                        });
                    }
                })
                .Height(26)
                .Grow(1)
                .Attr("flex-basis", 0)
                .Attr("text-align", "left")
                .Attr("text-overflow", "ellipsis")
                .PaddingHorizontal(4)
                .IconSize(15));
        if (v.Posing() && !v.Sequence() && std::ranges::find(v.modified_, i) != v.modified_.end()) {
            line.Children(Build::Column().Width(6).Height(6).Radius(3).Background(
                Tone("#f8bf61", "#bb710a")));
        }
        if (v.Posing() && unsigned(b.target_) < v.names_.size()) {
            line.Children(
                Glyph("focus", v.names_[b.target_], Bind(send, Command::RIG_SELECT, b.target_))
                    .Id("rig-driver-" + std::to_string(i))
                    .Width(22)
                    .Height(23)
                    .IconSize(14));
        }
        if (b.parent_ >= 0 && !v.Painting()) {
            line.Children(Icon(b.connected_ ? "link2" : "edit-split", 12));
        }
        if (unused) {
            line.Children(Label("@rigUnused", kCaptionSize, kMuted));
        }
        if (active && v.locked_ && v.bound_) {
            line.Children(Icon("lock-keyhole", 13));
        }
        rows.Children(std::move(line));
    }
    return Section(
        "@rigTree",
        "branch",
        ScrollPane("rig-bones")
            .Height(float(28 * std::min(5, int(v.bones_.size()))))
            .Children(std::move(rows)),
        Row(5).Children(
            Build::If(
                !v.Painting(),
                [&] {
                    return Glyph("edit-linked", "@rigChain", Act(send, Op::SELECT_CHAIN))
                        .Width(25)
                        .Height(24);
                }),
            Label(
                std::to_string(v.selected_.size()) + " / " + std::to_string(v.bones_.size()),
                kBodySize,
                kMuted)));
}

Node Setup(const RigView& v, const Dispatch& send) {
    auto body = Build::Column().Gap(7);
    {
        if (!v.editing_rest_) {
            auto start =
                Row(4).Children(Option(
                                    v.drawing_chain_ ? "@rigStopDraw"
                                                     : (v.undo_ ? "@rigDrawMore" : "@rigDrawChain"),
                                    v.drawing_chain_ ? "check" : "edit-extrude",
                                    send,
                                    Op::DRAW_CHAIN,
                                    v.drawing_chain_)
                                    .Id("rig-draw-chain")
                                    .Enabled(!v.busy_));
            if (!v.undo_ && !v.drawing_chain_) {
                start.Children(Option("@rigBiped", "rig-chest", send, Op::BIPED)
                                   .Id("rig-biped")
                                   .Enabled(!v.busy_));
            }
            body.Children(std::move(start));
            if (v.drawing_chain_) {
                body.Children(Label(
                                  !v.undo_ && !v.first_joint_ ? "@rigFirstPoint" : "@rigNextPoint",
                                  kBodySize,
                                  kMuted)
                                  .Height("auto")
                                  .Attr("wrap", true));
                return Section("@rigStructure", "bone", std::move(body));
            }
            body.Children(SectionRule());
        }
        const bool parent = v.bones_[v.active_].parent_ >= 0;
        const bool group  = v.selected_.size() > 1;
        body.Children(
            Build::If(
                v.parent_menu_ || group,
                [&] {
                    return Build::Column().Gap(5).Children(
                        Label(
                            Translate("@rigParent") + "  ·  " +
                                v.names_
                                    [group    ? v.active_
                                     : parent ? v.bones_[v.active_].parent_
                                              : v.active_],
                            kBodySize,
                            kMuted)
                            .Attr("text-overflow", "ellipsis"),
                        Row(4).Children(
                            Option("@rigConnect", "link2", send, Op::CONNECT)
                                .Enabled(group || parent),
                            Option("@rigOffset", "edit-split", send, Op::OFFSET)
                                .Enabled(group || parent)),
                        SectionRule());
                }),
            Row(4).Children(
                FormField("rig-name", "@rigName", v.names_[v.active_], Act(send, Op::RENAME))
                    .Attr("max-length", 64)
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Height(28),
                Glyph("check", "@rigRename", Act(send, Op::RENAME))),
            Build::If(
                parent && !group && !v.parent_menu_,
                [&] {
                    return Row(4).Children(
                        Option(
                            v.Connected() ? "@rigConnect" : "@rigOffset",
                            v.Connected() ? "link2" : "edit-split",
                            send,
                            v.Connected() ? Op::DISCONNECT : Op::CONNECT,
                            v.Connected()),
                        Option("@rigClearParent", "branch", send, Op::CLEAR_PARENT));
                }),
            Row(5).Children(
                Option("@rigChild", "edit-extrude", send, Op::CHILD),
                Option("@rigRoot", "plus", send, Op::ROOT)),
            Row(5).Children(
                Option("@rigMirrorTree", "edit-mirror", send, Op::MIRROR),
                Option("@rigXSync", "link2", send, Op::MIRROR_EDIT, v.symmetry_)),
            Row(5).Children(Option("@rigRemove", "tree-trash", send, Op::REMOVE)
                                .Enabled(v.leaf_ && v.bones_.size() > 1 && !v.original_bone_)),
            SectionRule(),
            Channels("@rigHead", 0, v, send),
            Channels("@rigTail", 3, v, send),
            Scalar(18, "@rigLength", v.length_, send),
            Scalar(6, "@rigRoll", v.channels_[6], send),
            Build::If(v.editing_rest_, [&] {
                return Label("@rigKeep", kCaptionSize, kMuted).Height("auto").Attr("wrap", true);
            }));
    }
    return Section("@rigStructure", "bone", std::move(body));
}

Node Weights(const State& state, const RigView& v, const Dispatch& send) {
    auto ramp = Row(0).Height(9).Radius(3).Attr("clip-to-outline", true);
    for (auto c :
         {"#183669",
          "#1c59bd",
          "#227fe6",
          "#12b8ee",
          "#13d3b4",
          "#6fdf75",
          "#e1df4e",
          "#ffbc2c",
          "#ff782b",
          "#fa3723"}) {
        ramp.Children(Flexible().Height(9).Background(c));
    }
    auto sampled = Build::Column().Gap(3);
    for (auto [bone, weight] : v.influences_) {
        sampled.Children(
            Button(
                v.names_[bone] + "   " + std::to_string(int(std::lround(weight * 100))) + "%",
                Bind(send, Command::RIG_SELECT, bone),
                "bone",
                bone == v.active_ ? kBlue : kField)
                .Height(25)
                .IconSize(13));
    }
    auto panel = Build::Column().Gap(7).Children(
        Build::If(
            v.members_.size() > 1,
            [&] {
                const int  i = v.paint_part_;
                const auto label =
                    i < 0 ? Translate("@rigSoloAll")
                          : std::to_string(i + 1) + "  ·  " + state.objects_[v.members_[i]].name_;
                return Row(3).Children(
                    Glyph("chevron-left", "@rigSoloPrev", Act(send, Op::PAINT_PREVIOUS)),
                    Button(
                        label,
                        Act(send, i < 0 ? Op::PAINT_NEXT : Op::PAINT_ALL),
                        "eye",
                        i < 0 ? kField : kBlue)
                        .Id("rig-solo")
                        .Grow(1)
                        .Attr("flex-basis", 0)
                        .Height(28)
                        .PaddingHorizontal(4)
                        .IconSize(14),
                    Glyph("chevron-right", "@rigSoloNext", Act(send, Op::PAINT_NEXT)));
            }),
        Button(
            v.picking_bone_ ? Translate("@rigChooseBone") + "   ·   Esc"
                            : Translate("@rigChooseBone") + "   ·   " + v.names_[v.active_],
            Act(send, Op::PICK_WEIGHT_BONE),
            "mouse-pointer2",
            v.picking_bone_ ? kBlue : kField)
            .Id("rig-pick-weight")
            .Height(29),
        Row(4).Children(
            Option("@rigProbe", "scan-eye", send, Op::SAMPLE_WEIGHTS, v.sampling_),
            Option(
                v.locked_ ? "@rigUnlock" : "@rigLock",
                v.locked_ ? "lock-keyhole" : "lock-keyhole-open",
                send,
                Op::LOCK,
                v.locked_)),
        Build::If(!v.influences_.empty(), [&] { return std::move(sampled); }),
        Row(4).Children(
            Label("@rigFlex", kBodySize, kMuted),
            Field(33, "@rigFlex", v.bend_, send, -135, 135, "°"),
            Button(
                v.bend_axis_ == 0 ? "X" : "Z",
                Act(send, Op::FLEX_AXIS),
                "rotate3d",
                v.bend_ ? kBlue : kField)
                .Width(50)
                .Height(27)
                .IconSize(14)
                .PaddingHorizontal(3),
            Glyph("rotate-ccw", "@reset", Act(send, Op::FLEX_RESET))
                .Height(27)
                .Enabled(v.bend_ != 0)),
        Build::If(
            v.bend_ != 0,
            [&] {
                return Label(
                           Translate("@rigPreviewOnly") + "  ·  " + v.names_[v.bend_bone_],
                           kCaptionSize,
                           kMuted)
                    .Attr("text-overflow", "ellipsis");
            }),
        SectionRule(),
        Row(5).Children(
            Option("@rigDraw", "brush", send, Op::DRAW, v.brush_ == 0),
            Option("@rigAdd", "plus", send, Op::ADD, v.brush_ == 1)),
        Row(5).Children(
            Option("@rigSubtract", "minus", send, Op::SUBTRACT, v.brush_ == 2),
            Option("@rigSmooth", "mask-soften", send, Op::SMOOTH, v.brush_ == 3)),
        Scalar(12, "@rigRadius", v.radius_, send, 3, 320, " px"),
        Scalar(13, "@rigStrength", v.strength_, send, 1, 100, "%"),
        Build::If(
            v.brush_ == 0, [&] { return Scalar(14, "@rigValue", v.weight_, send, 0, 100, "%"); }),
        Row(5).Children(
            Label("0", kCaptionSize, kMuted), ramp.Grow(1), Label("1", kCaptionSize, kMuted)),
        Row(5).Children(
            Option("@rigLocalBind", "refresh-cw", send, Op::LOCAL_BIND)
                .Enabled(v.influenced_ > 0 && !v.locked_),
            Option("@rigFlipWeights", "edit-mirror", send, Op::MIRROR_WEIGHTS)
                .Enabled(v.bones_[v.active_].side_ != 0 && v.influenced_ > 0)));
    auto report = Build::Column().Gap(3).Children(
        Build::If(
            v.rigid_shells_ > 0, [&] { return Metric("@rigAttached", v.rigid_shells_, true); }),
        Metric("@rigInfluenced", v.influenced_),
        Metric("@rigMissing", v.unweighted_, true),
        Metric("@rigInvalidRows", v.invalid_, true),
        Metric("@rigExcess", v.excess_, true),
        Metric("@rigMaximum", v.maximum_),
        Metric("@rigUnused", v.unused_.size(), true),
        Button("@rigRebindAll", Act(send, Op::REFRESH), "refresh-cw", kField)
            .Enabled(v.paint_part_ < 0),
        Button("@rigIssues", Act(send, Op::DIAGNOSTIC), "scan-eye", v.diagnostic_ ? kBlue : kField),
        Build::If(v.diagnostic_, [] { return Label("@rigColors", kCaptionSize, kMuted); }));
    return Build::Column().Gap(kPanelGap).Children(
        Section("@rigWeights", "brush", std::move(panel)),
        Section("@rigReport", "health", std::move(report)));
}

Node Studio(const RigView& v, const Dispatch& send) {
    const auto& style  = v.control_;
    auto        choose = [&](int field, int n) {
        return Bind(send, Command::RIG_CONTROL, field * 1000 + n);
    };
    auto segment = [&](Key name, Key icon, int field, int n, bool on) {
        return Button(name, choose(field, n), icon, on ? kBlue : kField)
            .Id("rig-style-" + std::to_string(field) + "-" + std::to_string(n))
            .Height(27)
            .PaddingHorizontal(2)
            .IconSize(14)
            .IconGap(3)
            .Grow(1)
            .Attr("flex-basis", 0);
    };
    constexpr std::array forms{
        "@rigSmart",
        "@rigLimb",
        "@rigMaster",
        "@rigPelvis",
        "@rigChest",
        "@rigCranium",
        "@rigHand",
        "@rigFoot"};
    constexpr std::array icons{
        "shade-auto",
        "rig-limb",
        "rig-master",
        "rig-pelvis",
        "rig-chest",
        "rig-head",
        "rig-hand",
        "rig-foot"};
    auto body = Build::Column().Gap(5);
    for (int start : {0, 4}) {
        auto row = Row(4);
        for (int i = start; i < start + 4; ++i) {
            row.Children(segment(forms[i], icons[i], 0, i, int(style.form_) == i));
        }
        body.Children(std::move(row));
    }
    auto palette = Row(6);
    palette.Children(Glyph("shade-auto", "@rigSmart", choose(1, 0), !style.tint_).Height(26));
    constexpr std::array colors{"#438dff", "#ef685a", "#38be8d", "#e7aa3e", "#a875ec"};
    for (int i = 1; i <= 5; ++i) {
        palette.Children(
            Button("", choose(1, i), style.tint_ == i ? "check" : "edit-circle", colors[i - 1])
                .Id("rig-tint-" + std::to_string(i))
                .Height(24)
                .Grow(1)
                .Attr("flex-basis", 0)
                .IconSize(13)
                .PaddingHorizontal(0)
                .Attr("accessibility-label", colors[i - 1]));
    }
    body.Children(
        std::move(palette),
        Scalar(30, "@size", style.size_, send, 40, 200, "%"),
        Scalar(32, "@rigShift", style.shift_, send, -100, 100, "%"));
    const auto& active = v.bones_[v.active_];
    auto        links  = Build::Column().Gap(5);
    auto        target = v.pick_target_   ? Translate("@rigPicking")
                         : v.target_ >= 0 ? v.names_[v.target_]
                                          : Translate("@rigChooseTarget");
    links.Children(Row(5).Children(
        Button(
            target,
            Act(send, Op::PICK_TARGET),
            v.pick_target_ ? "action-cancel" : "focus",
            v.pick_target_ ? kBlue : kField)
            .Id("rig-target")
            .Height(28)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Attr("text-overflow", "ellipsis"),
        Build::If(active.target_ >= 0, [&] {
            return Glyph("tree-trash", "@rigUnlink", Act(send, Op::UNLINK)).Height(28);
        })));
    if (v.target_ >= 0 && !v.pick_target_) {
        links.Children(Row(4).Children(
            Option("@rigAim", "scan-eye", send, Op::AIM, v.follow_ == 0).Id("rig-aim"),
            Option("@rigSpin", "rotate3d", send, Op::FOLLOW_ROTATION, v.follow_ == 1)
                .Id("rig-follow"),
            Option("@rigHold", "hand", send, Op::HOLD, v.follow_ == 2)
                .Id("rig-hold")
                .Enabled(!v.Connected())));
        if (v.follow_ >= 0) {
            links.Children(Row(5).Children(
                Label("@rigIKInfluence", kBodySize, kMuted).Width("36%"),
                Field(31, "@rigIKInfluence", v.follow_strength_, send, 0, 100, "%"),
                Glyph("diamond", "@rigInsert", Act(send, Op::KEY_FOLLOW), v.follow_key_)
                    .Id("rig-key-follow")
                    .Height(27)));
        }
    }
    constexpr std::array groups{"@rigSmart", "@rigBody", "@rigFace", "@rigArms", "@rigLegs"};
    auto                 assign     = Row(4);
    auto                 visibility = Row(4);
    for (int i = 0; i < 5; ++i) {
        if (!i) {
            assign.Children(
                Glyph("shade-auto", groups[i], choose(2, 0), style.group_ == 0).Height(27));
            visibility.Children(Glyph("rotate-ccw", "@reset", choose(3, 0)).Height(27));
        } else {
            auto off = (v.hidden_groups_ & (1 << i)) != 0;
            assign.Children(segment(groups[i], icons[i + 3], 2, i, style.group_ == i));
            visibility.Children(segment(groups[i], off ? "eye-off" : "eye", 3, i, off));
        }
    }
    return Build::Column().Gap(kPanelGap).Children(
        Section(
            "@rigControls",
            "rig-controls",
            std::move(body),
            Glyph("rotate-ccw", "@reset", Act(send, Op::RESET_CONTROL)).Height(24)),
        Section(
            "@rigLinks",
            "link2",
            std::move(links),
            Label(v.names_[v.active_], kCaptionSize, kMuted).Attr("text-overflow", "ellipsis")),
        Section(
            "@rigGroups",
            "square-stack",
            Build::Column().Gap(5).Children(std::move(assign), std::move(visibility))));
}

Node Pose(const RigView& v, const Dispatch& send) {
    auto editor = Build::Column().Gap(6).Children(
        Build::If(!v.Connected(), [&] { return Channels("@rigLocation", 0, v, send); }),
        Channels("@rigRotation", 3, v, send),
        Channels("@rigScale", 6, v, send),
        Row(5).Children(
            Option("@rigReset", "rotate-ccw", send, Op::RESET),
            Option("IK", "link2", send, Op::IK, v.HasIK()).Enabled(v.Connected())),
        Build::If(
            v.Connected(),
            [&] {
                return Button(
                           v.HasIK() ? "@rigKeyFK" : "@rigKeyIK",
                           Act(send, Op::SWITCH_IK),
                           "diamond",
                           kField)
                    .Id("rig-switch")
                    .Height(28);
            }),
        Build::If(v.ik_enabled_, [&] {
            return Build::Column().Gap(5).Children(
                Build::If(
                    v.ik_max_ > 2,
                    [&] { return Scalar(21, "@rigIKLength", v.ik_length_, send, 2, v.ik_max_); }),
                Scalar(22, "@rigIKInfluence", v.ik_influence_, send, 0, 100, "%"),
                Build::If(v.HasIK(), [&] { return Channels("@rigGoal", 9, v, send); }),
                Build::If(v.bones_[v.active_].pole_.has_value(), [&] {
                    return Channels("@rigIKPole", 12, v, send, 23);
                }));
        }));
    return Section(
        "@rigPose",
        "rotate3d",
        std::move(editor),
        Row(2).Children(
            Glyph("copy", "@rigPoseCopy", Act(send, Op::COPY_POSE))
                .Id("rig-pose-copy")
                .Width(26)
                .Height(25),
            Glyph("pbr-paste", "@rigPosePaste", Act(send, Op::PASTE_POSE))
                .Enabled(v.clipboard_)
                .Width(26)
                .Height(25),
            Glyph("edit-mirror", "@rigFlip", Act(send, Op::FLIP_POSE))
                .Enabled(v.clipboard_)
                .Width(26)
                .Height(25),
            Glyph(
                "diamond",
                "@rigInsert",
                Act(send, Op::INSERT),
                std::ranges::find(v.keys_, v.frame_) != v.keys_.end())
                .Id("rig-key")
                .Width(26)
                .Height(25)));
}

Node Clips(const RigView& v, const Dispatch& send) {
    auto names    = v.clips_;
    auto sequence = v.Sequence();
    auto types    = std::make_shared<const std::vector<bool>>(v.sequences_);
    auto list     = Build::Column().Gap(5);
    if (names->size() > 1) {
        list.Children(
            Build::Column()
                .Height(27.f * std::min(size_t(sequence ? 5 : 3), names->size()))
                .OnCreate<UI::ElementGroup>([names, active = v.clip_, send, sequence, types](
                                                auto& host) {
                    auto pane = std::make_shared<UI::ListView>();
                    pane->SetSize("100%", "100%");
                    pane->SetAttribute("id", "rig-clips");
                    pane->SetAttribute("scrollbar-hover-only", "true");
                    pane->SetRowHeight(27);
                    pane->SetItems(
                        names->size(),
                        [] { return std::make_shared<UI::ElementGroup>(); },
                        [names, active, send, sequence, types](UI::Element& row, size_t i) {
                            auto& group = static_cast<UI::ElementGroup&>(row);
                            if (!group.GetChildren().empty()) {
                                (void)group.RemoveChild(*group.GetChildren().front());
                            }
                            bool chosen = int(i) == active;
                            auto button = Button(
                                              (*names)[i],
                                              Bind(send, Command::RIG_CLIP, int(i)),
                                              chosen                               ? "play"
                                              : (i < types->size() && (*types)[i]) ? "square-stack"
                                                                                   : "diamond",
                                              chosen ? Tone("#304969", "#d6e7ff") : "transparent")
                                              .Id("rig-clip-" + std::to_string(i))
                                              .Height(26)
                                              .Grow(1)
                                              .Attr("flex-basis", 0)
                                              .IconSize(13)
                                              .PaddingHorizontal(7)
                                              .Attr("text-align", "left")
                                              .Attr("text-overflow", "ellipsis");
                            std::string error;
                            auto line = Row(2).Height(27).Width("100%").Children(std::move(button));
                            if (sequence && i < types->size() && !(*types)[i]) {
                                line.Children(Glyph(
                                                  "plus",
                                                  "@rigAppend",
                                                  Bind(send, Command::RIG_CLIP, -1 - int(i)))
                                                  .Width(26)
                                                  .Height(25));
                            }
                            if (auto child = UI::BuildLayout(line, {}, error)) {
                                group.AddChild(std::move(child));
                            }
                        });
                    host.AddChild(pane);
                    pane->ScrollTo(27. * std::max(0, active - 2));
                }));
    }
    list.Children(Row(4).Children(
        FormField("rig-clip-name", "@sceneRename", (*names)[v.clip_], Act(send, Op::RENAME_CLIP))
            .Attr("max-length", 64)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Height(27),
        Glyph("check", "@sceneRename", Act(send, Op::RENAME_CLIP)).Height(27)));
    return Section(
        "@rigClips",
        "square-stack",
        std::move(list),
        Row(2).Children(
            Glyph("square-stack", "@rigSequence", Act(send, Op::SEQUENCE), sequence)
                .Id("rig-nla")
                .Width(26)
                .Height(25),
            Glyph("plus", "@rigNew", Act(send, Op::NEW_CLIP)).Id("rig-new").Width(26).Height(25),
            Glyph("copy", "@rigCopy", Act(send, Op::COPY_CLIP)).Id("rig-copy").Width(26).Height(25),
            Glyph("tree-trash", "@rigDelete", Act(send, Op::REMOVE_CLIP))
                .Id("rig-delete")
                .Width(26)
                .Height(25)
                .Enabled(names->size() > 1)));
}

Node Animation(const RigView& v, const Dispatch& send) {
    return Section(
        "@rigKeys",
        "diamond",
        Build::Column().Gap(7).Children(
            Row(4)
                .Children(
                    Option("@rigTween", "rig-tween", send, Op::BREAKDOWN),
                    Option("@rigPush", "plus", send, Op::PUSH),
                    Option("@rigRelax", "minus", send, Op::RELAX))
                .Enabled(!v.hidden_),
            Button("@rigAll", Act(send, Op::KEY_ALL), "square-stack", kField).Height(28),
            Label("@rigInterpolation", kBodySize, kMuted),
            Row(4).Children(
                Option("@rigLinear", "edit-edge", send, Op::LINEAR, v.interpolation_ == 0),
                Option("@rigStep", "edit-split", send, Op::STEP, v.interpolation_ == 1),
                Option("@rigEase", "blend", send, Op::EASE, v.interpolation_ == 2)),
            Scalar(15, "@rigDuration", v.end_, send, 1, 10000),
            Scalar(16, "@rigFPS", v.fps_, send, 1, 120, " fps")));
}
}

void MountRig(Slots& slots, const State& state, const Dispatch& send) {
    const auto& v = *state.rig_;
    auto        tabs =
        Row(3).Height(35).PaddingHorizontal(3).Radius(8).Background(Tone("#1a1a1d", "#e8ebef"));
    constexpr std::array titles{"@rigStructure", "@rigWeights", "@rigAnimation"};
    constexpr std::array icons{"bone", "brush", "play"};
    for (int i = 0; i < 3; ++i) {
        tabs.Children(Button(
                          titles[i],
                          Act(send, i == 2 ? Op::ANIMATION : Op(int(Op::STRUCTURE) + i)),
                          icons[i],
                          std::min(int(v.stage_), 2) == i ? kBlue : "transparent")
                          .Id("rig-tab-" + std::to_string(i))
                          .IconSize(15)
                          .Height(29)
                          .Enabled(!v.busy_ && (i == 0 || v.Bound())));
    }
    slots.header_ =
        Row(10)
            .Height(kMenuBarHeight)
            .PaddingHorizontal(12)
            .Children(
                Button(
                    v.Bound() && v.undo_ ? "@rigFinish" : "@rigBack",
                    Act(send, v.Bound() && v.undo_ ? Op::APPLY : Op::CANCEL),
                    "arrow-left")
                    .Id("rig-back")
                    .Enabled(!v.busy_),
                SectionRule(true),
                std::move(tabs),
                Build::If(
                    v.members_.size() > 1,
                    [&] {
                        return Label(
                            Translate("@rigParts") + "  " + std::to_string(v.members_.size()),
                            kCaptionSize,
                            kMuted);
                    }),
                Build::If(
                    v.Posing() && !v.Sequence(),
                    [&] {
                        return Row(3).Children(
                            Button(
                                "@rigMove",
                                Act(send, Op::TRANSLATE),
                                "move",
                                v.ActiveTool() == RigView::Tool::MOVE ? kBlue : "transparent")
                                .Id("rig-move")
                                .Height(29)
                                .Enabled(!v.Connected() || v.HasIK()),
                            Button(
                                "@rotation",
                                Act(send, Op::ROTATE),
                                "rotate3d",
                                v.ActiveTool() == RigView::Tool::ROTATE ? kBlue : "transparent")
                                .Id("rig-rotate")
                                .Height(29)
                                .Enabled(!v.HasIK()),
                            Button(
                                "@scale",
                                Act(send, Op::SCALE),
                                "scaling",
                                v.ActiveTool() == RigView::Tool::SCALE ? kBlue : "transparent")
                                .Id("rig-scale")
                                .Height(29)
                                .Enabled(!v.HasIK()));
                    }),
                Build::If(
                    v.stage_ == RigStage::STRUCTURE,
                    [&] {
                        return Row(2).Children(
                            Glyph("copy", "@rigDuplicateBones", Act(send, Op::DUPLICATE_BONES)),
                            Glyph(
                                "branch",
                                "@rigParent",
                                Act(send, Op::PARENT_MENU),
                                v.parent_menu_));
                    }),
                Build::If(
                    v.Posing() && !v.Sequence(),
                    [&] {
                        return Row(2).Children(
                            SectionRule(true),
                            Glyph("rig-tween", "@rigTween", Act(send, Op::BREAKDOWN))
                                .Id("rig-tween")
                                .Enabled(!v.hidden_),
                            Glyph(
                                "rig-motion",
                                "@rigMotion",
                                Act(send, Op::MOTION_PATH),
                                v.path_ && !v.hidden_)
                                .Id("rig-path"),
                            Glyph(
                                "rig-ghost",
                                "@rigGhost",
                                Act(send, Op::GHOSTS),
                                v.ghosts_ && !v.hidden_)
                                .Id("rig-ghost"));
                    }),
                Flexible(),
                Build::If(
                    v.Posing(),
                    [&] {
                        return Glyph(
                                   v.hidden_ ? "eye-off" : "eye",
                                   "@rigClean",
                                   Act(send, Op::HIDE_RIG),
                                   v.hidden_)
                            .Id("rig-clean");
                    }),
                Build::If(
                    !v.Posing() || v.Sequence() || !v.widgets_,
                    [&] {
                        return Glyph("bone", "@rigStick", Act(send, Op::STICK), v.stick_)
                            .Enabled(!v.Painting());
                    }),
                Glyph("axis3d", "@rigAxes", Act(send, Op::AXES), v.axes_).Enabled(!v.Painting()),
                Glyph("focus", "@rigFrame", Bind(send, Command::VIEW_FRAME, 1)).Id("rig-frame-all"),
                Glyph(
                    "orientation",
                    "@rigProjection",
                    Bind(send, Command::PROJECTION, !state.perspective_),
                    !state.perspective_),
                SectionRule(true),
                Glyph("undo2", "@undo", Act(send, Op::UNDO)).Enabled(v.undo_ && !v.busy_),
                Glyph("redo2", "@redo", Act(send, Op::REDO)).Enabled(v.redo_ && !v.busy_));
    if (v.Posing() && !v.Sequence() && !v.hidden_ && !v.bones_.empty()) {
        // Keep pose tools next to the character, even when the inspector is scrolled down.
        slots.tools_ =
            Row(3)
                .Height(36)
                .PaddingHorizontal(4)
                .Radius(8)
                .Background(Tone("#ed212225", "#edf7f8fa"))
                .Attr("box-shadow", "inset 0 0 0 0.5px #1fffffff")
                .Children(
                    Glyph("rig-controls", "@rigControls", Act(send, Op::WIDGETS), v.widgets_)
                        .Id("rig-controls")
                        .Height(28),
                    Button(
                        "@rigFocus",
                        Act(send, Op::ISOLATE),
                        "rig-solo",
                        v.Focused() ? kBlue : "transparent")
                        .Id("rig-focus")
                        .Height(28)
                        .PaddingHorizontal(6),
                    Button(
                        "@rigMirrorEdit",
                        Act(send, Op::MIRROR_EDIT),
                        "edit-mirror",
                        v.mirror_edit_ ? kBlue : "transparent")
                        .Id("rig-mirror-edit")
                        .Height(28)
                        .PaddingHorizontal(6),
                    Glyph("focus", "@frameSelection", Bind(send, Command::VIEW_FRAME))
                        .Id("rig-frame")
                        .Height(28),
                    SectionRule(true),
                    Button("IK", Act(send, Op::IK), "link2", v.HasIK() ? kBlue : "transparent")
                        .Id("rig-ik")
                        .Height(28)
                        .PaddingHorizontal(6)
                        .Enabled(v.Connected()),
                    Build::If(
                        v.Connected(),
                        [&] {
                            return Glyph(
                                       "rig-swap",
                                       v.HasIK() ? "@rigKeyFK" : "@rigKeyIK",
                                       Act(send, Op::SWITCH_IK))
                                .Id("rig-switch-key")
                                .Height(28);
                        }),
                    Build::If(v.HasIK(), [&] {
                        const bool ranged  = v.preview_end_ > v.preview_start_;
                        auto       caption = Translate("@rigPin");
                        if (ranged) {
                            caption += "   " + std::to_string(v.preview_start_) + " – " +
                                       std::to_string(v.preview_end_);
                        }
                        return Row(2).Children(
                            Glyph("rig-in", "@rigRangeIn", Act(send, Op::RANGE_IN))
                                .Id("rig-in")
                                .Height(28),
                            Glyph("rig-out", "@rigRangeOut", Act(send, Op::RANGE_OUT))
                                .Id("rig-out")
                                .Height(28),
                            Button(
                                caption,
                                Act(send, Op::PIN_IK),
                                "lock-keyhole",
                                ranged ? kField : "transparent")
                                .Id("rig-pin")
                                .Height(28));
                    }));
    }
    slots.scene_    = Hierarchy(v, send);
    auto properties = Build::Column().Gap(kPanelGap);
    if (!v.bones_.empty()) {
        if (v.stage_ == RigStage::STRUCTURE) {
            properties.Children(Setup(v, send));
        }
        if (v.Painting()) {
            properties.Children(Weights(state, v, send));
        }
        if (v.Posing() && !v.Sequence()) {
            properties.Children(Row(4).PaddingHorizontal(8).Children(
                Option("@rigAnimation", "play", send, Op::DESIGN, !v.design_).Id("rig-actions"),
                Option("@rigStudio", "settings2", send, Op::DESIGN, v.design_).Id("rig-studio")));
        }
        if (v.Posing() && v.design_) {
            properties.Children(Studio(v, send));
        } else if (v.Posing()) {
            properties.Children(Clips(v, send));
            if (v.Sequence()) {
                auto& strip = v.strips_[v.strip_];
                properties.Children(Section(
                    "@rigSequence",
                    "square-stack",
                    Build::Column().Gap(6).Children(
                        Label((*v.clips_)[strip.source_], kBodySize, kText)
                            .Attr("text-overflow", "ellipsis"),
                        Scalar(19, "@rigStripStart", strip.start_, send, 0, 10000 - strip.length_),
                        Scalar(20, "@rigStripLength", strip.length_, send, 1, 10000 - strip.start_),
                        Scalar(27, "@rigRepeat", strip.repeat_, send, 1, 100, " ×"),
                        Row(5).Children(
                            Option("@rigSource", "diamond", send, Op::SEQUENCE),
                            Option(
                                "@rigBackward",
                                "rig-reverse",
                                send,
                                Op::STRIP_REVERSE,
                                strip.reverse_)),
                        SectionRule(),
                        Row(5).Children(
                            Option(
                                "@rigReplace",
                                "square-stack",
                                send,
                                Op::STRIP_ADD,
                                !strip.additive_),
                            Option("@rigLayer", "plus", send, Op::STRIP_ADD, strip.additive_)),
                        Scalar(26, "@rigIKInfluence", strip.influence_, send, 0, 100, "%"),
                        Row(5).Children(
                            Option(
                                "@rigAutoBlend", "blend", send, Op::STRIP_AUTO, strip.auto_blend_),
                            Option("@rigSolo", "rig-solo", send, Op::STRIP_SOLO, strip.solo_)),
                        Build::If(!strip.auto_blend_, [&] {
                            return Build::Column().Gap(5).Children(
                                Scalar(28, "@rigFadeIn", strip.fade_in_, send, 0, strip.length_),
                                Scalar(29, "@rigFadeOut", strip.fade_out_, send, 0, strip.length_));
                        }))));
            } else {
                properties.Children(Pose(v, send), Animation(v, send));
            }
        }
        if (v.bound_ && !v.design_) {
            properties.Children(Section(
                "@rigSkin",
                "mesh",
                Row(5).Children(
                    Option("@rigLinear", "mesh", send, Op::DUAL, !v.dual_),
                    Option("@rigDual", "blend", send, Op::DUAL, v.dual_))));
        }
    }
    slots.properties_ = properties.Enabled(!v.busy_);
    auto footer       = Build::Column().Gap(7);
    if (v.issue_part_ >= 0 && !v.status_.empty()) {
        footer.Children(Label(state.objects_[v.issue_part_].name_, kBodySize, kText)
                            .Attr("text-overflow", "ellipsis"));
    }
    if (v.busy_ || !v.status_.empty() || v.reconnected_) {
        footer.Children(Label(
                            v.busy_             ? "@rigWorking"
                            : v.status_.empty() ? "@rigReconnected"
                                                : Key(v.status_),
                            kBodySize,
                            v.busy_ ? kMuted : Tone("#ffb585", "#ac4600"))
                            .Height("auto")
                            .Attr("wrap", true));
    }
    if (v.issue_frame_ >= 0) {
        footer.Children(Button(
                            Translate("@timeScrub") + "   " + std::to_string(v.issue_frame_),
                            Bind(send, Command::RIG_FRAME, v.issue_frame_),
                            "focus",
                            kField)
                            .Height(27));
    }
    if (v.confirm_exit_) {
        footer.Children(
            Label("@rigDiscardPrompt", kBodySize, kText).Height("auto").Attr("wrap", true),
            Row(7).Children(
                Option("@rigDiscard", "tree-trash", send, Op::DISCARD)
                    .Id("rig-discard")
                    .Color(Tone("#ff969b", "#ae2834")),
                Primary("@rigKeepEditing", "arrow-left", Act(send, Op::KEEP_EDITING))
                    .Id("rig-continue")
                    .Grow(1)));
    } else {
        if (v.Posing() && !v.Sequence() && !v.modified_.empty()) {
            footer.Children(Row(6).Children(
                Label(
                    Translate("@rigPending") + "  " + std::to_string(v.modified_.size()),
                    kBodySize,
                    Tone("#f8bf61", "#955500"))
                    .Grow(1)
                    .Attr("text-overflow", "ellipsis"),
                Button("@rigKeyChanges", Act(send, Op::KEY_CHANGES), "diamond", kField)
                    .Id("rig-key-changes")
                    .Height(28)));
        } else if (v.Posing() && v.recover_ >= 0 && !v.playing_) {
            footer.Children(Button(
                                Translate("@rigRecover") + "  ·  " + std::to_string(v.recover_),
                                Act(send, Op::RECOVER_POSE),
                                "undo2",
                                kField)
                                .Id("rig-recover")
                                .Height(29));
        }
        footer.Children(Row(7).Children(
            Option("@rigCancel", "action-cancel", send, Op::CANCEL).Id("rig-cancel"),
            v.stage_ == RigStage::STRUCTURE
                ? Primary(
                      v.editing_rest_ ? "@rigAnimation" : "@rigBind",
                      v.editing_rest_ ? "play" : "wand-sparkles",
                      Act(send, Op::BIND))
                      .Id("rig-bind")
                      .Grow(1)
                      .Enabled(
                          !v.busy_ && !v.bones_.empty() && !v.first_joint_ &&
                          !(v.drawing_chain_ && !v.undo_))
                : Primary("@rigApply", "check", Act(send, Op::APPLY))
                      .Id("rig-apply")
                      .Grow(1)
                      .Enabled(v.Bound() && !v.busy_)));
    }
    slots.footer_ = std::move(footer);
    constexpr std::array hints{"@rigSetupHint", "@rigWeightHint", "@rigPoseHint", "@rigKeyHint"};
    auto                 hint = v.Posing() ? (v.HasIK() ? "@rigIKHint"
                                              : v.ActiveTool() == RigView::Tool::SCALE ? "@rigScaleHint"
                                              : v.ActiveTool() == RigView::Tool::MOVE ? "@rigMoveHint"
                                                                                      : "@rigPoseHint")
                                           : hints[int(v.stage_)];
    if (v.drawing_chain_) {
        hint = !v.undo_ && !v.first_joint_ ? "@rigFirstPoint" : "@rigNextPoint";
    } else if (v.sampling_) {
        hint = "@rigProbeHint";
    } else if (v.pick_target_ || v.picking_bone_) {
        hint = "@rigPickHint";
    } else if (v.design_) {
        hint = "@rigDesignHint";
    } else if (v.Posing() && v.hidden_) {
        hint = "@rigHiddenHint";
    } else if (v.Posing() && v.Sequence()) {
        hint = "@rigStripKeys";
    } else if (v.Posing() && v.graph_) {
        hint = "@rigCurveHint";
    } else if (v.Posing() && v.mirror_edit_) {
        hint = "@rigMirrorHint";
    } else if (v.Posing() && (v.path_ || v.ghosts_)) {
        hint = "@rigMotionHint";
    } else if (v.Posing() && v.widgets_ && !v.HasIK()) {
        hint = "@rigControlHint";
    }
    slots.status_ = Row(8)
                        .Height(kStatusHeight)
                        .PaddingHorizontal(16)
                        .Children(
                            Icon("bone", 15),
                            Label(hint, kBodySize, kMuted)
                                .Id("rig-hint")
                                .Grow(1)
                                .Attr("text-overflow", "ellipsis"),
                            Label(
                                v.Posing() ? (v.Sequence() ? "@rigOpenHint"
                                              : v.graph_   ? "@rigConfirmHint"
                                                           : "@rigPreviewHint")
                                           : "@rigMeshHint",
                                kCaptionSize,
                                kMuted));
}
}
