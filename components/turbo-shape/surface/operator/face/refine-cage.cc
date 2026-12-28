/**
 * @file refine-cage.cc
 * @brief Splits control edges and wires one quad per source corner with linear UV interpolation.
 */

#include "subdivision-stencils.h"

#include "surface/algorithms/subdivision-charts.h"

#include <vector>

namespace XOS::TS::Surface::Detail {

namespace {

/**
 * @brief Holds column descriptors only for the duration of a single child construction.
 */
struct Channels {
    /**
     * @brief Interpolated vertex color, sculpt mask and reference positions.
     */
    VertexProperty<glm::vec3> color_;
    VertexProperty<float>     mask_;
    VertexProperty<Point>     base_;

    /**
     * @brief Optional logical parent stencils for interpolated vertex attributes.
     */
    VertexProperty<Base::VertexStencil> origins_;

    /**
     * @brief Crease lifetimes and permanent feature tags of the child.
     */
    VertexProperty<Scalar> corners_;
    EdgeProperty<Scalar>   edges_;
    VertexProperty<bool>   points_;
    EdgeProperty<bool>     lines_;

    /**
     * @brief Binds authored attributes without adding absent channels.
     * @param mesh Private child version whose columns outlive this helper.
     */
    explicit Channels(Mesh& mesh)
        : color_(mesh.GetVertexProperty<glm::vec3>("v:topo:color")),
          mask_(mesh.GetVertexProperty<float>("v:sculpt:mask")),
          base_(mesh.GetVertexProperty<Point>("v:sculpt:base")),
          origins_(mesh.GetVertexProperty<Base::VertexStencil>(Base::kVertexStencil)),
          corners_(mesh.GetVertexProperty<Scalar>("v:crease")),
          edges_(mesh.GetEdgeProperty<Scalar>("e:crease")),
          points_(mesh.GetVertexProperty<bool>("v:feature")),
          lines_(mesh.GetEdgeProperty<bool>("e:feature")) {
    }

    /**
     * @brief Samples the parametric midpoint even when the geometric point moved off the edge.
     * @param mesh Child immediately after an edge split.
     * @param edge Parent edge, now the first child.
     * @param inserted New halfedge ending at the midpoint on the opposite side.
     */
    void Split(Mesh& mesh, Edge edge, Halfedge inserted) {
        const auto first = mesh.GetHalfedge(edge, 0);
        const auto a = mesh.FromVertex(first), b = mesh.FromVertex(inserted);
        const auto middle   = mesh.ToVertex(first);
        const auto midpoint = [](auto& property, auto start, auto end, auto sample) {
            if (property) {
                property.Set(sample, (property[start] + property[end]) * 0.5f);
            }
        };
        midpoint(color_, a, b, middle);
        midpoint(mask_, a, b, middle);
        midpoint(base_, a, b, middle);

        if (edges_) {
            const auto child = NextSharpness(edges_[edge]);
            edges_.Set(edge, child);
            edges_.Set(mesh.GetEdge(inserted), child);
        }
        if (corners_) {
            corners_.Set(middle, 0);
        }
        if (points_) {
            points_.Set(middle, lines_ && lines_[edge]);
        }
    }

