/**
 * @file stored-writer.cc
 * @brief Writes canonical planar records while retaining native selection indices.
 * @details C++20 adaptation of SolidCraft loopback and SolidCore native records. See solid/NOTICE.
 */

#include "held-body.h"

#include "stored-stream.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <limits>
#include <glm/common.hpp>

namespace XOS::TS::Solid {
namespace {

using Detail::RequireStored;
using Detail::StoredStream;

/**
 * @brief Assigns a dense wire index once per native item in first-appearance order.
 * @param id Native identifier.
 * @param wire Wire index by native item, initialized to the unused marker.
 * @param native Native item by wire index.
 */
void Assign(
    std::uint32_t               id,
    std::vector<std::uint32_t>& wire,
    std::vector<std::uint32_t>& native) {
    if (wire[id] == UINT32_MAX) {
        wire[id] = static_cast<std::uint32_t>(native.size());
        native.push_back(id);
    }
}

/**
 * @brief Emits the shape-only shell, including both sides' ordered pcurves.
 * @param out Private native stream.
 * @param shell Checked, planar shell.
 * @param edgeIds Wire edge number by native edge.
 */
void WriteFaces(
    StoredStream&                     out,
    const Boundary&                   shell,
    const std::vector<std::uint32_t>& edgeIds) {
    out.Field("faces");
    out.Array(shell.faces_.size());
    for (const auto& face : shell.faces_) {
        RequireStored(!WorkScope::Cancelled());
        out.Object(3);
        /*
         * Linear trim extrema lie at their endpoints, including those of inner rings.
         */
        glm::dvec2 low(std::numeric_limits<double>::max());
        glm::dvec2 high(-std::numeric_limits<double>::max());
        for (unsigned i = 0; i < face.size_; ++i) {
            const auto& loop = shell.loops_[face.first_ + i];
            for (unsigned j = 0; j < loop.size_; ++j) {
                const auto uv = shell.uses_[loop.first_ + j].uv_;
                low           = glm::min(low, uv);
                high          = glm::max(high, uv);
            }
        }
        RequireStored(low.x < high.x && low.y < high.y);
        out.Field("domain");
        out.Array(2);
        out.UV({low.x, high.x});
        out.UV({low.y, high.y});
        out.Field("loops");
        out.Array(face.size_);
        for (unsigned i = 0; i < face.size_; ++i) {
            const auto& loop = shell.loops_[face.first_ + i];
            out.Object(2);
            out.Field("edges");
            out.Array(loop.size_);
            for (unsigned j = 0; j < loop.size_; ++j) {
                /*
                 * A pcurve always runs along the edge's positive interval, including
                 * uses whose loop traverses it backwards.
                 */
                const auto  index   = loop.first_ + j;
                const auto& use     = shell.uses_[index];
                const auto  next    = shell.uses_[use.next_].uv_;
                const bool  forward = shell.edges_[use.edge_].x == index;
                out.Object(3);
                out.Field("edge");
                out.Index(edgeIds[use.edge_]);
                out.Field("forward");
                out.Flag(forward);
                out.Field("pcurve");
                out.Object(3);
                out.Kind("spline");
                out.Field("knots");
                out.Array(4);
                out.Number(0.);
                out.Number(0.);
                out.Number(1.);
                out.Number(1.);
                out.Field("points");
                out.Array(2);
                out.UV(forward ? use.uv_ : next);
                out.UV(forward ? next : use.uv_);
            }
            out.Kind("edges");
        }
        out.Field("surface");
        out.Object(4);
        out.Kind("plane");
        out.Field("origin");
        out.Point(face.plane_.origin_);
        out.Field("u_axis");
        out.Point(face.plane_.du_);
        out.Field("v_axis");
        out.Point(face.plane_.dv_);
    }
}

/**
 * @brief Writes canonical positive endpoints and radial references to the two face loops.
 * @param out Private native stream.
 * @param shell Checked single shell.
 * @param edges Local edge indices in wire order.
 * @param vertices Wire vertex number by native vertex.
 */
void WriteEdges(
    StoredStream&                     out,
    const Boundary&                   shell,
    const std::vector<std::uint32_t>& edges,
    const std::vector<std::uint32_t>& vertices) {
    out.Field("edges");
    out.Array(edges.size());
    for (const auto edge : edges) {
        const auto pair = shell.edges_[edge];
        const auto a    = shell.uses_[pair.x].vertex_;
        const auto b    = shell.uses_[pair.y].vertex_;
        out.Object(5);
        out.Field("curve");
        out.Object(3);
        out.Field("end");
        out.Point(shell.vertices_[b]);
        out.Kind("line");
        out.Field("start");
        out.Point(shell.vertices_[a]);
        out.Field("interval");
        out.UV({0., 1.});
        out.Field("tolerance");
        out.Number(2. * ZoneTolerance());
        out.Field("uses");
        out.Array(2);
        for (const auto index : {std::min(pair.x, pair.y), std::max(pair.x, pair.y)}) {
            const auto& use  = shell.uses_[index];
            const auto& loop = shell.loops_[use.loop_];
            out.Object(4);
            out.Field("face");
            out.Index(loop.face_);
            out.Field("loop");
            out.Index(use.loop_ - shell.faces_[loop.face_].first_);
            out.Field("position");
            out.Index(index - loop.first_);
            out.Field("upper");
            out.Flag(index == pair.y);
        }
        out.Field("vertices");
        out.Array(2);
        out.Index(vertices[a]);
        out.Index(vertices[b]);
    }
}

}

/**
 * @brief Writes a closed shape without app metadata, render data or history.
 * @return Native bytes and local index maps, or no value when a faithful encoding is unavailable.
 */
std::optional<StoredBody> HeldBody::Store() const {
    try {
        if (!body_ || WorkScope::Cancelled()) {
            return {};
        }
        const auto& shell = body_.Shell();
        if (shell.geometry_ || shell.seams_ || shell.faces_.size() > 1000000 ||
            shell.edges_.size() > 1000000 || shell.vertices_.size() > 1000000) {
            return {};
        }

        /*
         * HeldBody already owns a checked immutable snapshot. The two inverse maps
         * preserve its selection indices without extending the upstream byte format.
         */
        StoredBody stored;
        stored.version_        = StoredBody::Version();
        stored.placement_zone_ = body_.placement_zone_;
        std::vector<std::uint32_t> edges(shell.edges_.size(), UINT32_MAX);
        std::vector<std::uint32_t> vertices(shell.vertices_.size(), UINT32_MAX);
        stored.edge_ids_.reserve(edges.size());
        stored.vertex_ids_.reserve(vertices.size());
        for (const auto& use : shell.uses_) {
            Assign(use.edge_, edges, stored.edge_ids_);
        }
        for (const auto edge : stored.edge_ids_) {
            const auto pair = shell.edges_[edge];
            Assign(shell.uses_[pair.x].vertex_, vertices, stored.vertex_ids_);
            Assign(shell.uses_[pair.y].vertex_, vertices, stored.vertex_ids_);
        }
        RequireStored(
            stored.edge_ids_.size() == edges.size() &&
            stored.vertex_ids_.size() == vertices.size());

        StoredStream out(stored.bytes_);
        out.Header();
        WriteEdges(out, shell, stored.edge_ids_, vertices);
        WriteFaces(out, shell, edges);
        out.Regions(shell.faces_.size());
        out.Field("vertices");
        out.Array(vertices.size());
        for (const auto vertex : stored.vertex_ids_) {
            out.Object(2);
            out.Field("point");
            out.Point(shell.vertices_[vertex]);
            out.Field("tolerance");
            out.Number(*VertexTolerance(vertex));
        }
        out.Finish();
        if (WorkScope::Cancelled()) {
            return {};
        }
        return stored;
    } catch (...) {
        return {};
    }
}

}
