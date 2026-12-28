/**
 * @file shaded-surface.cc
 * @brief Swap display-only normals while keeping selection, transforms and source identity.
 */

#include "shaded-surface.h"
#include "components/nerion/scene/mesh.h"

namespace XOS::Sr3d::Detail {

/** @brief Bind exactly one render revision, including every sculpt tile. */
ShadedSurface::ShadedSurface(
    const std::shared_ptr<Nerion::Object3D>& root,
    std::shared_ptr<const TileLayout>        layout)
    : layout_(std::move(layout)) {
    Collect(root);
}

/** @brief Detaching a revision never leaves split indices in an editable mesh. */
ShadedSurface::~ShadedSurface() {
    stop_.request_stop();
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        if (const auto node = targets_[i].lock()) {
            node->SetGeometry(sources_[i]);
        }
    }
}

/** @brief Preserve draw order across nested glTF scene nodes. */
void ShadedSurface::Collect(const std::shared_ptr<Nerion::Object3D>& node) {
    if (const auto mesh = std::dynamic_pointer_cast<Nerion::Mesh>(node)) {
        const auto& geometry = mesh->GetGeometry();
        if (!geometry->IsLine() && !geometry->Vertices().empty()) {
            triangles_ += (geometry->Indices().empty() ? geometry->Vertices().size()
                                                       : geometry->Indices().size()) /
                          3;
            sources_.push_back(geometry);
            targets_.push_back(mesh);
        }
    }
    for (const auto& child : node->Children()) {
        Collect(child);
    }
}

/** @brief The cage reader walks original triangle buffers only, even while a result is pending. */
const Nerion::Geometry* ShadedSurface::Source(const Nerion::Mesh& mesh) const noexcept {
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        if (targets_[i].lock().get() == &mesh) {
            return sources_[i].get();
        }
    }
    return nullptr;
}

/** @brief The evaluator is only touched on a single designated sequence. */
std::shared_ptr<NormalFans> ShadedSurface::Request(int angle, bool dragging) {
    if (dragging && !dragging_) {
        ++gesture_;
    }
    dragging_ = dragging;
    if (requested_ == angle) {
        return {};
    }
    requested_ = angle;
    if (angle == displayed_) {
        return {};
    }
    if (!plan_) {
        plan_ = std::make_shared<NormalFans>(sources_, layout_);
    }
    return plan_;
}

/**
 * @brief Show completed intermediate frames during one continuous drag, even on dense objects.
 * @details The single worker finishes in order. Release, cancellation and undo close the gesture
 *          before checking for a duplicate angle, so late previews cannot undo the final value.
 */
bool ShadedSurface::Present(int angle, const NormalFans::Pieces& result, std::uint64_t gesture) {
    const bool preview = gesture && gesture == Gesture() && requested_ != displayed_;
    if ((!preview && angle != requested_) || angle == displayed_ ||
        targets_.size() != result.size()) {
        return false;
    }
    bool changed = false;
    for (std::size_t i = 0; i < targets_.size(); ++i) {
        if (const auto node = targets_[i].lock(); node && node->GetGeometry() != result[i]) {
            node->SetGeometry(result[i]);
            changed = true;
        }
    }
    displayed_ = angle;
    RetainCache(retain_);
    return changed;
}

/** @brief A retained display needs no adjacency until the next gesture. */
void ShadedSurface::RetainCache(bool retain) {
    retain_ = retain;
    if (requested_ == displayed_ && (!retain_ || displayed_ < 0)) {
        plan_.reset();
    }
}

}
