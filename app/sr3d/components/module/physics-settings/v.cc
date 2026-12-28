/**
 * @file v.cc
 * @brief Couple scene and rigid-body controls to the active viewport and its live participants.
 */

#include "v.h"
#include "../inspector-reveal/v.h"
#include "../section-header/v.h"
#include "../icon/v.h"
#include "components/ui/view/controller/basic/switch.h"
#include <algorithm>
#include "../section/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../transform-field/v.h"

namespace XOS::Sr3d::Detail {

namespace {

struct Participants {
    int           count_    = 0;
    bool          moving_   = false;
    const Motion* selected_ = nullptr;
};

Participants Inspect(const State& s) {
    Participants result;
    for (int i = 0; i < int(s.objects_.size()); ++i) {
        const auto& object = s.objects_[i];
        if (!s.Visible(i) || object.reference_) {
            continue;
        }
        const auto& m = object.motion_;
        if (i == s.active_ && s.Single() && !s.LampSelected() && s.selected_objects_.contains(i)) {
            result.selected_ = &m;
        }
        if (m.enabled_) {
            ++result.count_;
            result.moving_ |= m.body_ == 0 || (m.body_ == 2 && m.keys_ && m.keys_->size() > 1);
        }
    }
    return result;
}

Key Hint(const State& s, const Motion* m) {
    if (!m) {
        return "@worldPreview";
    }
    if (!s.Movable(s.active_)) {
        return "@physicsLocked";
    }
    if (m->Baked()) {
        return "@physicsBakedHelp";
    }
    const bool keyed = m->keys_ && !m->keys_->empty();
    if (m->body_ == 1) {
        return "@physicsStaticHelp";
    }
    if (m->body_ == 2) {
        return keyed && m->keys_->size() >= 2 ? "@physicsKinematicHelp" : "@physicsNeedKeys";
    }
    if (s.simulation_.gravity_[2] >= 0) {
        return "@physicsNoDrop";
    }
    return keyed ? "@physicsKeysHelp" : "@physicsDynamicHelp";
}

Node Caption(Key label, float size = kBodySize, Key color = kMuted) {
    return Label(label, size, color)
        .Attr("text-overflow", "ellipsis")
        .Grow(1)
        .Attr("flex-basis", 0);
}

Node Action(Key id, Key label, Key icon, const Click& action, bool primary = false) {
    return Button(label, action, icon, primary ? kBlue : kField)
        .Id(id)
        .Grow(1)
        .Attr("flex-basis", 0)
        .Height(27)
        .Radius(5)
        .Attr("text-overflow", "clip")
        .Attr("wrap", false)
        .PaddingHorizontal(2)
        .IconSize(10)
        .IconGap(4)
        .FontSize(kCaptionSize);
}

Node Transport(const State& s, const Dispatch& send, const Motion* selected) {
    if (!s.simulation_.enabled_) {
        return Build::Column().Gap(3).Children(
            Button("@physicsEnable", Bind(send, Command::WORLD_TOGGLE), "physics-power", kField)
                .Height(28)
                .IconSize(11)
                .IconGap(4)
                .FontSize(kCaptionSize)
                .Enabled(s.ViewportReady()),
            Label("@physicsWorldOff", kCaptionSize, kMuted).Attr("text-overflow", "ellipsis"));
    }
    const bool drop = selected && !selected->Baked() && selected->body_ == 0 &&
                      s.Movable(s.active_) && s.simulation_.gravity_[2] < 0;
    return Build::Column().Gap(3).Children(
        Row(4).Height(28).Children(
            Action(
                "physics-play", "@physicsPlay", "play", Bind(send, Command::PHYSICS_PREVIEW), true)
                .Enabled(s.ViewportReady()),
            Build::If(
                drop,
                [&] {
                    return Action(
                               "physics-drop",
                               "@physicsDrop",
                               "physics-drop",
                               Bind(send, Command::PHYSICS_DROP))
                        .Enabled(s.ViewportReady());
                }),
            Action(
                "physics-restore",
                "@physicsRestore",
                "physics-rewind",
                Bind(send, Command::PHYSICS_RESTORE))
                .Enabled(false)),
        Build::Column().Children(
            Label(Hint(s, selected), kCaptionSize, kMuted)
                .Id("physics-hint")
                .Attr("text-overflow", "ellipsis"),
            Build::If(drop, [&] { return DropChartView(s.animate_); })));
}

template <typename T>
int Match(const std::array<T, 3>& presets, const T& value) {
    return int(std::find(presets.begin(), presets.end(), value) - presets.begin());
}

Node Panel(const State& state, const Dispatch& send, const Participants& participants, bool scene) {
    const bool ready  = state.ViewportReady() && (scene || state.Movable(state.active_));
    const auto toggle = [&](Key name, Key id, Command command, bool enabled) {
        const auto title  = Translate(name);
        const auto action = Bind(send, command);
        return Build::Column().Width(39).Height(28).OnCreate<UI::ElementGroup>(
            [=, animate = state.animate_](UI::ElementGroup& host) {
                auto control = std::make_shared<UI::Switch>("", SkSize::Make(29, 16));
                control->SetSize("100%", "100%");
                control->SetAttribute("id", id);
                control->SetAttribute("accessibility-label", title);
                control->SetAttribute("button-color", kBlue);
                control->SetAttribute("off-track-color", Tone("#53545a", "#c2c9d2"));
                control->SetToggleAnimationEnabled(animate);
                control->SetChecked(enabled);
                control->SetEnabled(ready);
                control->SetOnCheckedChanged([action](bool) { action(); });
                host.AddChild(control);
            });
    };

    const auto row = [&](Key                label,
                         Command            command,
                         int                value,
                         std::array<Key, 3> names,
                         std::array<Key, 3> icons) {
        auto group = Row(3).Grow(3.25f).Attr("flex-basis", 0);
        for (int i = 0; i < 3; ++i) {
            const bool selected = value == i;
            group.Children(
                Button(
                    names[i],
                    Bind(send, command, i),
                    icons[i],
                    selected ? Tone("#304c6d", "#cfe4fe") : kField)
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Height(25)
                    .Radius(4)
                    .Attr("text-overflow", "clip")
                    .Attr("wrap", false)
                    .Attr("border-color", selected ? Tone("#5378a2", "#385271") : "transparent")
                    .Attr(
                        "hover-background",
                        selected ? Tone("#3b5b7d", "#cfe4fe") : Tone("#414247", "#dde2e9"))
                    .Color(selected ? Tone("#deedff", "#1b5599") : kText)
                    .PaddingHorizontal(1)
                    .IconSize(10)
                    .IconGap(3)
                    .FontSize(kCaptionSize)
                    .Enabled(ready));
        }
        return Row(6).Height(28).Children(Caption(label), std::move(group));
    };
    const auto scalar = [&](Key label, Command command, int value, Key units = "") {
        return Row(6).Height(27).Children(
            Label(label, kBodySize, kMuted)
                .Attr("text-overflow", "ellipsis")
                .Grow(1)
                .Attr("flex-basis", 0),
            Build::Column()
                .Height(27)
                .Grow(3.25f)
                .Attr("flex-basis", 0)
                .OnCreate<UI::ElementGroup>([=, name = Translate(label)](UI::ElementGroup& host) {
                    auto field = std::make_shared<TransformField>(
                        "physics-" + std::to_string(int(command)), name);
                    host.AddChild(field);
                    const bool gravity = units == " m/s²";
                    const bool kg      = units == " kg";
                    field->BindInteger(
                        value,
                        gravity ? -5000
                        : kg    ? 1
                                : 0,
                        gravity ? 5000
                        : kg    ? 10000
                                : 100,
                        std::string(units),
                        [send, command](float next) { send(command, int(next)); },
                        100);
                    field->SetEnabled(ready);
                }));
    };

    const auto& world = state.simulation_;
    if (scene) {
        const bool selected = participants.selected_ && participants.selected_->enabled_;
        const auto count    = participants.count_ == 1 ? Translate("@worldOne")
                                                       : std::to_string(participants.count_) + " " +
                                                          Translate("@worldCount");
        auto       controls = Row(6).Children(
            Label(count, kCaptionSize, kMuted),
            toggle("@worldRun", "world-enabled", Command::WORLD_TOGGLE, world.enabled_));
        const auto fields = [&] {
            return Build::Column()
                .Id("world-fields")
                .Attr("padding-bottom", 10)
                .Gap(6)
                .Children(
                    SectionRule(),
                    Build::If(
                        !selected,
                        [&] {
                            if (participants.moving_) {
                                return Transport(state, send, nullptr);
                            }
                            return Label(
                                       participants.count_ ? "@worldFixedOnly" : "@worldEmpty",
                                       kCaptionSize,
                                       kMuted)
                                .Attr("text-overflow", "ellipsis");
                        }),
                    row("@worldGravity",
                        Command::WORLD_GRAVITY_PRESET,
                        Match(Simulation::kGravity, world.gravity_),
                        {"@worldEarth", "@worldMoon", "@worldZero"},
                        {"globe", "physics-moon", "physics-zero"}),
                    scalar("@worldX", Command::WORLD_GRAVITY_X, world.gravity_[0], " m/s²"),
                    scalar("@worldY", Command::WORLD_GRAVITY_Y, world.gravity_[1], " m/s²"),
                    scalar("@worldZ", Command::WORLD_GRAVITY_Z, world.gravity_[2], " m/s²"),
                    row("@worldHz",
                        Command::WORLD_QUALITY,
                        world.quality_,
                        {"120", "240", "480"},
                        {"physics-low", "physics-mid", "physics-high"}),
                    SectionRule(),
                    Build::Column().Children(
                        Row(7).Height(28).Children(
                            Icon("grid3x3", 11),
                            Caption("@worldGround", kBodySize, kText),
                            toggle(
                                "@worldGround",
                                "world-ground",
                                Command::WORLD_GROUND,
                                world.ground_)),
                        RevealBody(
                            "ground",
                            Build::If(
                                world.ground_,
                                [&] {
                                    return Build::Column()
                                        .Id("ground-fields")
                                        .Attr("padding-top", 6)
                                        .Gap(6)
                                        .Children(
                                            scalar(
                                                "@physicsFriction",
                                                Command::WORLD_FRICTION,
                                                world.friction_),
                                            scalar(
                                                "@physicsBounce",
                                                Command::WORLD_BOUNCE,
                                                world.bounce_));
                                }))),
                    Button("@worldReset", Bind(send, Command::WORLD_RESET), "rotate-ccw", kField)
                        .IconSize(10)
                        .IconGap(4)
                        .Height(25)
                        .FontSize(kCaptionSize)
                        .Enabled(ready));
        };
        return SectionSurface()
            .Id("scene-physics")
            .Children(
                Row(5)
                    .Height(kSectionHeight)
                    .Children(SectionHeader("@worldTitle", "globe"), std::move(controls)),
                RevealBody("world", Build::If(world.enabled_, fields)));
    }

    const auto& m       = *participants.selected_;
    const bool  dynamic = m.body_ == 0;
    const auto  details = dynamic ? "@physicsAdvanced" : "@physicsCollision";
    const auto  shape   = m.shape_ == 1 || (!m.shape_ && state.objects_[state.active_].kind_ == 2)
                              ? "@physicsSphere"
                              : "@physicsBox";
    const auto  summary = (!m.shape_ ? Translate("@physicsAuto") + " · " : "") + Translate(shape);
    return SectionSurface()
        .Id("physics-settings")
        .Children(
            Row(6)
                .Height(kSectionHeight)
                .Children(
                    SectionHeader("@physicsTitle", "orbit"),
                    Build::If(
                        m.enabled_ && !m.Baked(),
                        [&] {
                            return Glyph(
                                       "rotate-ccw",
                                       "@physicsReset",
                                       Bind(send, Command::PHYSICS_RESET))
                                .Id("physics-reset")
                                .IconSize(11)
                                .Width(24)
                                .Height(24)
                                .Enabled(ready);
                        }),
                    toggle(
                        "@physicsTitle", "physics-enabled", Command::PHYSICS_ENABLED, m.enabled_)),
            RevealBody(
                "rigid-body", Build::If(m.enabled_, [&] {
                    if (m.Baked()) {
                        const auto count = Translate("@physicsBaked") + "   0 – " +
                                           std::to_string(m.baked_->rbegin()->first);
                        return Build::Column()
                            .Id("physics-fields")
                            .Gap(6)
                            .Attr("padding-bottom", 8)
                            .Children(
                                SectionRule(),
                                Transport(state, send, &m),
                                Row(6).Height(28).Children(
                                    Icon("lock-keyhole", 10),
                                    Caption(count, kCaptionSize, Tone("#a3dcca", "#147357")),
                                    Button(
                                        "@physicsRelease",
                                        Bind(send, Command::PHYSICS_BAKE),
                                        "lock-keyhole-open",
                                        kField)
                                        .Id("physics-unbake")
                                        .Height(25)
                                        .IconSize(10)
                                        .IconGap(4)
                                        .FontSize(kCaptionSize)
                                        .Enabled(ready)));
                    }
                    return Build::Column()
                        .Id("physics-fields")
                        .Gap(6)
                        .Attr("padding-bottom", 6)
                        .Children(
                            SectionRule(),
                            Transport(state, send, &m),
                            row("@physicsBody",
                                Command::PHYSICS_BODY,
                                m.body_,
                                {"@physicsDynamic", "@physicsStatic", "@physicsKinematic"},
                                {"move", "lock-keyhole", "diamond"}),
                            row("@physicsSurface",
                                Command::PHYSICS_SURFACE,
                                Match(Motion::kSurfaces, std::array{m.friction_, m.bounce_}),
                                {"@physicsNormal", "@physicsBouncy", "@physicsGlide"},
                                {"cube", "physics-bounce", "physics-glide"}),
                            Build::If(
                                dynamic,
                                [&] {
                                    return scalar(
                                        "@physicsMass", Command::PHYSICS_MASS, m.mass_, " kg");
                                }),
                            scalar("@physicsFriction", Command::PHYSICS_FRICTION, m.friction_),
                            scalar("@physicsBounce", Command::PHYSICS_BOUNCE, m.bounce_),
                            SectionRule(),
                            Row(6).Height(24).Children(
                                Caption(details, kBodySize, kText),
                                Label(summary, kCaptionSize, kMuted)),
                            Build::Column()
                                .Id("physics-advanced")
                                .Gap(6)
                                .Attr("padding-bottom", 5)
                                .Children(
                                    row("@physicsShape",
                                        Command::PHYSICS_SHAPE,
                                        m.shape_,
                                        {"@physicsAuto", "@physicsSphere", "@physicsBox"},
                                        {"snap", "shape-2", "box"}),
                                    Build::If(dynamic, [&] {
                                        return Build::Column().Gap(6).Children(
                                            scalar("@physicsDrag", Command::PHYSICS_DRAG, m.drag_),
                                            scalar("@physicsSpin", Command::PHYSICS_SPIN, m.spin_),
                                            SectionRule(),
                                            Row(6).Height(27).Children(
                                                Caption(
                                                    "0 – " + std::to_string(world.range_.end_) +
                                                        "  ·  " +
                                                        std::to_string(world.range_.fps_) + " fps",
                                                    kCaptionSize),
                                                Button(
                                                    "@physicsBake",
                                                    Bind(send, Command::PHYSICS_BAKE),
                                                    "save",
                                                    kField)
                                                    .Id("physics-bake")
                                                    .IconSize(10)
                                                    .IconGap(4)
                                                    .Height(25)
                                                    .FontSize(kCaptionSize)
                                                    .Enabled(ready && world.enabled_)));
                                    })));
                })));
}
}

/**
 * @brief Keep scene physics reachable by pinning even before the first body is enabled.
 * @param panels Receiving property column.
 * @param state Current viewport and simulation snapshot.
 * @param send Window-local command publisher.
 */
void AppendPhysicsSettings(Node& panels, const State& state, const Dispatch& send) {
    if (!state.ObjectViewport()) {
        return;
    }
    const auto participants = Inspect(state);
    const bool scene        = state.physics_pinned_ || participants.count_ > 0;
    if (participants.selected_) {
        /*
         * When the first body is enabled the scene controls join the same flow.
         * The closed slot contributes neither a card nor an extra section gap.
         */
        panels.Children(Build::Column()
                            .Attr("flex-shrink", 0)
                            .Children(
                                Panel(state, send, participants, false),
                                RevealBody("scene-settings", Build::If(scene, [&] {
                                               return Build::Column()
                                                   .Attr("padding-top", kPanelGap)
                                                   .Children(
                                                       Panel(state, send, participants, true));
                                           }))));
    } else if (scene) {
        panels.Children(Panel(state, send, participants, true));
    }
}

std::function<void(int)> BindBakeProgress(UI::ElementGroup& root) {
    std::weak_ptr<UI::Element> weak = root.FindViewById("physics-bake");
    if (weak.expired()) {
        return {};
    }
    return [weak, last = -1](int pct) mutable {
        if (last == pct) {
            return;
        }
        last = pct;
        if (auto button = weak.lock()) {
            button->SetTextContent(
                Translate("@physicsCancelBake") + "  " + std::to_string(pct) + "%");
        }
    };
}

std::function<void(PreviewStatus)> BindPhysicsControls(UI::ElementGroup& root, const State& state) {
    using Weak      = std::weak_ptr<UI::Element>;
    const Weak play = root.FindViewById("physics-play");
    if (play.expired()) {
        return {};
    }
    const Weak    bake     = root.FindViewById("physics-bake");
    const Weak    drop     = root.FindViewById("physics-drop");
    const Weak    restore  = root.FindViewById("physics-restore");
    const Weak    hint     = root.FindViewById("physics-hint");
    const Motion* selected = state.Single() && state.selected_objects_.contains(state.active_) &&
                                     unsigned(state.active_) < state.objects_.size()
                                 ? &state.objects_[state.active_].motion_
                                 : nullptr;
    const Key     help     = Hint(state, selected && selected->enabled_ ? selected : nullptr);
    return [=, ready = state.ViewportReady()](PreviewStatus status) {
        const bool baking   = status == PreviewStatus::BAKING;
        const bool running  = status == PreviewStatus::PLAYING;
        const bool testing  = status == PreviewStatus::DROPPING;
        const bool paused   = status == PreviewStatus::PAUSED;
        const bool measured = status == PreviewStatus::MEASURED;
        const auto update   = [](const Weak& control, Key caption, Key icon, bool primary) {
            if (const auto button = control.lock()) {
                const auto title = Translate(caption);
                button->SetTextContent(title);
                button->SetAttribute("button-color", primary ? kBlue : kField);
                button->SetAttribute(
                    "hover-background", primary ? kBlueHover : Tone("#414247", "#dde2e9"));
                button->SetAttribute(
                    "pressed-background", primary ? kBluePressed : Tone("#293443", "#cfdced"));
                button->SetAttribute("accessibility-label", title);
                button->SetAttribute("svg-icon", LoadIconSource(icon, SK_ColorWHITE));
            }
        };
        update(
            play,
            running  ? "@physicsPause"
            : paused ? "@physicsContinue"
                     : "@physicsPlay",
            running ? "physics-pause" : "play",
            !testing);
        update(
            drop,
            testing ? "@physicsCancel" : "@physicsDrop",
            testing ? "square" : "physics-drop",
            testing);
        update(
            restore,
            measured ? "@physicsClear" : "@physicsRestore",
            measured ? "close" : "physics-rewind",
            false);
        update(
            bake,
            baking ? "@physicsCancelBake" : "@physicsBake",
            baking ? "square" : "save",
            baking);
        if (const auto button = play.lock()) {
            button->SetEnabled(ready && !baking);
        }
        if (const auto button = drop.lock()) {
            button->SetEnabled(ready && !baking);
        }
        if (const auto button = restore.lock()) {
            button->SetEnabled(ready && !baking && status != PreviewStatus::IDLE);
        }
        if (const auto text = hint.lock()) {
            text->SetTextContent(Translate(
                baking                            ? "@physicsBaking"
                : testing                         ? "@physicsDropping"
                : running                         ? "@physicsPlaying"
                : paused                          ? "@physicsPaused"
                : measured                        ? "@physicsMeasureHelp"
                : status == PreviewStatus::FAILED ? "@physicsFailed"
                                                  : help));
        }
    };
}
}
