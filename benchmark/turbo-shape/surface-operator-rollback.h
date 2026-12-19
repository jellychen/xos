/**
 * @file surface-operator-rollback.h
 * @brief Exercises editor-owned snapshots independently of all latency measurements.
 */

#ifndef TS_TEST_SURFACE_OPERATOR_ROLLBACK_H
#define TS_TEST_SURFACE_OPERATOR_ROLLBACK_H

#include "surface-state.h"
#include "surface-topology.h"

#include <surface/history.h>

#include <bit>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace XOS::TS::Test {

/**
 * @brief Populates user selection columns and UV seams in addition to the four identity tags.
 * @param mesh Labeled input before the user's first snapshot.
 */
inline void AddHistoryAttributes(Surface::Mesh& mesh) {
    const auto mark = [](auto selection, const auto& elements) {
        for (auto item : elements) {
            selection.Set(item, item.Index() % 3 == 0);
        }
    };
    mark(mesh.AddVertexProperty<bool>("v:selected"), mesh.Vertices());
    mark(mesh.AddHalfedgeProperty<bool>("h:selected"), mesh.Halfedges());
    mark(mesh.AddEdgeProperty<bool>("e:selected"), mesh.Edges());
    mark(mesh.AddFaceProperty<bool>("f:selected"), mesh.Faces());
    auto uv = mesh.AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    for (auto h : mesh.Halfedges()) {
        uv.Set(h, {float(h.Index() % 67) / 67, float(h.Index() % 17) / 17});
    }
    auto vertexUV = mesh.AddVertexProperty<glm::vec2>("v:topo:uv");
    auto color    = mesh.AddVertexProperty<glm::vec3>("v:topo:color");
    for (auto v : mesh.Vertices()) {
        const float t = float(v.Index() % 127) / 127;
        vertexUV.Set(v, {t, 1 - t});
        color.Set(v, {t, .25f, 1 - t});
    }
    mesh.MakeEffectiveFacesVerticesNormal();
}

/**
 * @brief Serializes flags, selection, color, UV and normals without hashing or rounding.
 * @param mesh Active or retained version. Include physical slots even after deletion.
 * @return Bitwise property record separate from SurfaceState.
 */
