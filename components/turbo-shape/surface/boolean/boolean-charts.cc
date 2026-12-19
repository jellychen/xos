/**
 * @file boolean-charts.cc
 * @brief Uses the source tessellation to transfer independent texture islands to Boolean cuts.
 */

#include "boolean-charts.h"

#include "surface/algorithms/contact-query.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::TS::Surface::Detail {

namespace {

/**
 * @brief Reusable interpolation weights on one polygon chart.
 */
struct Sample {
    /**
     * @brief Destination side and original incoming corners.
     */
    Halfedge                target_;
    std::array<Halfedge, 3> source_;

    /**
     * @brief Barycentric weights in the same order as the source corners.
     */
    glm::dvec3 weights_;
};

/**
 * @brief Locates a clipping point inside its source polygon using the inspected diagonal policy.
 * @param source Checked mesh owning the chart.
 * @param face Original polygon.
 * @param triangles Source tessellation ordered by face slot.
 * @param p Intersection before surface coordinate rounding.
 * @param sample Receives three source sides and their interpolation weights.
 * @return False if no triangle covers the sample.
 */
bool Locate(
    const Mesh&                      source,
    Face                             face,
    std::span<const ContactTriangle> triangles,
    const glm::dvec3&                p,
    Sample&                          sample) {
    const auto point = [&](Vertex v) {
        const auto& value = source.GetPosition(v);
        return glm::dvec3(value[0], value[1], value[2]);
    };
    auto it =
        std::lower_bound(triangles.begin(), triangles.end(), face, [](const auto& tri, Face f) {
            return tri.owner_ < f;
        });
    for (; it != triangles.end() && it->owner_ == face; ++it) {
        const auto&  vertices = it->vertices_;
        const auto   a        = point(vertices[0]);
        const auto   u = point(vertices[1]) - a, v = point(vertices[2]) - a;
        const auto   n        = glm::cross(u, v);
        const auto   squared  = glm::dot(n, n);
        const auto   delta    = p - a;
        const double y        = glm::dot(glm::cross(delta, v), n) / squared;
        const double z        = glm::dot(glm::cross(u, delta), n) / squared;
        const double x        = 1 - y - z;
        const auto   residual = delta - y * u - z * v;

        /*
         * Only tolerate rounding on a shared diagonal. In particular a point
         * projected onto the wrong sheet of a folded face must be rejected.
         */
        constexpr double kTolerance = 1e-8;
        if (!(x >= -kTolerance && y >= -kTolerance && z >= -kTolerance &&
              glm::dot(residual, residual) <=
                  kTolerance * kTolerance * std::max(glm::dot(u, u), glm::dot(v, v)))) {
            continue;
        }
        sample.weights_ = glm::max(glm::dvec3(x, y, z), glm::dvec3(0));
        sample.weights_ /= sample.weights_.x + sample.weights_.y + sample.weights_.z;
        for (size_t j = 0; j < 3; ++j) {
            sample.source_[j] = source.FindHalfedgePointTo(face, vertices[j]);
            if (!sample.source_[j].IsValid()) {
                return false;
            }
        }
        return true;
    }
    return false;
}

/**
 * @brief Evaluates one texture coordinate without averaging across incident faces.
 * @param sample Source weights and incoming corner handles.
 * @param read Reads a vertex or halfedge value on the original face.
 * @return Interpolated coordinate in the original storage type.
 */
template <class T>
T Interpolate(const Sample& sample, const auto& read) {
    T value{};
    for (size_t i = 0; i < 2; ++i) {
        double sum = 0;
        for (size_t j = 0; j < 3; ++j) {
            sum += sample.weights_[j] * read(sample.source_[j])[i];
        }
        value[i] = sum;
    }
    return value;
}

/**
 * @brief Transfers one named layer and promotes vertex-only samples to independent corners.
 * @param source Operand owning the UV layer.
 * @param suffix Shared suffix following the domain letter.
 * @param samples Weights for new corners.
 * @param corners Exact matches on this operand.
 * @param output Working candidate with original attributes already gathered.
 */
template <class T>
void TransferLayer(
    const Mesh&             source,
    const std::string&      suffix,
    std::span<const Sample> samples,
    std::span<const size_t> corners,
    Mesh&                   output) {
    const auto vertex     = source.GetVertexProperty<T>("v" + suffix);
    const auto corner     = source.GetHalfedgeProperty<T>("h" + suffix);
    auto       vertexOut  = output.GetVertexProperty<T>("v" + suffix);
    auto       cornerOut  = output.EnsureHalfedgeProperty<T>("h" + suffix, T(0, 0));
    const auto readVertex = [&](Halfedge h) { return vertex[source.ToVertex(h)]; };
    const auto readCorner = [&](Halfedge h) { return corner[h]; };
    if (!corner) {
        for (size_t i = 0; i < corners.size(); ++i) {
            if (corners[i] != SIZE_MAX) {
                cornerOut.Overwrite(Halfedge(i), readVertex(Halfedge(corners[i])));
            }
        }
    }
    for (const auto& sample : samples) {
        if (vertex) {
            const auto value = Interpolate<T>(sample, readVertex);
            vertexOut.Overwrite(output.ToVertex(sample.target_), value);
            if (!corner) {
                cornerOut.Overwrite(sample.target_, value);
            }
        }
        if (corner) {
            cornerOut.Overwrite(sample.target_, Interpolate<T>(sample, readCorner));
        }
    }
}

}

