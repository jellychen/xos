/**
 * @file v.cc
 * @brief Edit the focused source while retaining the environment controls.
 */
#include "v.h"
#include "../section/v.h"
#include "../light-color/v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include "../layout/v.h"
#include <cmath>
#include "../light-slider/v.h"
#include "app/sr3d/components/module/base/light-label.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Edit the focused source while retaining the environment controls.
 * @param state Window snapshot.
 * @param send Window event publisher.
 * @return Detached control declaration.
 */
Node LightSettings(const State& state, const Dispatch& send) {
    const auto& lamp = state.lighting_.lamps_[state.active_light_];
    // Keep the name visible while adjusting one of several lamps of the same type.
    const auto title    = LampTitle(state.scene_, lamp.kind_, state.active_light_);
    const bool ready    = state.LightsReady();
    const bool lit      = state.lighting_.enabled_ || state.mode_ == Mode::RENDER;
    const bool sun      = lamp.kind_ == Lamp::DIRECTIONAL;
    const int  extent   = std::clamp(int(lamp.Reference() * 2.f), 800, 5000);
    const int  distance = std::max(1, int(std::round(lamp.distance_)));
    const int  radius   = std::clamp(int(lamp.Reference() * 3.f), 1200, 100000000);
    auto       actions  = Row(2).Children(
        Build::If(lamp.hidden_, [] { return Label("@lampHidden", kCaptionSize, Tone("#efbd7e", "#9a4705")); }),
        Glyph("focus", "@frameSelection", Bind(send, Command::VIEW_FRAME))
            .Id("light-focus")
            .IconSize(14)
            .Width(26)
            .Height(26)
            .Enabled(ready && lit && !lamp.hidden_),
        Glyph(
            lamp.hidden_ ? "eye-off" : "eye",
            lamp.hidden_ ? "@showLamp" : "@hideLamp",
            Bind(send, Command::SHOW_LIGHT, state.active_light_))
            .Id("light-visibility")
            .IconSize(14)
            .Width(26)
            .Height(26)
            .Enabled(ready),
        Glyph("rotate-ccw", "@resetLamp", Bind(send, Command::LIGHT_RESET))
            .Id("light-reset")
            .IconSize(14)
            .Width(26)
            .Height(26)
            .Enabled(ready));
    auto controls = Build::Column().Gap(2).Children(
        LightColor(lamp.color_, Command::LIGHT_COLOR, send),
        LightSlider("@lightEnergy", lamp.energy_, 0, 500, " %", Command::LIGHT_ENERGY, send),
        Build::If(
            lamp.kind_ == Lamp::SPOT,
            [&] {
                return LightSlider(
                    "@lightCone", lamp.angle_, 1, 85, "°", Command::LIGHT_CONE, send);
            }),
        Build::If(
            lamp.kind_ == Lamp::AREA,
            [&] {
                return Build::Column().Gap(2).Children(
                    LightSlider(
                        "@width",
                        lamp.width_,
                        1,
                        std::max(extent, lamp.width_),
                        " mm",
                        Command::LIGHT_WIDTH,
                        send),
                    LightSlider(
                        "@height",
                        lamp.height_,
                        1,
                        std::max(extent, lamp.height_),
                        " mm",
                        Command::LIGHT_HEIGHT,
                        send));
            }),
        Build::Column().PaddingVertical(6).Children(SectionRule()),
        Row(6).Height(20).Children(
            Icon("rotate3d", 14),
            Label(sun ? "@lightDirection" : "@lightPosition", kCaptionSize, kMuted)),
        LightSlider(
            "@azimuth",
            int(std::round(lamp.azimuth_)),
            -180,
            180,
            "°",
            Command::LIGHT_HEADING,
            send),
        LightSlider(
            "@lightElevation",
            int(std::round(lamp.elevation_)),
            -90,
            90,
            "°",
            Command::LIGHT_ELEVATION,
            send),
        Build::If(!sun, [&] {
            return LightSlider(
                "@meshDistance",
                distance,
                1,
                std::max(radius, distance),
                " mm",
                Command::LIGHT_DISTANCE,
                send);
        }));
    return Section(title, kLampIcons[lamp.kind_], std::move(controls), std::move(actions))
        .Id("light-settings");
}

}