inline std::vector<uint32_t> HistoryAttributes(const Surface::Mesh& mesh) {
    using namespace Surface;
    std::vector<uint32_t> data;
    data.reserve(
        9 * mesh.VerticesSize() + 4 * mesh.FacesSize() + 3 * mesh.HalfedgesSize() +
        mesh.EdgesSize());
    const auto flags = [&](auto mask, auto handle, size_t count) {
        RequireSurface(bool(mask), "Lost a selection column");
        for (size_t i = 0; i < count; ++i) {
            data.push_back(mask[decltype(handle)(i)] ? 1 : 0);
        }
    };
    flags(mesh.GetVertexProperty<bool>("v:selected"), Vertex{}, mesh.VerticesSize());
    flags(mesh.GetHalfedgeProperty<bool>("h:selected"), Halfedge{}, mesh.HalfedgesSize());
    flags(mesh.GetEdgeProperty<bool>("e:selected"), Edge{}, mesh.EdgesSize());
    flags(mesh.GetFaceProperty<bool>("f:selected"), Face{}, mesh.FacesSize());

    const auto values = [&](auto column, auto handle, size_t count, size_t components) {
        RequireSurface(bool(column), "Lost a UV, color or normal column");
        for (size_t i = 0; i < count; ++i) {
            const auto& value = column[decltype(handle)(i)];
            for (size_t k = 0; k < components; ++k) {
                const auto bits =
                    std::bit_cast<std::array<uint32_t, sizeof(value[k]) / 4>>(value[k]);
                data.insert(data.end(), bits.begin(), bits.end());
            }
        }
    };
    values(mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv"), Halfedge{}, mesh.HalfedgesSize(), 2);
    values(mesh.GetVertexProperty<glm::vec2>("v:topo:uv"), Vertex{}, mesh.VerticesSize(), 2);
    values(mesh.GetVertexProperty<glm::vec3>("v:topo:color"), Vertex{}, mesh.VerticesSize(), 3);
    values(mesh.GetVertexProperty<Normal>("v:normal"), Vertex{}, mesh.VerticesSize(), 3);
    values(mesh.GetFaceProperty<Normal>("f:normal"), Face{}, mesh.FacesSize(), 3);
    return data;
}

/**
 * @brief Independent value copy of all columns in the history fixtures, including deleted slots.
 */
struct HistoryEvidence {
    std::vector<uint32_t> state_, attributes_;

    /**
     * @brief Reads the live surface before it is shared or edited.
     * @param mesh Labeled fixture.
     * @param extended False only for recordings with four identity labels and no other columns.
     */
    explicit HistoryEvidence(const Surface::Mesh& mesh, bool extended = true)
        : state_(SurfaceState(mesh)) {
        if (extended) {
            attributes_ = HistoryAttributes(mesh);
        }
    }

    /**
     * @brief Checks all words and the live halfedge graph after a transition.
     * @param mesh Restored or retained version.
     */
    void Verify(const Surface::Mesh& mesh) const {
        CheckManifold(mesh);
        RequireSurface(SurfaceState(mesh) == state_, "Changed slot, coordinate, label or schema");
        if (!attributes_.empty()) {
            RequireSurface(
                HistoryAttributes(mesh) == attributes_, "Changed history attribute bits");
        }
    }
};

/**
 * @brief Holds the caller's original snapshot and independent word-for-word evidence.
 */
class RollbackCheck final {
public:

    /**
     * @brief Captures the version before the operation or first drag.
     * @param active Labeled surface owned by the simulated editor.
     */
    explicit RollbackCheck(const std::shared_ptr<Surface::Mesh>& active)
        : before_(*active),
          history_(active, 2),
          start_(history_.MakeSnapshot()),
          saved_(active->MakeSnapshot()) {
        before_.Verify(*active);
    }

    /**
     * @brief Restores the parent and redo versions, with a sibling write between them.
     * @param active Live object, reassigned in place so cached editors see the change.
     * @param name Operation label for independent cross-build comparison.
     */
    void Verify(Surface::Mesh& active, const char* name) {
        const HistoryEvidence result(active);
        const auto            finish = history_.MakeSnapshot();
        auto                  redo   = active.MakeSnapshot();
        result.Verify(active);
        before_.Verify(*saved_);
        RequireSurface(result.state_ != before_.state_, "No effect from the edit");
        RequireSurface(history_.Rollback(start_), "Missing retained parent");
        before_.Verify(active);
        RequireSurface(active.SharesStateWith(*saved_), "Undo lost COW sharing");

        /*
         * Mutate both a coordinate and independent columns on the restored branch.
         * Neither the saved input nor the forthcoming redo may follow this write.
         */
        const auto v = *active.Vertices().begin();
        const auto h = active.GetHalfedge(v);
        active.SetPosition(v, active.GetPosition(v) + Surface::Point(.0625, 0, 0));
        auto selection = active.GetVertexProperty<bool>("v:selected");
        selection.Set(v, !selection[v]);
        active.GetHalfedgeProperty<glm::vec2>("h:topo:uv").Set(h, {-1, -2});
        CheckManifold(active);
        RequireSurface(history_.Rollback(finish), "Missing retained result");
        result.Verify(active);
        before_.Verify(*saved_);
        RequireSurface(active.SharesStateWith(*redo), "Redo lost COW sharing");
        std::fprintf(
            stderr,
            "rollback,%s,%zu,%zu,%016llx,%016llx,%016llx,%016llx\n",
            name,
            saved_->FacesCount(),
            active.FacesCount(),
            static_cast<unsigned long long>(SurfaceDigest(before_.state_)),
            static_cast<unsigned long long>(SurfaceDigest(result.state_)),
            static_cast<unsigned long long>(SurfaceDigest(before_.attributes_)),
            static_cast<unsigned long long>(SurfaceDigest(result.attributes_)));
    }

private:

    /**
     * @brief Original branch and independent baseline words, retained outside the operator.
     */
    HistoryEvidence                before_;
    Surface::History               history_;
    Surface::History::SnapshotId   start_;
    std::shared_ptr<Surface::Mesh> saved_;
};

}

#endif
