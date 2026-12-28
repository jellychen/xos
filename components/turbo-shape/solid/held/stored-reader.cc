/**
 * @file stored-reader.cc
 * @brief Decodes bounded planar loopback records and verifies their complete incidence.
 * @details C++20 adaptation of SolidCraft loopback and SolidCore native records. See solid/NOTICE.
 */

#include "held-kernel.h"

#include "stored-stream.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>
#include <limits>
#include <glm/common.hpp>

namespace XOS::TS::Solid {
namespace {

using Detail::RequireStored;
using Detail::StoredStream;

/**
 * @brief Retains the references encoded before their target face loops and vertices.
 */
struct StoredEdge {
    /**
     * @brief Canonical vertex numbers in increasing curve parameter order.
     */
    glm::uvec2 vertices_;

    /**
     * @brief The two face, local loop, position and upper-side references in radial order.
     */
    std::array<glm::uvec4, 2> radial_;
};

/**
 * @brief Requires a one-to-one correspondence before any application index is dereferenced.
 * @param map Optional map from canonical index to native number.
 * @param size Exact number of items in the native record.
 */
void CheckMap(const std::vector<std::uint32_t>& map, std::size_t size) {
    if (map.empty()) {
        return;
    }
    RequireStored(map.size() == size);
    std::vector<unsigned char> used(size);
    for (const auto id : map) {
        RequireStored(id < size && !used[id]);
        used[id] = 1;
    }
}

/**
 * @brief Checks each line endpoint against first-appearance order and all adjacent edges.
 * @param shell Candidate receiving canonical coordinates.
 * @param vertex Wire vertex number.
 * @param point Exact spatial endpoint.
 */
void Endpoint(Boundary& shell, std::uint32_t vertex, glm::dvec3 point) {
    if (vertex == shell.vertices_.size()) {
        RequireStored(vertex < 1000000);
        shell.vertices_.push_back(point);
    } else {
        RequireStored(vertex < shell.vertices_.size() && shell.vertices_[vertex] == point);
    }
}

/**
 * @brief Decodes positive line intervals and the two uses of every edge.
 * @param in Bounded input at the edge table.
 * @param shell Candidate receiving canonical vertex coordinates.
 * @return Endpoints and references to check against the face walk.
 */
std::vector<StoredEdge> ReadEdges(StoredStream& in, Boundary& shell) {
    in.Field("edges");
    const auto count = in.Count(256);
    RequireStored(count >= 6);
    std::vector<StoredEdge> edges(count);
    for (auto& edge : edges) {
        in.Object(5);
        in.Field("curve");
        in.Object(3);
        in.Field("end");
        const auto end = in.Point();
        in.Kind("line");
        in.Field("start");
        const auto start = in.Point();
        in.Field("interval");
        RequireStored(in.UV() == glm::dvec2(0., 1.) && start != end);
        in.Field("tolerance");
        RequireStored(in.Number() == 2. * ZoneTolerance());
        in.Field("uses");
        in.Array(2);
        for (auto& use : edge.radial_) {
            in.Object(4);
            in.Field("face");
            use.x = in.Index();
            in.Field("loop");
            use.y = in.Index();
            in.Field("position");
            use.z = in.Index();
            in.Field("upper");
            use.w = in.Flag();
        }
        in.Field("vertices");
        in.Array(2);
        edge.vertices_.x = in.Index();
        edge.vertices_.y = in.Index();
        Endpoint(shell, edge.vertices_.x, start);
        Endpoint(shell, edge.vertices_.y, end);
    }
    return edges;
}

/**
 * @brief Matches each trim against the edge table and the ordered loop around its face.
 * @param in Input at the loop object.
 * @param shell Candidate shell with a complete edge table.
 * @param edges Positive line endpoints and original radial records.
 * @param low Smallest face chart coordinates seen so far.
 * @param high Largest face chart coordinates seen so far.
 */
void ReadLoop(
    StoredStream&                  in,
    Boundary&                      shell,
    const std::vector<StoredEdge>& edges,
    glm::dvec2&                    low,
    glm::dvec2&                    high) {
    in.Object(2);
    in.Field("edges");
    const auto count = in.Count(150);
    RequireStored(count >= 3 && shell.uses_.size() + count <= 2 * edges.size());
    const auto face  = static_cast<std::uint32_t>(shell.faces_.size() - 1);
    const auto loop  = static_cast<std::uint32_t>(shell.loops_.size());
    const auto first = static_cast<std::uint32_t>(shell.uses_.size());
    shell.loops_.push_back({face, first, count});
    glm::dvec2 previous{};
    for (std::uint32_t position = 0; position < count; ++position) {
        in.Object(3);
        in.Field("edge");
        const auto id = in.Index();
        RequireStored(id < edges.size() && id <= shell.edges_.size());
        in.Field("forward");
        const auto forward = in.Flag();

        /*
         * The primary radial use is encountered first, even for edges whose
         * increasing interval runs opposite that first loop.
         */
        const bool  primary = id == shell.edges_.size();
        const auto& edge    = edges[id];
        const auto& ref     = edge.radial_[primary ? 0 : 1];
        RequireStored(
            ref == glm::uvec4(face, loop - shell.faces_.back().first_, position, !forward));
        if (primary) {
            shell.edges_.emplace_back(UINT32_MAX);
        }
        auto&      pair    = shell.edges_[id];
        const auto index   = first + position;
        auto&      current = forward ? pair.x : pair.y;
        const auto twin    = forward ? pair.y : pair.x;
        RequireStored(current == UINT32_MAX);
        current = index;
        if (!primary) {
            RequireStored(twin < index);
            shell.uses_[twin].twin_ = index;
        }
        in.Field("pcurve");
        in.Object(3);
        in.Kind("spline");
        in.Field("knots");
        in.Array(4);
        RequireStored(
            in.Number() == 0. && in.Number() == 0. && in.Number() == 1. && in.Number() == 1.);
        in.Field("points");
        in.Array(2);
        const auto a     = in.UV();
        const auto b     = in.UV();
        const auto start = forward ? a : b;
        RequireStored(position == 0 || previous == start);
        previous        = forward ? b : a;
        low             = glm::min(low, start);
        high            = glm::max(high, start);
        const auto next = first + (position + 1) % count;
        shell.uses_.push_back(
            {forward ? edge.vertices_.x : edge.vertices_.y, id, loop, next, twin, start});
    }
    RequireStored(previous == shell.uses_[first].uv_);
    in.Kind("edges");
}

/**
 * @brief Verifies exact domains, all directed edges, and the outer and inner ring order.
 * @param in Input at the face array.
 * @param shell Candidate receiving complete shell connectivity.
 * @param edges Radial references to verify.
 */
void ReadFaces(StoredStream& in, Boundary& shell, const std::vector<StoredEdge>& edges) {
    in.Field("faces");
    const auto count = in.Count(400);
    RequireStored(count >= 4 && 3 * count <= 2 * edges.size());
    shell.uses_.reserve(2 * edges.size());
    shell.edges_.reserve(edges.size());
    shell.faces_.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        RequireStored(!WorkScope::Cancelled());
        in.Object(3);
        in.Field("domain");
        in.Array(2);
        const auto u = in.UV();
        const auto v = in.UV();
        RequireStored(u.x < u.y && v.x < v.y);
        in.Field("loops");
        const auto loops = in.Count(400);
        RequireStored(loops > 0);
        shell.faces_.push_back({{}, static_cast<std::uint32_t>(shell.loops_.size()), loops});
        glm::dvec2 low(std::numeric_limits<double>::max());
        glm::dvec2 high(-std::numeric_limits<double>::max());
        for (std::uint32_t j = 0; j < loops; ++j) {
            ReadLoop(in, shell, edges, low, high);
        }
        RequireStored(low == glm::dvec2(u.x, v.x) && high == glm::dvec2(u.y, v.y));
        in.Field("surface");
        in.Object(4);
        in.Kind("plane");
        auto& plane = shell.faces_.back().plane_;
        in.Field("origin");
        plane.origin_ = in.Point();
        in.Field("u_axis");
        plane.du_ = in.Point();
        in.Field("v_axis");
        plane.dv_ = in.Point();
    }
    RequireStored(shell.edges_.size() == edges.size() && shell.uses_.size() == 2 * edges.size());
}

/**
 * @brief Restores optional native selection numbers after verifying canonical order.
 * @param stored Caller-owned entry and optional wire-to-native maps.
 * @param record Checked index arrays to permute as one unit.
 */
void Remap(const StoredBody& stored, BodyRecord& record) {
    auto& shell = record.shell_;
    if (!stored.vertex_ids_.empty()) {
        CheckMap(stored.vertex_ids_, shell.vertices_.size());
        const auto vertices   = shell.vertices_;
        const auto tolerances = record.vertex_tolerances_;
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const auto target                 = stored.vertex_ids_[i];
            shell.vertices_[target]           = vertices[i];
            record.vertex_tolerances_[target] = tolerances[i];
        }
        for (auto& use : shell.uses_) {
            use.vertex_ = stored.vertex_ids_[use.vertex_];
        }
    }
    if (!stored.edge_ids_.empty()) {
        CheckMap(stored.edge_ids_, shell.edges_.size());
        const auto edges = shell.edges_;
        for (std::size_t i = 0; i < edges.size(); ++i) {
            shell.edges_[stored.edge_ids_[i]] = edges[i];
        }
        for (auto& use : shell.uses_) {
            use.edge_ = stored.edge_ids_[use.edge_];
        }
    }
    record.placement_zone_ = stored.placement_zone_;
}

