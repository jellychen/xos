/**
 * @file v.cc
 * @brief Keep long mesh counts legible across desktop locales.
 */

#include "v.h"
#include "../base/mesh-count.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../icon/v.h"
#include "app/sr3d/model/mesh-version.h"
#include "components/nerion/scene/geometry.h"

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Keep localized counts readable over light geometry, without covering empty space.
 * @param text Localized, single-line status or count.
 * @return Content-sized non-interactive overlay aligned to the right inset.
 */
Node Readout(Key text) {
    return Row(0).Children(
        Space(),
        Row(0)
            .Height(20)
            .PaddingHorizontal(7)
            .Radius(5)
            .Background(Tone("#b3141517", "#eef0f1f4"))
            .Attr("flex-shrink", 1)
            .Children(Label(text, kCaptionSize, Tone("#e1e2e5", "#3e4754"), "right")
                          .Id("mesh-counts")
                          .Attr("flex-shrink", 1)));
}

/**
 * @brief Format mesh statistics for the currently displayed geometry.
 * @param vertices Number of displayed vertices.
 * @param triangles Number of displayed triangles.
 * @return Right-aligned localized readout.
 */
std::string Counts(std::size_t vertices, std::size_t triangles) {
    return MeshCount(vertices) + " " + Translate("@vertices") + " · " + MeshCount(triangles) + " " +
        Translate("@triangles");
}
}

/**
 * @brief Prefer current load feedback over stale document counts.
 * @param state Last UI snapshot.
 * @return A non-interactive caption.
 */
Node MeshReadout(const State& state) {
    if (state.object_remesh_ && state.preview_) {
        return Readout("@rmPending");
    }
    if (state.preview_) {
        const auto& item     = state.objects_[state.active_];
        const auto& display  = *state.preview_->display_;
        const auto  vertices = state.preview_original_ ? item.vertices_ : display.Vertices().size();
        const auto  triangles =
            state.preview_original_ ? item.triangles_ : display.Indices().size() / 3;
        return Readout(Counts(vertices, triangles));
    }
    if (!state.file_status_.empty()) {
        return Readout(state.file_status_);
    }
    if (state.importing_ || state.import_failed_) {
        return Row(0).Children(
            Space(),
            Row(6)
                .Height(20)
                .PaddingHorizontal(8)
                .Radius(6)
                .Background(Tone("#dc19191b", "#eef0f1f4"))
                .Children(
                    Icon(state.importing_ ? "refresh-cw" : "circle-help", 13),
                    Label(
                        state.importing_ ? "@modelLoading" : "@modelFailed",
                        kCaptionSize,
                        state.importing_ ? kText : Tone("#ffb88a", "#9a4705"))));
    }
    return Readout(VisibleCounts(state));
}

std::string VisibleCounts(const State& state) {
    if (state.SurfaceEditing()) {
        const auto& version = state.surface_.candidate_ ? state.surface_.candidate_
                                                        : state.objects_[state.active_].version_;
        size_t faces = 0, edges = 0;
        for (const auto& piece : version->surface_->pieces_) {
            faces += piece.faces_;
            edges += piece.edges_.size();
        }
        return MeshCount(faces) + " " + Translate("@face") + " · " +
               MeshCount(edges) + " " + Translate("@line");
    }
    if (state.RepairActive() || (state.Isolated() && state.Single())) {
        const auto& item = state.objects_[state.active_];
        if (item.vertices_) {
            return Counts(item.vertices_, item.triangles_);
        }
    }
    if (state.mode_ == Mode::OBJECT) {
        auto vertices  = state.vertices_;
        auto triangles = state.triangles_;
        bool visible   = false;
        for (int i = 0; i < static_cast<int>(state.objects_.size()); ++i) {
            if (!state.Visible(i)) {
                vertices -= std::min(vertices, state.objects_[i].vertices_);
                triangles -= std::min(triangles, state.objects_[i].triangles_);
            } else {
                visible = true;
            }
        }
        return visible ? Counts(vertices, triangles) : Counts(0, 0);
    }
    return Counts(state.vertices_, state.triangles_);
}

}
