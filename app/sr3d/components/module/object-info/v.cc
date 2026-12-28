/**
 * @file v.cc
 * @brief Exact solid conversion and constant-time editable topology readouts.
 */
#include "v.h"
#include "../base/mesh-count.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../section/v.h"
#include "../task-progress/v.h"
#include "app/sr3d/model/surface/model.h"

#include <cmath>
#include <cstdio>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Align one numeric column with the adjacent counts.
 * @param key Localized caption.
 * @param count Actual model count.
 * @return Compact value and caption.
 */
Node Metric(Key key, std::size_t count) {
    return Build::Column().Grow(1).Attr("flex-basis", 0).Gap(3).Children(
        Label(MeshCount(count), 14, kText, "center").Attr("text-overflow", "ellipsis"),
        Label(key, kCaptionSize, kMuted, "center").Attr("wrap", true).Height("auto"));
}

/**
 * @brief Pair a flexible caption with an aligned result.
 * @param key Localized property.
 * @param value Measured value or status.
 * @param ink Semantic result color.
 * @return One wrapping detail row.
 */
Node DetailRow(Key key, Key value, Key ink = kText) {
    return Row(6).Attr("min-height", 21).Children(
        Label(key, kCaptionSize, kMuted).Grow(1).Attr("flex-basis", 0)
            .Attr("wrap", true).Height("auto"),
        Label(value, kBodySize, ink));
}

/**
 * @brief Show verified statistics only for the exact version returned by Turbo Shape.
 * @param item Selected scene row.
 * @return Mesh properties without scanning the polygon stream on the main thread.
 */
Node MeshInfo(const SceneObject& item) {
    const auto& version = item.version_;
    const auto  cage    = version ? version->cage_ : nullptr;
    const bool  solid   = cage && version->certified_solid_.lock() == version;
    auto counts = Row(4).Children(Metric("@vertices", cage ? cage->points_.size() : item.vertices_));
    if (solid) {
        counts.Children(SectionRule(true), Metric("@line", cage->corners_.size() / 2));
    } else {
        counts.Children(SectionRule(true), Metric("@triangles", item.triangles_));
    }
    auto body = Build::Column().Gap(6);
    if (cage) {
        counts.Children(SectionRule(true), Metric("@face", cage->offsets_.size() - 1));
    }
    body.Children(std::move(counts));
    if (solid) {
        // The conversion contract allows only rings with three or four corners.
        const auto faces = cage->offsets_.size() - 1;
        const auto quads = cage->corners_.size() - 3 * faces;
        char ratio[32]{};
        std::snprintf(ratio, sizeof(ratio), "%.1f%%", 100. * double(quads) / double(faces));
        body.Children(SectionRule(), DetailRow("@objQuads", ratio, kAccent),
                      DetailRow("@objMix", MeshCount(quads) + " / " + MeshCount(faces - quads)),
                      DetailRow("@objDegenerate", "0 / 0"));
    }
    auto badge = Row(4);
    if (solid) {
        badge.Children(Icon("circle-check", 13),
                       Label("@objClosed", kCaptionSize, Tone("#81d8ae", "#116e47")));
    }
    return Section("@objMesh", "tree-mesh", std::move(body), std::move(badge)).Id("object-info");
}

}

/**
 * @brief Preserve independent curves and sheets by rejecting partial solid conversions.
 * @param state Current document.
 * @param send Window command publisher.
 * @return Object inspector.
 */
Node ObjectInfo(const State& state, const Dispatch& send) {
    const auto& item = state.objects_[state.active_];
    if (!state.HasSurface()) {
        return MeshInfo(item);
    }
    const auto& source = *item.version_->surface_;
    std::size_t solids = 0;
    std::size_t faces  = 0;
    double area = 0;
    bool measured = true;
    for (const auto& piece : source.pieces_) {
        solids += piece.kind_ == SurfaceKind::SOLID;
        faces += piece.faces_;
        measured &= piece.areas_.size() == piece.faces_;
        for (double value : piece.areas_) {
            measured &= value > 0;
            area += value;
        }
    }
    const bool whole = solids && solids == source.pieces_.size() && source.curves_.empty();
    auto body = Build::Column().Gap(8).Children(
        Row(3).Children(Metric("@cadBody", solids), SectionRule(true),
                        Metric("@face", faces), SectionRule(true),
                        Metric("@objSheets", source.pieces_.size() - solids)),
        SectionRule());
    if (measured && area > 0 && std::isfinite(area)) {
        char text[64]{};
        std::snprintf(text, sizeof(text), "%.2f mm²", area);
        body.Children(DetailRow("@objArea", text));
    }
    const auto hint = [&](Key text) {
        return Label(text, kCaptionSize, Tone("#ffc077", "#984805")).Attr("wrap", true).Height("auto");
    };
    if (!whole) {
        body.Children(hint("@objOpen"));
    } else if (state.converting_solid_) {
        body.Children(Row(6).Children(Icon("remesh-quad", 14), Label("@objBusy", kCaptionSize)),
                      TaskProgress(state.animate_),
                      Button("@cancel", Bind(send, Command::CANCEL_SOLID_MESH), "close", kField)
                          .Height(30).Id("solid-cancel"));
    } else {
        if (state.solid_failed_) {
            body.Children(hint("@objFailed"));
        }
        body.Children(Primary("@objConvert", "remesh-quad", Bind(send, Command::SOLID_TO_MESH))
                          .Height(32).Radius(6).Id("solid-convert")
                          .Enabled(state.CanEdit() && state.ObjectReady() && !state.RepairActive()));
    }
    return Section("@objSurface", "cad-ruled", std::move(body),
                   Label("CAD", kCaptionSize, kMuted)).Id("object-info");
}

}