/**
 * @brief Reads a complete shape into a private candidate with bounded storage.
 * @param stored Input bytes and independent selection maps.
 * @return Owned geometry ready for the kernel's complete geometric inspection.
 */
BodyRecord DecodeStored(const StoredBody& stored) {
    StoredStream in(stored.bytes_);
    in.Header();
    BodyRecord record;
    auto&      shell = record.shell_;
    {
        const auto edges = ReadEdges(in, shell);
        ReadFaces(in, shell, edges);
    }
    in.Regions(shell.faces_.size());
    in.Field("vertices");
    in.Array(shell.vertices_.size());
    record.vertex_tolerances_.reserve(shell.vertices_.size());
    for (const auto& point : shell.vertices_) {
        in.Object(2);
        in.Field("point");
        RequireStored(in.Point() == point);
        in.Field("tolerance");
        record.vertex_tolerances_.push_back(in.Number());
    }
    in.Finish();
    Remap(stored, record);
    return record;
}

}

/**
 * @brief Checks the version and rebuilds a planar solid before publishing a restored snapshot.
 * @param stored Native binary shape with optional local selection indices.
 * @return Checked retained body, or no value on an invalid, unsupported or stopped cache read.
 */
std::optional<HeldBody> HeldKernel::Restore(const StoredBody& stored) {
    if (stored.version_ != StoredBody::Version() || WorkScope::Cancelled()) {
        return {};
    }
    try {
        return ImportPlanar(DecodeStored(stored));
    } catch (...) {
        return {};
    }
}

}
