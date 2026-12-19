/**
 * @file subdivision-charts.h
 * @brief Face-local barycentric transfer shared by the Surface refinement paths.
 */

#ifndef TS_SURFACE_ALGORITHMS_SUBDIVISION_CHARTS_H
#define TS_SURFACE_ALGORITHMS_SUBDIVISION_CHARTS_H

#include "surface/mesh.h"

#include <cmath>
#include <type_traits>
#include <vector>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Borrows a working version's typed UV columns for exactly one refinement level.
 */
class SubdivisionCharts final {
public:

    /**
     * @brief Collects existing texture and named UV columns without creating any.
     * @param mesh Working version whose column descriptors remain stable until the level ends.
     */
    explicit SubdivisionCharts(const Mesh& mesh);

    /**
     * @brief Checks every live authored UV, excluding empty boundary halfedges.
     * @param mesh Inspected version that owns these attributes.
     * @return False for a type conflict or nonfinite coordinate.
     */
    [[nodiscard]] bool Valid(const Mesh& mesh) const;

    /**
     * @brief Assigns independent UV midpoints to the two occupied sides of a split edge.
     * @param mesh Working version immediately after InsertVertex.
     * @param edge Original edge.
     * @param inserted Halfedge returned by InsertVertex.
     */
    void Split(const Mesh& mesh, Edge edge, Halfedge inserted);

    /**
     * @brief Computes a face barycenter from the original corners of a split ring.
     * @param mesh Working version after all parent edges have been split once.
     * @param face Intact polygon represented by an incoming side at an edge point.
     */
    void BeginFace(const Mesh& mesh, Face face);

    /**
     * @brief Assigns a shared face-point UV to every child in this fan.
     * @param mesh Working version after the radial edges have been connected.
     * @param center Face point of the polygon most recently passed to BeginFace.
     */
    void FinishFace(const Mesh& mesh, Vertex center);

    /**
     * @brief Copies chart values to an additional side at the same face-local sample.
     * @param from Existing corner with a known interpolated UV.
     * @param to Newly allocated corner within the same parent face.
     */
    void CopyCorner(Halfedge from, Halfedge to);

    /**
     * @brief Samples all matching vertex or corner charts along one bridge column.
     * @param a First source sample on the original rim.
     * @param b Second source sample on the opposite rim.
     * @param target New vertex or occupied side receiving the interpolated values.
     * @param weight Fraction from the first rim to the second, between zero and one.
     */
    template <class Handle>
    void Interpolate(Handle a, Handle b, Handle target, float weight) {
        Each([&](auto& chart) {
            const auto sample = [&](auto& values) {
                if (values) {
                    auto value = values[a];
                    for (int i = 0; i < 2; ++i) {
                        value[i] = std::lerp(value[i], values[b][i], weight);
                    }
                    values.Set(target, value);
                }
            };
            if constexpr (std::is_same_v<Handle, Vertex>) {
                sample(chart.vertices_);
            } else {
                static_assert(std::is_same_v<Handle, Halfedge>);
                sample(chart.corners_);
            }
        });
    }

private:

    /**
     * @brief Carries one typed texture domain and the pending center of its current polygon.
     */
    template <class T>
    struct Chart {
        /**
         * @brief Vertex and side properties, each optional.
         */
        VertexProperty<T>   vertices_;
        HalfedgeProperty<T> corners_;

        /**
         * @brief Per-face averages saved while the original loop is still available.
         */
        T vertex_center_ = T(0);
        T corner_center_ = T(0);
    };

    /**
     * @brief Native texture storage and optional packed GLM layers.
     */
    Chart<TexCoord>               native_;
    std::vector<Chart<glm::vec2>> layers_;

    /**
     * @brief Records a reserved UV name with incompatible storage.
     */
    bool typed_ = true;

    /**
     * @brief Dispatches over present layers, with no allocation on geometry-only meshes.
     * @param visit Operation borrowing one typed layer at a time.
     */
    template <class Visit>
    void Each(const Visit& visit) {
        if (native_.vertices_ || native_.corners_) {
            visit(native_);
        }
        for (auto& layer : layers_) {
            visit(layer);
        }
    }
};

}

#endif
