/**
 * @file v.cc
 * @brief Control interactive and final GPU sampling, path depth and denoising.
 */

#include "v.h"
#include "../section/v.h"
#include "../inspector-reveal/v.h"
#include "../light-slider/v.h"
#include "../layout/v.h"
#include "../render-controls/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Control interactive and final GPU sampling, path depth and denoising.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node TraceSettings(const State& state, const Dispatch& send) {
    auto presets = Row(1).Radius(7).Padding(3).Background(Tone("#161618", "#ffffff"));
    constexpr std::array names{"@traceDraft", "@traceStudio", "@traceFine"};
    constexpr std::array icons{"trace-draft", "trace-studio", "trace-fine"};
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto& preset = kTracePresets[i];
        presets.Children(RenderChoice(
            names[i],
            icons[i],
            Bind(send, Command::TRACE_PRESET, int(i)),
            state.samples_ == preset.samples_ && state.bounces_ == preset.bounces_));
    }
    auto denoise =
        RenderToggle("@denoise", state.denoise_, Bind(send, Command::DENOISE), "wand-sparkles");
    return Section(
        "@traceSettings",
        "aperture",
        Build::Column()
            .Id("render-trace-settings")
            .Gap(6)
            .Children(
                Build::Column().Children(
                    RenderToggle(
                        "@liveTrace",
                        state.trace_preview_,
                        Bind(send, Command::TRACE_VIEWPORT),
                        "eye"),
                    RevealBody(
                        "trace-sampling",
                        Build::If(
                            state.trace_preview_,
                            [&] {
                                return Build::Column()
                                    .Attr("padding-top", 3)
                                    .Children(LightSlider(
                                        "@previewSamples",
                                        state.preview_samples_,
                                        1,
                                        128,
                                        " spp",
                                        Command::TRACE_PREVIEW_SAMPLES,
                                        send));
                            }))),
                SectionRule(),
                std::move(presets),
                Build::Column().Gap(2).PaddingVertical(2).Children(
                    LightSlider(
                        "@finalSamples", state.samples_, 16, 256, " spp", Command::SAMPLES, send),
                    LightSlider("@bounces", state.bounces_, 1, 16, "", Command::BOUNCES, send)),
                SectionRule(),
                std::move(denoise)));
}
}
