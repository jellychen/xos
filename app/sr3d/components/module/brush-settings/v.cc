/**
 * @file v.cc
 * @brief Adjust stroke spacing and edge falloff independently.
 */

#include "v.h"
#include "../section/v.h"
#include "../inspector-reveal/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "../brush-value/v.h"
#include "../property-cell/v.h"
#include "../base/sculpt-bar.h"
#include "../brush-button/v.h"
#include "../toggle-cell/v.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Adjust stroke spacing and edge falloff independently.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node BrushSettings(const State& state, const Dispatch& send) {
    const SculptBar bar(state.edit_width_, state.brush_, state.PreviousBrush() >= 0);
    const auto      title    = state.brush_ == 37 || state.brush_ == 38
                                   ? std::string("@stroke")
                                   : "@brush" + std::to_string(state.brush_);
    const bool      modified = state.CurrentProfile() != kBrushDefaults[state.brush_];
    /*
     * Boundary deformation needs an editable rim. Explain the constraint
     * without changing the artist's boundary protection or document history.
     */
    const auto tool = kBrushes[state.brush_];
    const bool rim  = tool == SculptTool::BOUNDARY || tool == SculptTool::BEND_BOUNDARY_CLOTH ||
                     tool == SculptTool::TWIST_BOUNDARY_CLOTH;
    const bool displacement =
        tool == SculptTool::ERASE_DISPLACEMENT || tool == SculptTool::SMEAR_DISPLACEMENT;
    const bool silhouette = tool == SculptTool::GRAB_SILHOUETTE;
    auto       extra =
        Build::Column()
            .Id("stroke-options")
            .Gap(2)
            .Children(
                ToggleCell("@surfaceOnly", state.surface_only_, Bind(send, Command::SURFACE_ONLY)),
                ToggleCell(
                    "@lockBoundary", state.lock_boundary_, Bind(send, Command::LOCK_BOUNDARY)),
                Build::If(
                    !bar.pressure_ && bar.strength_pressure_,
                    [&] {
                        return ToggleCell(
                            "@pressureStrength",
                            state.pressure_strength_,
                            Bind(send, Command::PRESSURE_STRENGTH));
                    }),
                Build::If(!bar.pressure_, [&] {
                    return ToggleCell(
                        "@pressureRadius",
                        state.pressure_radius_,
                        Bind(send, Command::PRESSURE_RADIUS));
                }));
    auto reset = Glyph("rotate-ccw", "@resetBrush", Bind(send, Command::RESET_BRUSH, state.brush_))
                     .Id("reset-brush")
                     .Width(25)
                     .Height(25)
                     .IconSize(14)
                     .Enabled(modified);
    auto settings = Build::Column().Gap(3).Children(
        Build::If(
            rim || tool == SculptTool::TWIST || displacement || silhouette,
            [&] {
                const bool blocked = rim && state.lock_boundary_;
                const auto hint    = blocked        ? "@brushRimLocked"
                                     : rim          ? "@brushRim"
                                     : displacement ? "@brushDisplaced"
                                     : silhouette   ? "@brushSide"
                                                    : "@brushTwist";
                return Label(hint, kCaptionSize, blocked ? Tone("#ffbf75", "#9a4705") : kMuted)
                    .Id("brush-gesture")
                    .Height("auto")
                    .Attr("wrap", true)
                    .Attr("padding-bottom", 4);
            }),
        PropertyCell(
            "@spacing",
            BrushValue("@spacing", state.spacing_, 1, 100, " %", Command::BRUSH_SPACING, send)),
        PropertyCell(
            "@falloff",
            BrushValue("@falloff", state.falloff_, 0, 100, " %", Command::BRUSH_FALLOFF, send)),
        PropertyCell(
            "@stabilizer",
            BrushValue("@stabilizer", state.stabilizer_, 0, 120, " px", Command::STABILIZER, send)),
        Build::If(
            !state.HasSculptLevels(),
            [&] {
                const auto ratio = [&] {
                    return PropertyCell(
                        "@edgeRatio",
                        BrushValue(
                            "@edgeRatio",
                            state.density_,
                            5,
                            75,
                            " %",
                            Command::BRUSH_DENSITY,
                            send));
                };
                if (state.brush_ == 17) {
                    return ratio();
                }
                return Build::Column().Children(
                    ToggleCell(
                        "@adaptiveSculpt",
                        state.adaptive_,
                        Bind(send, Command::ADAPTIVE),
                        {},
                        true,
                        "adaptive-thumb"),
                    RevealBody("edge-ratio", Build::If(state.adaptive_, [&] {
                                   return Build::Column().Attr("padding-top", 3).Children(ratio());
                               })));
            }),
        SectionRule(),
        std::move(extra));
    /*
     * The mask panel already owns its additive and subtractive shapes.
     * Switching direction here is idempotent, even on a double click.
     */
    const auto direction = [&](bool reverse) {
        const bool active = state.invert_brush_ == reverse;
        return Glyph(
                   reverse ? "minus" : "plus",
                   reverse ? "@invertSculpt" : "@brushForward",
                   [send, active] {
                       if (!active) {
                           send(Command::INVERT_BRUSH, 0);
                       }
                   },
                   active)
            .Id(reverse ? "brush-reverse" : "brush-forward")
            .Width(27)
            .Height(22)
            .Radius(4)
            .IconSize(14)
            .Attr("raised", false);
    };
    auto heading = Row(7).Height(40).Children(
        BrushStamp(state.brush_, 26),
        Label(title, kHeadingSize, kText)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Attr("text-vertical-align", "ink-center")
            .Attr("text-overflow", "ellipsis"),
        Build::If(
            state.brush_ != 37,
            [&] {
                return Row(1).Padding(2).Radius(6).Background(kChrome).Children(
                    direction(false), direction(true));
            }),
        std::move(reset));
    return SectionSurface()
        .Id("brush-settings")
        .Children(
            std::move(heading),
            SectionRule(),
            Build::Column()
                .Attr("padding-top", 6)
                .Attr("padding-bottom", 8)
                .Children(std::move(settings)));
}

}
