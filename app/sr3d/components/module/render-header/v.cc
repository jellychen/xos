/**
 * @file v.cc
 * @brief Expose render quality, look development and the camera inspector.
 */

#include "v.h"
#include "../base/toolbar-menu.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "../action-layer/v.h"
#include "../icon/v.h"
#include "../label/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep the camera accessible independently of the selected rendering tier.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @param width Available logical window width.
 * @return A detached declaration owned by the caller.
 */
Node RenderHeader(const State& state, const Dispatch& send, float width) {
    const bool material = state.tab_ == 0 && !state.LampSelected();
    const bool lamp     = state.LampSelected() && state.tab_ == 0;
    const bool compact  = width < 1090.f;
    const auto tool =
        [&](Key label, Key icon, Command command, bool on, bool secondary = false, int value = 0) {
            const bool glyph = compact || (secondary && width < 1320.f);
            return Button(
                       glyph ? "" : label,
                       Bind(send, command, value),
                       icon,
                       on ? kBlue : "transparent")
                .Id("tip-" + std::string(label))
                .Attr("accessibility-label", Translate(label))
                .Height(28)
                .Radius(6)
                .PaddingHorizontal(glyph ? 7 : 9)
                .Attr("raised", false)
                .IconSize(15)
                .IconGap(5);
        };

    // The same menu selects an existing lamp or inserts one, including at the lamp limit.
    auto lights = Row(5)
                      .Height(28)
                      .PaddingHorizontal(8)
                      .Radius(6)
                      .Background(lamp ? kSelected : "transparent")
                      .Opacity(state.LightsReady() ? 1.f : .42f)
                      .Children(
                          Icon("lightbulb", 15),
                          Build::If(!compact, [] { return Label("@light", kBodySize); }),
                          Icon("chevron-down", 11),
                          ActionLayer("@light", Bind(send, kLightMenu.command_))
                              .Id(kLightMenu.trigger_)
                              .Enabled(state.LightsReady()));

    auto tabs = Row(2).Radius(8).Padding(3).Background(Tone("#19191b", "#eef0f3")).Children(
        tool("@material", "palette", Command::MATERIAL, material),
        std::move(lights),
        tool("@environment", "globe", Command::ENVIRONMENT, state.tab_ == 1),
        tool("@camera", "camera", Command::CAMERA, state.tab_ == 3));
    return Row(8)
        .Id("render-tools")
        .Children(
            tool(
                "@renderOptions",
                "settings2",
                state.tier_ == RenderTier::TRACE ? Command::TRACE : Command::RENDER,
                state.tab_ == 2,
                false,
                int(state.tier_)),
            std::move(tabs),
            Build::If(material && state.CanFinish(), [&] {
                return Row(4).Children(
                    HeaderDivider(),
                    tool("@pbrPick", "pipette", Command::FINISH_SAMPLE, state.eyedropper_, true),
                    tool(
                        "@pbrCompare",
                        "pbr-split",
                        Command::FINISH_COMPARE,
                        state.finish_split_ != 0,
                        true));
            }));
}

}
