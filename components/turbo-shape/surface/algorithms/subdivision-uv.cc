/**
 * @file subdivision-uv.cc
 * @brief Installs user-provided UV samples in live vertex and face corner order.
 */

#include "subdivision-uv.h"

#include <string>

namespace XOS::TS::Surface {

/**
 * @brief Validates packed UVs and installs them in a private property directory.
 * @param mesh Control cage receiving the data.
 * @param uv Borrowed domains, either of which can be empty.
 * @param layer Named chart or the default topology chart.
 * @return Whether all supplied coordinates were accepted.
 */
bool SetSubdivisionUV(Mesh& mesh, const SubdivisionUV& uv, std::string_view layer) {
    if (uv.Empty()) {
        return true;
    }
    if (!mesh.IsManifoldSurface()) {
        return false;
    }
    size_t corners = 0;
    if (!uv.corners_.empty()) {
        for (auto face : mesh.Faces()) {
            corners += mesh.Valence(face);
        }
    }
    if (!uv.Valid(mesh.VerticesCount(), corners)) {
        return false;
    }
    const std::string suffix     = layer.empty() ? ":topo:uv" : ":uv:" + std::string(layer);
    const auto        vertexName = "v" + suffix, cornerName = "h" + suffix;
    auto              work = mesh.MakeSnapshot();
    if (!uv.vertices_.empty()) {
        if (mesh.HasVertexProperty(vertexName) && !mesh.GetVertexProperty<glm::vec2>(vertexName)) {
            return false;
        }
        auto   values = work->EnsureVertexProperty<glm::vec2>(vertexName, glm::vec2(0));
        size_t i      = 0;
        for (auto vertex : mesh.Vertices()) {
            values.Set(vertex, uv.vertices_[i++]);
        }
    }
    if (!uv.corners_.empty()) {
        if (mesh.HasHalfedgeProperty(cornerName) &&
            !mesh.GetHalfedgeProperty<glm::vec2>(cornerName)) {
            return false;
        }
        auto   values = work->EnsureHalfedgeProperty<glm::vec2>(cornerName, glm::vec2(0));
        size_t i      = 0;
        for (auto face : mesh.Faces()) {
            for (auto side : mesh.Halfedges(face)) {
                values.Set(side, uv.corners_[i++]);
            }
        }
    }
    mesh = *work;
    return true;
}

}
