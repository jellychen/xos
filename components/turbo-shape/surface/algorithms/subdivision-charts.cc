/**
 * @file subdivision-charts.cc
 * @brief Parametric UV transfer without cross-seam averaging or geometric reprojection.
 */

#include "subdivision-charts.h"

#include <cmath>
#include <type_traits>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Finds existing chart columns independently in both domains.
 * @param mesh Working version.
 */
SubdivisionCharts::SubdivisionCharts(const Mesh& mesh)
    : native_{
          mesh.GetVertexProperty<TexCoord>("v:tex"),
          mesh.GetHalfedgeProperty<TexCoord>("h:tex")} {
    typed_ = (!mesh.HasVertexProperty("v:tex") || native_.vertices_) &&
             (!mesh.HasHalfedgeProperty("h:tex") || native_.corners_);
    for (const auto& name : mesh.VertexProperties()) {
        if (name == "v:topo:uv" || name.starts_with("v:uv:")) {
            if (auto values = mesh.GetVertexProperty<glm::vec2>(name)) {
                layers_.push_back({values, {}});
            } else {
                typed_ = false;
            }
        }
    }
    for (const auto& name : mesh.HalfedgeProperties()) {
        if (name == "h:topo:uv" || name.starts_with("h:uv:")) {
            if (auto values = mesh.GetHalfedgeProperty<glm::vec2>(name)) {
                layers_.push_back({{}, values});
            } else {
                typed_ = false;
            }
        }
    }
}

/**
 * @brief Scans only the texture data that will participate in interpolation.
 * @param mesh Validated owner of the chart handles.
 * @return True if every active sample can be used.
 */
bool SubdivisionCharts::Valid(const Mesh& mesh) const {
    const auto finite = [](const auto& value) {
        return std::isfinite(value[0]) && std::isfinite(value[1]);
    };
    const auto valid = [&](const auto& layer) {
        if (layer.vertices_) {
            for (auto v : mesh.Vertices()) {
                if (!finite(layer.vertices_[v])) {
                    return false;
                }
            }
        }
        if (layer.corners_) {
            for (auto h : mesh.Halfedges()) {
                if (!mesh.IsBoundary(h) && !finite(layer.corners_[h])) {
                    return false;
                }
            }
        }
        return true;
    };
    if (!typed_ || !valid(native_)) {
        return false;
    }
    for (const auto& layer : layers_) {
        if (!valid(layer)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Uses equal endpoint weights even when a smooth geometric sample moved off the edge.
 * @param mesh Current split ring.
 * @param edge Original edge.
 * @param inserted Inserted opposite halfedge.
 */
void SubdivisionCharts::Split(const Mesh& mesh, Edge edge, Halfedge inserted) {
    Each([&](auto& chart) {
        const auto first = mesh.GetHalfedge(edge, 0);
        const auto half  = [](const auto& a, const auto& b) { return a * 0.5f + b * 0.5f; };
        if (auto& values = chart.vertices_) {
            values.Set(
                mesh.ToVertex(first),
                half(values[mesh.FromVertex(first)], values[mesh.FromVertex(inserted)]));
        }
        if (auto& values = chart.corners_) {
            for (auto h : {first, inserted}) {
                if (!mesh.IsBoundary(h)) {
                    values.Set(h, half(values[mesh.PrevHalfedge(h)], values[mesh.NextHalfedge(h)]));
                }
            }
        }
    });
}

/**
 * @brief Averages original samples in double precision, skipping inserted midpoints.
 * @param mesh Working version with alternating original and inserted vertices.
 * @param face Intact parent loop.
 */
void SubdivisionCharts::BeginFace(const Mesh& mesh, Face face) {
    const auto mean = [&](const auto& values, const auto& key) {
        const auto first = mesh.NextHalfedge(mesh.GetHalfedge(face));
        auto       side  = first;
        glm::dvec2 sum(0);
        size_t     count = 0;
        do {
            const auto& uv = values[key(side)];
            sum += glm::dvec2(uv[0], uv[1]);
            ++count;
            side = mesh.NextHalfedge(mesh.NextHalfedge(side));
        } while (side != first);
        const auto average = sum / double(count);
        using Value        = std::remove_cvref_t<decltype(values[key(first)])>;
        return Value(average.x, average.y);
    };
    Each([&](auto& chart) {
        if (chart.vertices_) {
            chart.vertex_center_ =
                mean(chart.vertices_, [&](Halfedge h) { return mesh.ToVertex(h); });
        }
        if (chart.corners_) {
            chart.corner_center_ = mean(chart.corners_, [](Halfedge h) { return h; });
        }
    });
}

/**
 * @brief Completes the fan with identical values on each side arriving at the center.
 * @param mesh Working version with all radial connections in place.
 * @param center New face point.
 */
void SubdivisionCharts::FinishFace(const Mesh& mesh, Vertex center) {
    Each([&](auto& chart) {
        if (chart.vertices_) {
            chart.vertices_.Set(center, chart.vertex_center_);
        }
        if (chart.corners_) {
            for (auto h : mesh.Halfedges(center)) {
                chart.corners_.Set(mesh.OppositeHalfedge(h), chart.corner_center_);
            }
        }
    });
}

/**
 * @brief Propagates a midpoint into the other quad on the same side of a control edge.
 * @param from Existing face-local value.
 * @param to Additional side at the same sample.
 */
void SubdivisionCharts::CopyCorner(Halfedge from, Halfedge to) {
    Each([&](auto& chart) {
        if (chart.corners_) {
            chart.corners_.Set(to, chart.corners_[from]);
        }
    });
}

}