/**
 * @brief Reuses one set of interpolation weights for every chart on a given input.
 * @param source Checked owner of the original UV samples.
 * @param side Operand position in this binary operation.
 * @param points Exact clipping coordinates.
 * @param origins Source polygon for each resulting fragment.
 * @param corners Exact corner correspondence, with SIZE_MAX for newly created corners.
 * @param output Private checked mesh on which materialization takes place.
 * @return True if all new corners with UVs could be sampled.
 */
bool TransferBooleanCharts(
    const Mesh&                    source,
    size_t                         side,
    std::span<const glm::dvec3>    points,
    std::span<const BooleanOrigin> origins,
    std::span<const size_t>        corners,
    Mesh&                          output) {
    std::vector<std::string> layers;
    const auto               collect = [&](const auto& names, char domain) {
        for (const auto& name : names) {
            if (name.size() < 2 || name[0] != domain) {
                continue;
            }
            const auto suffix = std::string_view(name).substr(1);
            if ((suffix == ":tex" || suffix == ":topo:uv" || suffix.starts_with(":uv:")) &&
                std::find(layers.begin(), layers.end(), suffix) == layers.end()) {
                layers.emplace_back(suffix);
            }
        }
    };
    collect(source.VertexProperties(), 'v');
    collect(source.HalfedgeProperties(), 'h');
    if (layers.empty()) {
        return true;
    }

    /*
     * Keep only the weights for newly introduced corners. A copied ring,
     * including a reversed cavity wall, never needs a geometric lookup.
     */
    std::vector<Sample>          samples;
    std::vector<ContactTriangle> triangles;
    for (auto face : output.Faces()) {
        const auto& origin = origins[face.Index()];
        if (origin.operand_ != side) {
            continue;
        }
        for (auto h : output.Halfedges(face)) {
            if (corners[h.Index()] != SIZE_MAX) {
                continue;
            }
            if (triangles.empty()) {
                std::vector<XOS::TS::Detail::Bounds> boxes;
                if (!ContactGeometry(source, triangles, boxes)) {
                    return false;
                }
            }
            auto& sample   = samples.emplace_back();
            sample.target_ = h;
            if (!Locate(
                    source,
                    Face(origin.face_),
                    triangles,
                    points[output.ToVertex(h).Index()],
                    sample)) {
                return false;
            }
        }
    }
    for (const auto& suffix : layers) {
        if (suffix == ":tex") {
            TransferLayer<TexCoord>(source, suffix, samples, corners, output);
        } else {
            TransferLayer<glm::vec2>(source, suffix, samples, corners, output);
        }
    }
    return true;
}

}
