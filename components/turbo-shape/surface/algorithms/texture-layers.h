/**
 * @file texture-layers.h
 * @brief Enumerates and promotes authored texture layers without merging face seams.
 */

#ifndef TS_SURFACE_ALGORITHMS_TEXTURE_LAYERS_H
#define TS_SURFACE_ALGORITHMS_TEXTURE_LAYERS_H

#include "surface/mesh.h"

#include <string>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Visits each native or named UV layer once, including corner-only fields.
 * @param source Borrowed control mesh. Its property set must remain stable during traversal.
 * @param visit Receives the vertex-domain name and a zero sample of the declared value type.
 */
template <class Visit>
void EachTextureLayer(const Mesh& source, const Visit& visit) {
    if (source.HasVertexProperty("v:tex") || source.HasHalfedgeProperty("h:tex")) {
        visit("v:tex", TexCoord(0));
    }
    for (const auto& name : source.VertexProperties()) {
        if (name == "v:topo:uv" || name.starts_with("v:uv:")) {
            visit(name, glm::vec2(0));
        }
    }
    for (auto name : source.HalfedgeProperties()) {
        if (name == "h:topo:uv" || name.starts_with("h:uv:")) {
            name.front() = 'v';
            if (!source.HasVertexProperty(name)) {
                visit(name, glm::vec2(0));
            }
        }
    }
}

/**
 * @brief Extends a vertex chart to corners while retaining any existing seam values.
 * @param mesh Private working version with previously validated texture types.
 * @param name Property name in the vertex domain, including the prefix.
 * @return Authored or promoted corner chart, empty when the layer is absent.
 */
template <class T>
HalfedgeProperty<T> CornerChart(Mesh& mesh, std::string name) {
    const auto vertices = mesh.GetVertexProperty<T>(name);
    name.front()        = 'h';
    if (auto corners = mesh.GetHalfedgeProperty<T>(name)) {
        return corners;
    }
    if (!vertices) {
        return {};
    }

    /*
     * Each occupied halfedge stores the sample at its destination, including
     * the last vertex of a polygon whose representative is not its first edge.
     */
    auto corners = mesh.AddHalfedgeProperty<T>(name, T(0));
    for (auto h : mesh.Halfedges()) {
        corners.Set(h, vertices[mesh.ToVertex(h)]);
    }
    return corners;
}

}

#endif
