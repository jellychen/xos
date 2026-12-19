/**
 * @file op-enumerator.cc
 * @brief Partitions face components and preserves their directed edge attributes.
 */

#include "op.h"

#include "surface/scoped-recycler.h"
#include "surface/remap-properties.h"

#include <limits>

namespace XOS::TS::Surface::StatisticsOps {

/**
 * @brief Counts edge-connected face components and optionally appends independent meshes.
 * @param container Optional destination. Existing entries are retained on success or failure.
 * @return Component count, or zero for empty or invalid input.
 */
size_t OP::PropagateConnected(std::vector<std::shared_ptr<Mesh>>* container) {
    if (!mesh_->FacesCount()) {
        return 0;
    }

    /*
     * Mark each face on discovery. Zero is a real component index, so the
     * unseen sentinel must be distinct even when deleted slots are present.
     */
    constexpr size_t    kUnseen = std::numeric_limits<size_t>::max();
    std::vector<size_t> labels(mesh_->FacesSize(), kUnseen);
    std::vector<Face>   pending;
    size_t              count = 0;
    for (auto seed : mesh_->Faces()) {
        if (labels[seed.Index()] != kUnseen) {
            continue;
        }
        labels[seed.Index()] = count;
        pending.push_back(seed);
        while (!pending.empty()) {
            const auto face = pending.back();
            pending.pop_back();
            for (auto h : mesh_->Halfedges(face)) {
                const auto next = mesh_->GetFace(mesh_->OppositeHalfedge(h));
                if (next.IsValid() && labels[next.Index()] == kUnseen) {
                    labels[next.Index()] = count;
                    pending.push_back(next);
                }
            }
        }
        ++count;
    }
    if (!container) {
        return count;
    }
    if (count == 1) {
        container->push_back(mesh_->MakeSnapshot());
        return count;
    }

    /*
     * Build in source face order. A manifold vertex belongs to exactly one
     * component, allowing one shared lookup table for all local vertex IDs.
     */
    const Surface::Detail::ScopedRecycler scope;
    std::vector<std::vector<Face>>        groups(count);
    for (auto f : mesh_->Faces()) {
        groups[labels[f.Index()]].push_back(f);
    }
    std::vector<std::shared_ptr<Mesh>> parts;
    parts.reserve(count);
    std::vector<Vertex> mapped(mesh_->VerticesSize());
    std::vector<Vertex> loop;
    std::vector<size_t> vertices, edges, sides, faces;
    for (const auto& group : groups) {
        auto part = std::make_shared<Mesh>();
        vertices.clear();
        faces.clear();
        for (auto face : group) {
            loop.clear();
            for (auto v : mesh_->Vertices(face)) {
                auto& local = mapped[v.Index()];
                if (!local.IsValid()) {
                    local = part->AddVertex(mesh_->GetPosition(v));
                    vertices.push_back(v.Index());
                }
                loop.push_back(local);
            }
            if (!part->AddFace(loop).IsValid()) {
                return 0;
            }
            faces.push_back(face.Index());
        }

        /*
         * Match both directed sides, including the empty side of a boundary.
         * Gather custom columns only after all four slot maps are complete.
         */
        edges.resize(part->EdgesSize());
        sides.resize(part->HalfedgesSize());
        for (auto edge : part->Edges()) {
            const auto   h = part->GetHalfedge(edge, 0);
            const Vertex from(vertices[part->FromVertex(h).Index()]);
            const Vertex to(vertices[part->ToVertex(h).Index()]);
            const auto   source = mesh_->FindHalfedge(from, to);
            if (!source.IsValid()) {
                return 0;
            }
            edges[edge.Index()]                      = mesh_->GetEdge(source).Index();
            sides[h.Index()]                         = source.Index();
            sides[part->OppositeHalfedge(h).Index()] = mesh_->OppositeHalfedge(source).Index();
        }
        Surface::Detail::RemapProperties(mesh_->vprops_, &part->vprops_, vertices);
        Surface::Detail::RemapProperties(mesh_->eprops_, &part->eprops_, edges);
        Surface::Detail::RemapProperties(mesh_->hprops_, &part->hprops_, sides);
        Surface::Detail::RemapProperties(mesh_->fprops_, &part->fprops_, faces);
        parts.push_back(std::move(part));
    }
    container->insert(container->end(), parts.begin(), parts.end());
    return count;
}

}
