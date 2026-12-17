/**
 * @file isolate.cc
 * @brief Isolate for halfedge mesh.
 */

#include "isolate.h"

#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this isolate.
 * @param mesh Shared mesh handle passed by reference.
 * @throws std::invalid_argument Chamfer::E::Isolate mesh is null.
 */
Isolate::Isolate(std::shared_ptr<Mesh>& mesh) : mesh_(mesh) {
    if (!mesh_) {
        throw std::invalid_argument("Chamfer::E::Isolate mesh is null");
    }
}

/**
 * @brief Checks for selected edges.
 * @return True if selected edges is available.
 */
bool Isolate::HasSelectedEdges() const {
    return !selected_edges_.empty();
}

/**
 * @brief Adds the selected edge.
 * @param halfedge Directed halfedge in the active mesh.
 */
void Isolate::AddSelectedEdge(const Halfedge& halfedge) {
    if (!mesh_ || !mesh_->Available(halfedge)) {
        return;
    }
    AddSelectedEdge(mesh_->GetEdge(halfedge));
}

/**
 * @brief Adds the selected edge.
 * @param edge Edge to process.
 */
void Isolate::AddSelectedEdge(const Edge& edge) {
    if (!mesh_ || !IsValidBevelEdge(mesh_.get(), &edge)) {
        return;
    }
    const auto found = std::find(selected_edges_.begin(), selected_edges_.end(), edge);
    if (found == selected_edges_.end()) {
        selected_edges_.emplace_back(edge);
    }
}

/**
 * @brief Creates a bevel along the selected geometry.
 * @param offset Displacement or starting offset.
 * @return True if the requested operation succeeds.
 */
bool Isolate::Bevel(float offset) {
    if (!mesh_ || offset <= 0.0f || selected_edges_.empty()) {
        return false;
    }
    BevelOptions options;
    options.width_          = offset;
    options.segments_count_ = 1;
    /*
     * Invalid previews must leave the last committed flat and rounded versions
     * available for interactive undo and further segment adjustments.
     */
    auto preview = BevelEdges(mesh_.get(), selected_edges_, &options);
    if (!preview) {
        return false;
    }
    offset_ = offset;
    mesh_0_ = std::move(preview);
    mesh_1_.reset();
    return true;
}

/**
 * @brief Rounds the junction of consecutive segments with a fillet.
 * @param segmentsCount Number of segments along the generated profile.
 * @return True if the requested operation succeeds.
 */
bool Isolate::FilletRoundCorner(size_t segmentsCount) {
    if (!mesh_ || offset_ <= 0.0f || selected_edges_.empty() || segmentsCount < 2 ||
        segmentsCount > 128) {
        return false;
    }
    BevelOptions options;
    options.width_          = offset_;
    options.segments_count_ = segmentsCount;
    auto preview            = BevelEdges(mesh_.get(), selected_edges_, &options);
    if (!preview) {
        return false;
    }
    mesh_1_ = std::move(preview);
    return true;
}

/**
 * @brief Restores the initial state.
 */
void Isolate::Reset() {
    mesh_0_ = nullptr;
    mesh_1_ = nullptr;
    selected_edges_.clear();
    offset_ = 0.0f;
}

/**
 * @brief Retrieves the bevel.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Isolate::GetBevel() const {
    return mesh_0_;
}

/**
 * @brief Retrieves the bevel and fillet round corner.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Isolate::GetBevelAndFilletRoundCorner() const {
    return mesh_1_;
}

/**
 * @brief Returns the mesh associated with this operation.
 * @return Shared ownership of the resulting mesh.
 */
std::shared_ptr<Mesh> Isolate::GetMesh() const {
    if (mesh_1_) {
        return mesh_1_;
    }
    if (mesh_0_) {
        return mesh_0_;
    }

    return mesh_;
}

}
