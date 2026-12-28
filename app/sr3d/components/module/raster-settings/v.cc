/**
 * @file v.cc
 * @brief Expose only settings supported by the selected raster path.
 */

#include "v.h"

#include "../render-controls/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../section/v.h"

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Present the discrete values supported by the renderer as a single segmented field.
 * @param name Localized caption for the supported values.
 * @param command Setting to update.
 * @param value Current numeric setting.
 * @param values Legal values in order.
 * @param send Command publisher for this window.
 * @return Caption and mutually exclusive choices.
 */
Node Choices(
    Key                        name,
    Command                    command,
    int                        value,
    std::initializer_list<int> values,
    const Dispatch&            send) {
    auto controls = Row(1).Background(Tone("#161618", "#ffffff")).Padding(3).Radius(7);
    for (const int n : values) {
        const bool msaa = command == Command::RASTER_MSAA;
        const auto text = std::to_string(n) + (msaa ? "×" : "");
        const auto icon = msaa ? "msaa-" + std::to_string(n) : "grid3x3";
        controls.Children(RenderChoice(text, icon, Bind(send, command, n), value == n)
                              .Attr("accessibility-label", Translate(name) + " " + text));
    }
    return Build::Column().Gap(5).PaddingVertical(3).Children(
        Label(name, kBodySize, kMuted).Height(18), std::move(controls));
}

}

/**
 * @brief Separate the editing path from screen-space lighting.
 * @param state Read-only scene quality settings.
 * @param send Window-local command publisher.
 * @return The active engine's controls.
 */
Node RasterControls(const State& state, const Dispatch& send) {
    const auto& raster = state.raster_;
    if (state.tier_ == RenderTier::NORMAL) {
        return Section(
            "@renderNormal",
            "cube",
            Build::Column()
                .Id("render-normal-settings")
                .Gap(5)
                .Children(
                    Choices("@renderMsaa", Command::RASTER_MSAA, raster.msaa_, {1, 2, 4, 8}, send),
                    SectionRule(),
                    RenderToggle(
                        "@renderShadows",
                        raster.shadows_,
                        Bind(send, Command::RASTER_SHADOWS),
                        "light-sun"),
                    RenderToggle(
                        "@renderGuides",
                        state.render_guides_,
                        Bind(send, Command::LIGHT_GUIDES),
                        "grid3x3")));
    }
    return Section(
        "@renderHigh",
        "diamond",
        Build::Column()
            .Id("render-high-settings")
            .Gap(3)
            .Children(
                RenderToggle(
                    "@renderIndirect",
                    raster.indirect_,
                    Bind(send, Command::HIGH_INDIRECT),
                    "light-dawn"),
                RenderToggle(
                    "@renderContact",
                    raster.contact_,
                    Bind(send, Command::HIGH_CONTACT),
                    "light-point"),
                RenderToggle(
                    "@renderReflections",
                    raster.reflections_,
                    Bind(send, Command::HIGH_REFLECTIONS),
                    "diamond"),
                SectionRule(),
                Choices(
                    "@renderShadowSize",
                    Command::HIGH_SHADOW_SIZE,
                    raster.shadow_size_,
                    {512, 1024, 2048},
                    send)));
}

}
