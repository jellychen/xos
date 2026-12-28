/**
 * @file v.cc
 * @brief Group brush radius, pressure strength and symmetry controls.
 */

#include "v.h"
#include "../mirror-axes/v.h"
#include "../layout/v.h"
#include "../button/v.h"
#include "../brush-value/v.h"
#include "../sculpt-shortcuts/v.h"
#include "../recent-brushes/v.h"
#include "../base/sculpt-bar.h"
#include "../label/v.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Group brush radius, pressure strength and symmetry controls.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node SculptHeader(const State& state, const Dispatch& send) {
    if (state.preview_) {
        const auto tab = [&](Key key, bool source) {
            auto choose = [send, source, current = state.preview_original_] {
                if (source != current) {
                    send(Command::AUDIT_COMPARE, 0);
                }
            };
            return Button(
                       key,
                       choose,
                       source ? "mesh" : "grid3x3",
                       source == state.preview_original_ ? kBlue : "transparent")
                .Id(source ? "compare-source" : "compare-result");
        };
        return Row(8).Children(
            Label("@voxel", kHeadingSize, kText),
            Row(2).Background(kPanel).Radius(8).Padding(2).Children(
                tab("@sourceMesh", true), tab("@voxelResult", false)));
    }
    if (state.mesh_busy_ && state.remesh_) {
        return Row(8).Children(Label("@sculptRunning", kBodySize, kMuted));
    }
    const SculptBar bar(state.edit_width_, state.brush_, state.PreviousBrush() >= 0);
    const auto      recent = [&] {
        return Build::If(bar.recent_, [&] {
            return Row(12).Children(HeaderDivider(), RecentBrushes(state, send));
        });
    };
    if (state.brush_ == 37 && state.mask_shape_ != 0) {
        const auto tab = [&](bool through) {
            return Button(
                       through ? "@maskDepthAll" : "@maskDepthFront",
                       Bind(send, Command::MASK_THROUGH, int(through)),
                       through ? "edit-xray" : "eye",
                       state.mask_through_ == through ? kBlue : "transparent")
                .IconSize(15)
                .Height(27);
        };
        return Row(12).Children(
            Row(2).Background(kPanel).Radius(8).Padding(2).Children(tab(false), tab(true)),
            Build::If(
                bar.axes_,
                [&] { return Row(12).Children(HeaderDivider(), MirrorAxes(state, send)); }),
            Build::If(
                bar.tools_,
                [&] { return Row(12).Children(HeaderDivider(), SculptShortcuts(state, send)); }),
            recent());
    }
    /*
     * A pen switch belongs to its own field. Keep the hit target separate
     * from scrubbing, so changing pressure never nudges the numeric value.
     */
    const auto field = [&](bool strength) {
        const Key  label   = strength ? "@strength" : "@radius";
        const auto command = strength ? Command::BRUSH_STRENGTH : Command::BRUSH_RADIUS;
        const auto unit    = strength ? " %" : " px";
        auto       value   = BrushValue(
            label,
            strength ? state.strength_ : state.radius_,
            strength ? 0 : 1,
            strength ? 100 : 180,
            unit,
            command,
            send);
        return Row(7).Children(
            Label(label, kBodySize, kMuted).Attr("text-vertical-align", "ink-center"),
            Row(3).Children(
                std::move(value).Width(bar.track_),
                Build::If(bar.pressure_ && (!strength || bar.strength_pressure_), [&] {
                    const bool enabled =
                        strength ? state.pressure_strength_ : state.pressure_radius_;
                    return Glyph(
                               "brush-pressure",
                               strength ? "@pressureStrength" : "@pressureRadius",
                               Bind(
                                   send,
                                   strength ? Command::PRESSURE_STRENGTH
                                            : Command::PRESSURE_RADIUS),
                               enabled)
                        .Id(strength ? "strength-pressure" : "radius-pressure")
                        .Width(26)
                        .Height(27)
                        .Radius(5)
                        .IconSize(15)
                        .Attr("raised", false)
                        .Attr("hover-border-color", "transparent")
                        .Background(enabled ? kBlue : Tone("#303034", "#e8ecf2"));
                })));
    };
    return Row(11).Children(
        field(false),
        HeaderDivider(),
        field(true),
        Build::If(
            bar.axes_, [&] { return Row(12).Children(HeaderDivider(), MirrorAxes(state, send)); }),
        Build::If(
            bar.tools_,
            [&] { return Row(12).Children(HeaderDivider(), SculptShortcuts(state, send)); }),
        recent());
}

}
