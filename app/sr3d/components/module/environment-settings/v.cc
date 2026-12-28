/**
 * @file v.cc
 * @brief Share image-based and ambient illumination across both lighting workspaces.
 */
#include "v.h"
#include "../toggle-cell/v.h"
#include "../inspector-reveal/v.h"
#include "../section/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../ibl-presets/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../light-color/v.h"
#include "../light-slider/v.h"
#include "../panorama-cell/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Bind the two indirect light sources to the active document.
 * @param state Read-only presentation snapshot.
 * @param send Window-local event sink.
 * @return One inspector card with an optional viewport preview switch.
 */
Node EnvironmentSettings(const State& state, const Dispatch& send) {
    const auto& rig    = state.lighting_;
    const bool  ready  = state.LightsReady();
    const auto  toggle = [&](Key key, Command command, bool on) {
        return Glyph(on ? "eye" : "eye-off", key, Bind(send, command))
            .Id("ambient-toggle")
            .Width(24)
            .Height(24)
            .IconSize(14)
            .Enabled(ready);
    };
    auto replace = Button("@iblChange", Bind(send, Command::IBL_LOAD), "folder-open", kField)
                       .Id("hdr-replace")
                       .Height(24)
                       .Radius(5)
                       .PaddingHorizontal(7)
                       .FontSize(kCaptionSize)
                       .IconGap(4)
                       .IconSize(13)
                       .Attr("accessibility-label", Translate("@hdrOpen"))
                       .Enabled(ready);
    auto content = Build::Column().Children(
        IblPresets(state, send),
        PanoramaCell(state, send),
        RevealBody(
            "ibl",
            Build::If(
                bool(rig.panorama_),
                [&] {
                    return Build::Column()
                        .Attr("padding-top", 7)
                        .Gap(2)
                        .Children(
                            LightSlider(
                                "@lightEnergy",
                                rig.ibl_energy_,
                                0,
                                300,
                                " %",
                                Command::IBL_ENERGY,
                                send,
                                ready),
                            LightSlider(
                                "@rotation",
                                rig.rotation_,
                                0,
                                360,
                                "°",
                                Command::IBL_ROTATION,
                                send,
                                ready));
                })),
        Build::Column().Attr("padding-top", 8).Children(SectionRule()),
        Row(7).Height(34).Children(
            Icon("lightbulb", 15),
            Label("@ambient", kHeadingSize),
            Space(),
            toggle("@ambient", Command::AMBIENT_TOGGLE, rig.ambient_on_)),
        RevealBody(
            "ambient",
            Build::If(
                rig.ambient_on_,
                [&] {
                    return Build::Column().Gap(2).Children(
                        LightColor(rig.ambient_, Command::AMBIENT_COLOR, send),
                        LightSlider(
                            "@lightEnergy",
                            rig.energy_,
                            0,
                            300,
                            " %",
                            Command::POWER,
                            send,
                            ready));
                })),
        Build::If(state.mode_ == Mode::OBJECT, [&] {
            return Build::Column()
                .Attr("padding-top", 8)
                .Gap(4)
                .Children(
                    SectionRule(),
                    ToggleCell(
                        "@lightPreview",
                        rig.enabled_,
                        Bind(send, Command::SCENE_LIGHTING),
                        {},
                        ready));
        }));
    return Section("@iblTitle", "globe", std::move(content), std::move(replace))
        .Id("environment-settings");
}

}