    /**
     * @brief Samples original face corners before any child cycles change the ring.
     * @param mesh Child after splitting all control edges.
     * @param ring Halfedges arriving at successive edge samples.
     * @param center Face point shared by this fan.
     * @param spoke First radial halfedge arriving at the face point.
     */
    void Center(Mesh& mesh, std::span<const Halfedge> ring, Vertex center, Halfedge spoke) {
        const auto first = mesh.NextHalfedge(ring.front());
        mesh.CopyVertexCustomProperties(mesh.ToVertex(first), center);
        mesh.CopyHalfedgeCustomProperties(first, spoke);
        const auto vertex = [&](Halfedge side) { return mesh.ToVertex(side); };
        const auto mean   = [&](auto& property, auto target) {
            if (property) {
                auto sum = property[vertex(first)];
                for (auto h : ring.subspan(1)) {
                    sum += property[vertex(mesh.NextHalfedge(h))];
                }
                property.Set(target, sum / float(ring.size()));
            }
        };
        mean(color_, center);
        mean(mask_, center);
        mean(base_, center);
        if (origins_) {
            std::vector<Base::VertexStencil> controls;
            controls.reserve(ring.size());
            for (auto h : ring) {
                controls.push_back(origins_[vertex(mesh.NextHalfedge(h))]);
            }
            origins_.Set(center, Base::VertexStencil::Blend(controls));
        }
        if (corners_) {
            corners_.Set(center, 0);
        }
        if (points_) {
            points_.Set(center, false);
        }
    }
};

/**
 * @brief Wires all radial edges in linear time without repeatedly relabeling a large polygon.
 * @param mesh Working child with every parent edge already split.
 * @param face Still unsplit parent face.
 * @param center New face point.
 * @param channels Child attribute handles.
 * @param ring Reusable buffer for incoming sides at edge samples.
 * @param spokes Reusable buffer for halfedges pointing to the center.
 */
void BuildFan(
    Mesh&                  mesh,
    Face                   face,
    Vertex                 center,
    Channels&              channels,
    std::vector<Halfedge>& ring,
    std::vector<Halfedge>& spokes) {
    ring.clear();
    spokes.clear();
    const auto first = mesh.GetHalfedge(face);
    auto       side  = first;
    do {
        const auto middle = mesh.ToVertex(side);
        const auto spoke  = ring.empty() ? mesh.NewEdge(middle, center)
                                         : mesh.OppositeHalfedge(mesh.NewEdge(center, middle));
        ring.push_back(side);
        spokes.push_back(spoke);
        side = mesh.NextHalfedge(mesh.NextHalfedge(side));
    } while (side != first);

    /*
     * Preserve the representative and allocation order of the original smooth split.
     * Radial edges are new interior edges even when a column has a nonzero default.
     */
    channels.Center(mesh, ring, center, spokes.front());
    const auto outgoing = mesh.OppositeHalfedge(spokes[1]);
    mesh.SetHalfedge(center, outgoing);
    const auto middle = mesh.ToVertex(ring[1]);
    if (!mesh.IsBoundary(middle)) {
        mesh.SetHalfedge(middle, spokes[1]);
    }
    for (size_t i = 0; i < ring.size(); ++i) {
        const auto h = ring[i], spoke = spokes[i];
        const auto opposite = mesh.OppositeHalfedge(spoke);
        const auto previous = mesh.PrevHalfedge(h);
        const auto back     = mesh.OppositeHalfedge(spokes[i ? i - 1 : ring.size() - 1]);
        const Face quad     = i == 0 ? face : mesh.NewFace();

        if (i != 0) {
            mesh.CopyFaceCustomProperties(face, quad);
            mesh.CopyHalfedgeCustomProperties(spokes.front(), spoke);
        }
        mesh.CopyHalfedgeCustomProperties(h, opposite);
        if (channels.edges_) {
            channels.edges_.Set(mesh.GetEdge(spoke), 0);
        }
        if (channels.lines_) {
            channels.lines_.Set(mesh.GetEdge(spoke), false);
        }

        /*
         * The last link from the old corner into h already exists.
         */
        mesh.SetNextHalfedge(h, spoke);
        mesh.SetNextHalfedge(spoke, back);
        mesh.SetNextHalfedge(back, previous);
        for (auto edge : {h, spoke, back, previous}) {
            mesh.SetFace(edge, quad);
        }
        mesh.SetHalfedge(quad, i < 2 ? spoke : h);
    }
}

}

/**
 * @brief Refines the control cage in a private version with exact per-domain reservation.
 * @param source Inspected parent version.
 * @param boundary Rule for original rim vertices.
 * @param corners Number of occupied source halfedges.
 * @return Unpublished child, ready for geometry inspection.
 */
std::shared_ptr<Mesh>
RefineCage(const Mesh& source, FaceOps::SubdivisionBoundary boundary, size_t corners) {
    auto child = source.MakeSnapshot();
    child->reserve(
        source.VerticesSize() + source.EdgesCount() + source.FacesCount(),
        source.EdgesSize() + source.EdgesCount() + corners,
        source.FacesSize() + corners - source.FacesCount());

    std::vector<Point> centers(source.FacesSize()), midpoints(source.EdgesSize());
    EvaluateStencils(source, *child, boundary, centers, midpoints);
    Channels          channels(*child);
    SubdivisionCharts charts(*child);
    if (channels.corners_) {
        for (auto vertex : source.Vertices()) {
            const auto value = channels.corners_[vertex];
            if (value > 0 && value < kPermanentCrease) {
                channels.corners_.Set(vertex, NextSharpness(value));
            }
        }
    }
    for (auto edge : source.Edges()) {
        const auto inserted = child->InsertVertex(edge, midpoints[edge.Index()]);
        channels.Split(*child, edge, inserted);
        charts.Split(*child, edge, inserted);
    }

    std::vector<Halfedge> ring, spokes;
    for (auto face : source.Faces()) {
        const auto center = child->AddVertex(centers[face.Index()]);
        charts.BeginFace(*child, face);
        BuildFan(*child, face, center, channels, ring, spokes);
        charts.FinishFace(*child, center);
    }
    return child;
}

}
