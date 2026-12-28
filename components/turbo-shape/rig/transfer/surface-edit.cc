/**
 * @file surface-edit.cc
 * @brief Preserves rig provenance through optional halfedge modeling operations.
 */

#include "surface-edit.h"

#include <stdexcept>

namespace XOS::TS::Rig {

/**
 * @brief Recreates logical vertices, indexed face loops and independent corner UV charts.
 * @param session Bound rig.
 * @return Owned edit mesh or null on an incomplete conversion.
 */
std::shared_ptr<Surface::Mesh> OpenSurface(const Session& session) {
    const auto rest = session.Rest();
    if (!rest) {
        return {};
    }
    auto mesh    = std::make_shared<Surface::Mesh>();
    auto origins = mesh->AddVertexProperty<Base::VertexStencil>(Base::kVertexStencil);
    Surface::VertexProperty<glm::vec2>   uv;
    Surface::VertexProperty<glm::vec3>   color;
    Surface::HalfedgeProperty<glm::vec2> charts;
    if (!rest->VerticesUv().Empty()) {
        uv = mesh->AddVertexProperty<glm::vec2>("v:topo:uv");
    }
    if (!rest->VerticesColor().Empty()) {
        color = mesh->AddVertexProperty<glm::vec3>("v:topo:color");
    }
    if (!rest->FacesVerticesUv().Empty()) {
        charts = mesh->AddHalfedgeProperty<glm::vec2>("h:topo:uv");
    }
    std::vector<Surface::Vertex> vertices;
    vertices.reserve(rest->Vertices().Count());
    for (uint32_t i = 0; i < rest->Vertices().Count(); ++i) {
        const auto p = rest->GetPosition(i);
        const auto v = mesh->AddVertex(p.x, p.y, p.z);
        vertices.push_back(v);
        origins.Set(v, Base::VertexStencil(rest->GetUID(), i));
        if (uv) {
            uv.Set(v, rest->VerticesUv().Data()[i]);
        }
        if (color) {
            color.Set(v, rest->VerticesColor().Data()[i]);
        }
    }

    /*
     * A halfedge ring may start at any corner. Match destinations by vertex ID
     * inside each original polygon so seams never borrow another face's UV.
     */
    const auto sizes  = rest->FacesVerticesCount().View(),
               starts = rest->FacesVerticesStart().View();
    std::vector<Surface::Vertex> loop;
    std::vector<size_t>          corners(charts ? vertices.size() : 0);
    size_t                       offset = 0;
    try {
        for (size_t f = 0; f < sizes.size(); ++f) {
            const size_t start = starts.empty() ? offset : starts[f];
            loop.clear();
            for (size_t i = start; i < start + sizes[f]; ++i) {
                const auto v = vertices[rest->FacesIndices().Data()[i]];
                loop.push_back(v);
                if (charts) {
                    corners[v.Index()] = i;
                }
            }
            const auto face = mesh->AddFace(loop);
            if (!face.IsValid()) {
                return {};
            }
            if (charts) {
                for (auto h : mesh->Halfedges(face)) {
                    const auto source = corners[mesh->ToVertex(h).Index()];
                    charts.Set(h, rest->FacesVerticesUv().Data()[source]);
                }
            }
            offset += sizes[f];
        }
    } catch (const std::logic_error&) {
        return {};
    }
    return mesh->IsManifoldSurface(true) ? mesh : nullptr;
}

/**
 * @brief Compacts live handles and resolves source stencils against the exact rest version.
 * @param session Destination binding and animation.
 * @param mesh Independently edited halfedge mesh.
 * @return Result of one atomic remap.
 */
Result CommitSurface(Session& session, const Surface::Mesh& mesh) {
    const auto rest    = session.Rest();
    const auto origins = mesh.GetVertexProperty<Base::VertexStencil>(Base::kVertexStencil);
    if (!rest || !origins) {
        return {Status::MAPPING_REQUIRED};
    }
    if (!mesh.IsManifoldSurface(true) || mesh.HalfedgesCount() >= UINT32_MAX) {
        return {Status::UNSAFE_MESH};
    }
    const auto uv     = mesh.GetVertexProperty<glm::vec2>("v:topo:uv");
    const auto color  = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
    const auto charts = mesh.GetHalfedgeProperty<glm::vec2>("h:topo:uv");
    if ((!uv && !rest->VerticesUv().Empty()) || (!color && !rest->VerticesColor().Empty()) ||
        (!charts && !rest->FacesVerticesUv().Empty())) {
        return {Status::MAPPING_REQUIRED};
    }

    const auto count = mesh.VerticesCount(), corners = mesh.HalfedgesCount();
    Soup       edited(
        count,
        0,
        color ? count : 0,
        uv ? count : 0,
        0,
        corners,
        0,
        mesh.FacesCount(),
        charts ? corners : 0);
    VertexMap             map(*rest);
    std::vector<uint32_t> compact(mesh.VerticesSize(), UINT32_MAX);
    uint32_t              index = 0;
    for (auto v : mesh.Vertices()) {
        if (!map.Blend(origins[v].Sources(rest->GetUID()))) {
            return {Status::MAPPING_REQUIRED, index};
        }
        const auto& p                   = mesh.GetPosition(v);
        edited.Vertices().Data()[index] = {p[0], p[1], p[2]};
        if (uv) {
            edited.VerticesUv().Data()[index] = uv[v];
        }
        if (color) {
            edited.VerticesColor().Data()[index] = color[v];
        }
        compact[v.Index()] = index++;
    }

    size_t cursor = 0, face = 0;
    for (auto f : mesh.Faces()) {
        const auto first = cursor;
        for (auto h : mesh.Halfedges(f)) {
            if (cursor >= corners) {
                return {Status::UNSAFE_MESH};
            }
            edited.FacesIndices().Data()[cursor] = compact[mesh.ToVertex(h).Index()];
            if (charts) {
                edited.FacesVerticesUv().Data()[cursor] = charts[h];
            }
            ++cursor;
        }
        edited.FacesVerticesCount().Data()[face++] = cursor - first;
    }
    if (cursor != corners) {
        return {Status::UNSAFE_MESH};
    }
    if (!rest->FacesNormal().Empty()) {
        edited.CalcFacesNormal();
    }
    if (!rest->VerticesNormal().Empty()) {
        edited.CalcVerticesNormal();
    }
    return session.Remap(edited, map);
}

}
