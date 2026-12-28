/**
 * @file topology.cc
 * @brief Evaluate Turbo Shape surface edits on independent worker-owned candidates.
 */
#include "topology.h"
#include "sculpt-channels.h"
#include "sculpt.h"
#include "surface/manifold/builder.h"
#include "components/nerion/scene/geometry.h"
#include "soup/soup.h"
#include "tessellate.h"
#include "surface/algorithms/subdivision.h"
#include "surface/algorithms/triangularization.h"
#include "surface/algorithms/normals.h"
#include "surface/operator/vertex/op.h"
#include "surface/operator/edge/op.h"
#include "surface/operator/edge/op-ringcut-context.h"
#include "surface/operator/face/op.h"
#include "surface/operator/face/op-center-split-context.h"
#include "surface/operator/face/op-extrude-context.h"
#include "surface/operator/face/op-haulout-context.h"
#include "surface/operator/face/op-extract-context.h"
#include "surface/operator/face/op-merge-context.h"
#include "surface/operator/chamfer/e/op.h"
#include "surface/operator/chamfer/v/op.h"
#include "surface/operator/deformation/solidify.h"
#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace XOS::Sr3d::Detail {

/**
 * @brief Recover n-gons from imported or generated soup without changing the local pivot.
 * @param cage Indexed triangles used if the source has incompatible ids.
 * @param source Original polygon stream.
 */
void ReadPolygons(Cage& cage, const TS::Soup& source) {
    const auto sizes = source.FacesVerticesCount().View();
    const auto ids   = source.FacesIndices().View();
    if (sizes.empty() || ids.empty() || source.Vertices().Count() != cage.points_.size()) {
        return;
    }
    std::vector<std::uint32_t> offsets{0};
    offsets.reserve(sizes.size() + 1);
    for (auto n : sizes) {
        if (n < 3 || n > ids.size() - offsets.back()) {
            return;
        }
        offsets.push_back(offsets.back() + n);
    }
    if (offsets.back() != ids.size() ||
        *std::max_element(ids.begin(), ids.end()) >= cage.points_.size()) {
        return;
    }
    cage.offsets_ = std::move(offsets);
    cage.corners_.assign(ids.begin(), ids.end());
}

namespace {
namespace S  = TS::Surface;
using Action = MeshAction;
using Mesh   = std::shared_ptr<S::Mesh>;

/**
 * @brief Materialize the polygon cage in stable face order on the modeling thread.
 * @param data Borrowed position and polygon streams.
 * @return Independent halfedge mesh, or null for invalid input.
 */
Mesh BuildMesh(const Cage& data) {
    if (data.channels_) {
        auto mesh = data.channels_->MakeSnapshot();
        if (!mesh || mesh->VerticesSize() != data.points_.size() ||
            mesh->FacesSize() + 1 != data.offsets_.size()) {
            return {};
        }
        for (auto v : mesh->Vertices()) {
            const auto& p = data.points_[v.Index()];
            mesh->SetPosition(v, S::Point(p.x, p.y, p.z));
        }
        return mesh;
    }
    auto mesh = std::make_shared<S::Mesh>();
    mesh->reserve(data.points_.size(), data.corners_.size() / 2, data.offsets_.size());
    for (auto p : data.points_) {
        mesh->AddVertex(p.x, p.y, p.z);
    }
    std::vector<S::Vertex> ring;
    for (std::size_t i = 0; i + 1 < data.offsets_.size(); ++i) {
        ring.clear();
        for (auto id : data.Face(i)) {
            if (id >= data.points_.size()) {
                return {};
            }
            ring.emplace_back(id);
        }
        if (ring.size() < 3 || !mesh->AddFace(ring).IsValid()) {
            return {};
        }
    }
    return mesh;
}

/**
 * @brief Drop deleted handles and serialize validated polygons in local space.
 * @param mesh Edited candidate owned by this worker.
 * @return Immutable indexed topology.
 */
std::shared_ptr<Cage> Capture(S::Mesh& mesh) {
    mesh.GarbageCollection();
    if (!mesh.IsManifoldSurface(false)) {
        return {};
    }
    auto result = std::make_shared<Cage>();
    if (mesh.HasVertexProperty("v:sculpt:mask") || mesh.HasVertexProperty("v:topo:color") ||
        mesh.HasFaceProperty("f:sculpt:set")) {
        result->channels_ = mesh.MakeSnapshot();
    }
    result->points_.reserve(mesh.VerticesSize());
    for (auto v : mesh.Vertices()) {
        const auto& p = mesh.GetPosition(v);
        result->points_.emplace_back(p[0], p[1], p[2]);
    }
    for (auto f : mesh.Faces()) {
        for (auto v : mesh.Vertices(f)) {
            result->corners_.push_back(v.Index());
        }
        result->offsets_.push_back(result->corners_.size());
    }
    return result->corners_.empty() ? nullptr : result;
}

/**
 * @brief Clip the chosen local side and stitch the reflection through shared seam ids.
 * @param data Original polygon cage.
 * @param r Local axis, source sign and snap tolerance in model units.
 * @param mapped Selection on the retained side of the cut.
 * @param stop Abort a superseded or abandoned reflection between polygon batches.
 * @return A candidate with reversed winding on the reflected half.
 */
Cage Mirror(const Cage& data, const MeshRequest& r, PartIds& mapped, std::stop_token stop) {
    Cage        result;
    const int   a    = r.axis_;
    const float sign = r.positive_ ? 1.f : -1.f;
    // Source points already have dense ids. Only newly bisected edges need hashing.
    constexpr auto missing = UINT32_MAX;
    std::vector<std::uint32_t> retained(data.points_.size(), missing);
    std::vector<std::uint32_t> opposite;
    std::unordered_map<std::uint64_t, std::uint32_t> cuts;
    result.points_.reserve(data.points_.size());
    result.corners_.reserve(data.corners_.size());
    result.offsets_.reserve(data.offsets_.size());
    opposite.reserve(data.points_.size());
    const auto retain = [&](std::uint32_t& id, glm::vec3 p) {
        if (id == missing) {
            id = static_cast<std::uint32_t>(result.points_.size());
            result.points_.push_back(p);
            if (p[a] == 0) {
                opposite.push_back(id);
            } else {
                p[a] = -p[a];
                result.points_.push_back(p);
                opposite.push_back(id + 1);
                opposite.push_back(id);
            }
        }
        return id;
    };
    auto point = [&](std::uint32_t index) {
        auto p = data.points_.at(index);
        if (std::abs(p[a]) <= r.tolerance_) {
            p[a] = 0;
        }
        return p;
    };
    std::vector<std::uint32_t> ring;
    for (std::size_t i = 0; i + 1 < data.offsets_.size(); ++i) {
        if (((i & 1023) == 0 && stop.stop_requested()) ||
            data.offsets_[i + 1] > data.corners_.size() ||
            data.offsets_[i + 1] < data.offsets_[i] + 3) {
            return {};
        }
        auto face = data.Face(i);
        if (std::none_of(
                face.begin(), face.end(), [&](auto id) { return point(id)[a] * sign > 0; })) {
            continue;
        }
        ring.clear();
        auto previous = face.back();
        for (auto id : face) {
            auto p = point(previous);
            auto q = point(id);
            if ((p[a] > 0 && q[a] < 0) || (p[a] < 0 && q[a] > 0)) {
                auto cross = p + (q - p) * (p[a] / (p[a] - q[a]));
                cross[a]   = 0;
                auto cut = cuts.try_emplace(EdgeId(previous, id), missing).first;
                ring.push_back(retain(cut->second, cross));
            }
            if (q[a] * sign >= 0) {
                ring.push_back(retain(retained[id], q));
            }
            previous = id;
        }
        if (ring.size() < 3) {
            continue;
        }
        if (r.domain_ == 2 && std::binary_search(r.selected_.begin(), r.selected_.end(), i)) {
            mapped.push_back(result.offsets_.size() - 1);
        }
        result.corners_.insert(result.corners_.end(), ring.begin(), ring.end());
        result.offsets_.push_back(result.corners_.size());
        for (auto it = ring.rbegin(); it != ring.rend(); ++it) {
            result.corners_.push_back(opposite[*it]);
        }
        result.offsets_.push_back(result.corners_.size());
    }
    if (r.domain_ != 2) {
        for (auto id : r.selected_) {
            const auto x = static_cast<std::uint32_t>(id), y = static_cast<std::uint32_t>(id >> 32);
            if (x >= retained.size() || y >= retained.size()) {
                continue;
            }
            if (!r.domain_ && retained[x] != missing) {
                mapped.push_back(retained[x]);
            }
            if (r.domain_ == 1) {
                const auto cut = cuts.find(id);
                const auto seam = cut == cuts.end() ? missing : cut->second;
                const auto first  = retained[x] == missing ? seam : retained[x];
                const auto second = retained[y] == missing ? seam : retained[y];
                if (first != missing && second != missing && first != second) {
                    mapped.push_back(EdgeId(first, second));
                }
            }
        }
    }
    return result;
}

/**
 * @brief Resolve domain ids and invoke one native operation on the isolated mesh.
 * @param mesh Candidate, replaced by operations that return a new mesh.
 * @param r Immutable options captured at the gesture boundary.
 * @return False for invalid or inapplicable operations.
 */
bool Operate(Mesh& mesh, const MeshRequest& r) {
    S::VertexOps::OP       vertex(mesh);
    S::EdgeOps::OP         edge(mesh);
    S::FaceOps::OP         face(mesh);
    std::vector<S::Vertex> vs;
    std::vector<S::Edge>   es;
    std::vector<S::Face>   fs;
    for (auto id : r.selected_) {
        if (r.domain_ == 0) {
            S::Vertex v(static_cast<unsigned>(id));
            if (!mesh->Available(v)) {
                return false;
            }
            vs.push_back(v);
        } else if (r.domain_ == 1) {
            const auto e =
                mesh->FindEdge(S::Vertex(id >> 32), S::Vertex(static_cast<unsigned>(id)));
            if (!mesh->Available(e)) {
                return false;
            }
            es.push_back(e);
        } else {
            S::Face f(static_cast<unsigned>(id));
            if (!mesh->Available(f)) {
                return false;
            }
            fs.push_back(f);
        }
    }
    if (r.action_ == Action::SOLIDIFY) {
        S::DeformationOps::Solidify shell;
        shell.back_ = r.amount_;
        return shell.Apply(*mesh);
    }
    if (r.action_ == Action::COPLANAR) {
        return edge.DissolveCoplanar();
    }
    if (r.selected_.empty()) {
        return false;
    }
    if (r.action_ == Action::MOVE || r.action_ == Action::OFFSET) {
        for (auto e : es) {
            for (unsigned j = 0; j < 2; ++j) {
                vs.push_back(mesh->GetVertex(e, j));
            }
        }
        for (auto f : fs) {
            for (auto v : mesh->Vertices(f)) {
                vs.push_back(v);
            }
        }
        std::sort(vs.begin(), vs.end(), [](auto a, auto b) { return a.Index() < b.Index(); });
        vs.erase(std::unique(vs.begin(), vs.end()), vs.end());
        std::vector<S::Point> positions;
        for (auto v : vs) {
            S::Point delta(0, 0, 0);
            delta[r.axis_] = r.amount_;
            if (r.action_ == Action::OFFSET) {
                delta = S::VertexNormal(*mesh, v) * r.amount_;
            }
            positions.push_back(mesh->GetPosition(v) + delta);
        }
        for (std::size_t i = 0; i < vs.size(); ++i) {
            mesh->SetPosition(vs[i], positions[i]);
        }
        return true;
    }
    if (!vs.empty()) {
        switch (r.action_) {
        case Action::CONNECT: return vs.size() == 2 && vertex.Connect(vs[0], vs[1]).IsValid();
        case Action::MERGE:   mesh = vertex.Merge(vs); return bool(mesh);
        case Action::REMOVE:  return vertex.Delete(vs.data(), vs.size());
        case Action::BEVEL:   {
            S::Chamfer::V::OP op(mesh);
            for (auto v : vs) {
                op.AddSelectedVertex(v);
            }
            return op.BevelClamped(r.amount_);
        }
        default: return false;
        }
    }
    if (!es.empty()) {
        if (r.action_ == Action::REMOVE) {
            return edge.Delete(es.data(), es.size());
        }
        if (r.action_ == Action::BEVEL) {
            if (r.segments_ < 1 || r.segments_ > 16 || !(r.amount_ > 0)) {
                return false;
            }
            // Layer3D pairs quadratic strip samples with quadratic corner insets.
            // A circular strip alone creates a crease at three-edge junctions.
            S::Chamfer::E::BevelOptions options;
            options.width_          = r.amount_;
            options.segments_count_ = r.segments_;
            options.smooth_junctions_ = true;
            mesh = S::Chamfer::E::BevelEdges(mesh.get(), es, &options);
            return bool(mesh);
        }
        if (r.action_ == Action::BRIDGE && es.size() == 2) {
            if (!mesh->IsBoundary(es[0]) || !mesh->IsBoundary(es[1])) {
                return false;
            }
            auto rim = [&](S::Edge e) {
                auto h = mesh->GetHalfedge(e, 0);
                return mesh->IsBoundary(h) ? h : mesh->OppositeHalfedge(h);
            };
            return edge.BridgeLoops(rim(es[0]), rim(es[1]));
        }
        for (auto e : es) {
            if (!mesh->Available(e)) {
                return false;
            }
            switch (r.action_) {
            case Action::SPLIT:
                if (!edge.CenterSplit(e).IsValid()) {
                    return false;
                }
                break;
            case Action::DISSOLVE:
                if (!edge.Dissolve(e)) {
                    return false;
                }
                break;
            case Action::COLLAPSE: {
                S::Vertex v;
                if (!edge.Collapse(mesh->GetHalfedge(e, 0), &v)) {
                    return false;
                }
                break;
            }
            case Action::FLIP:
                if (!mesh->IsFlipOk(e)) {
                    return false;
                }
                mesh->Flip(e);
                break;
            default: return false;
            }
        }
        return true;
    }
    const auto n = fs.size();
    auto*      p = fs.data();
    switch (r.action_) {
    case Action::EXTRUDE: {
        auto ctx = std::make_shared<S::FaceOps::OPExtrudeContext>(mesh);
        const bool staged = r.individual_ ? face.ExtrudeSeparately(p, n, ctx)
                                          : face.Extrude(p, n, ctx);
        return staged && ctx->SetOffset(r.amount_, !r.individual_);
    }
    case Action::INSET: {
        auto ctx = std::make_shared<S::FaceOps::OPHauloutContext>(mesh);
        return face.Inset(p, n, r.individual_, ctx) && ctx->SetOffset(r.amount_);
    }
    case Action::PLANAR: return face.Planarization(p, n);
    case Action::MERGE:  return face.Merge(p, n, std::make_shared<S::FaceOps::OPMergeContext>(mesh));
    case Action::EXTRACT:
        return face.Extract(p, n, std::make_shared<S::FaceOps::OPExtractContext>(mesh));
    case Action::REMOVE: return face.Delete(p, n);
    default:             break;
    }
    for (auto f : fs) {
        if (!mesh->Available(f)) {
            return false;
        }
        switch (r.action_) {
        case Action::CIRCLE:
            if (!face.PlanarizationCircular(f)) {
                return false;
            }
            break;
        case Action::COLLAPSE: {
            S::Vertex v;
            if (!face.Collapse(f, &v)) {
                return false;
            }
            break;
        }
        case Action::SPLIT: {
            auto ctx = std::make_shared<S::FaceOps::OPCenterSplitContext>(mesh);
            if (!face.CenterSplit(f, ctx)) {
                return false;
            }
            break;
        }
        case Action::TRIANGULATE: S::Triangulate(*mesh, f); break;
        default:                  return false;
        }
    }
    return true;
}

/**
 * @brief Split the remaining interval from the seed toward its higher vertex id.
 * Only the chords created within a pass belong to the resulting selection.
 */
bool CutRings(Mesh& mesh, const MeshRequest& r, PartIds* output, std::stop_token stop) {
    if (r.domain_ != 1 || r.selected_.size() != 1 || r.segments_ < 1 || r.segments_ > 16 ||
        !(r.cut_position_ > 0 && r.cut_position_ < 1)) {
        return false;
    }
    const auto seed = r.selected_.front();
    S::Vertex  start(seed >> 32), end(static_cast<unsigned>(seed));
    if (!mesh->Available(start) || !mesh->Available(end) || start == end) {
        return false;
    }
    S::EdgeOps::OP op(mesh);
    for (int i = r.segments_; i > 0; --i) {
        const auto edge = mesh->FindEdge(start, end);
        if (!edge.IsValid() || stop.stop_requested()) {
            return false;
        }
        auto side = mesh->GetHalfedge(edge, 0);
        if (mesh->IsBoundary(side) || mesh->Valence(mesh->GetFace(side)) % 2) {
            side = mesh->OppositeHalfedge(side);
        }
        const auto offset  = r.segments_ == 1 ? r.cut_position_ : 1.f / (i + 1);
        const auto t       = mesh->FromVertex(side) == start ? offset : 1.f - offset;
        const auto first   = mesh->VerticesSize();
        auto       context = std::make_shared<S::EdgeOps::OPRingcutContext>(mesh);
        if (!op.RingCut(edge, context).IsValid()) {
            return false;
        }
        context->SetPercentOffset(t);
        start = S::Vertex(first);
        if (output) {
            for (auto e : mesh->Edges()) {
                const auto a = mesh->GetVertex(e, 0).Index(), b = mesh->GetVertex(e, 1).Index();
                if (a >= first && b >= first) {
                    output->push_back(EdgeId(a, b));
                }
            }
        }
    }
    if (output) {
        std::sort(output->begin(), output->end());
    }
    return true;
}

/**
 * @brief Persist selected elements through property-preserving halfedge compaction.
 * @param mesh Independent editable candidate.
 * @param r Selection and requested edit.
 * @param output Optional compacted ids. Deleted elements have no successor.
 * @return True after the operation succeeds.
 */
bool EditAndTrack(Mesh& mesh, const MeshRequest& r, PartIds* output) {
    if (!output || r.selected_.empty() || r.action_ == Action::REMOVE) {
        return Operate(mesh, r);
    }
    const auto nv = mesh->VerticesSize(), nf = mesh->FacesSize();
    const auto chosen = [&](auto id) {
        return std::binary_search(r.selected_.begin(), r.selected_.end(), id);
    };
    // Rebuilt bevel rails inherit the original endpoint properties even if all ids change.
    if (r.domain_ == 1 && r.action_ == Action::BEVEL) {
        auto source = mesh->AddVertexProperty<std::uint32_t>("v:sr3d-source", 0);
        for (auto v : mesh->Vertices()) {
            source.Set(v, v.Index() + 1);
        }
    }
    if (r.domain_ == 1 && r.action_ == Action::FLIP) {
        auto keep = mesh->AddEdgeProperty<bool>("e:sr3d-keep", false);
        for (auto id : r.selected_) {
            auto e = mesh->FindEdge(S::Vertex(id >> 32), S::Vertex(static_cast<unsigned>(id)));
            if (e.IsValid()) {
                keep.Set(e, true);
            }
        }
    }
    if (!Operate(mesh, r)) {
        return false;
    }
    if (r.domain_ == 0) {
        auto keep = mesh->AddVertexProperty<bool>("v:sr3d-keep", false);
        for (auto v : mesh->Vertices()) {
            const auto id = v.Index();
            if (r.action_ == Action::MERGE
                    ? id == nv
                    : chosen(id) || (r.action_ == Action::BEVEL && id >= nv)) {
                keep.Set(v, true);
            }
        }
        mesh->GarbageCollection();
        for (auto v : mesh->Vertices()) {
            if (keep[v]) {
                output->push_back(v.Index());
            }
        }
        mesh->RemoveVertexProperty(keep);
    } else if (r.domain_ == 2) {
        auto keep = mesh->AddFaceProperty<bool>("f:sr3d-keep", false);
        for (auto f : mesh->Faces()) {
            const bool child =
                (r.action_ == Action::SPLIT || r.action_ == Action::TRIANGULATE) && f.Index() >= nf;
            if (child || chosen(f.Index())) {
                keep.Set(f, true);
            }
        }
        mesh->GarbageCollection();
        for (auto f : mesh->Faces()) {
            if (keep[f]) {
                output->push_back(f.Index());
            }
        }
        mesh->RemoveFaceProperty(keep);
    } else {
        mesh->GarbageCollection();
        auto source  = mesh->GetVertexProperty<std::uint32_t>("v:sr3d-source");
        auto flipped = mesh->GetEdgeProperty<bool>("e:sr3d-keep");
        for (auto e : mesh->Edges()) {
            const auto a = mesh->GetVertex(e, 0), b = mesh->GetVertex(e, 1);
            const auto id       = EdgeId(a.Index(), b.Index());
            bool       selected = chosen(id);
            if (source) {
                selected = source[a] && source[b] && chosen(EdgeId(source[a] - 1, source[b] - 1));
            } else if (flipped) {
                selected = flipped[e];
            } else if (r.action_ == Action::SPLIT) {
                selected = a.Index() >= nv || b.Index() >= nv;
            } else if (r.action_ == Action::COLLAPSE || r.action_ == Action::DISSOLVE) {
                selected = false;
            }
            if (selected) {
                output->push_back(id);
            }
        }
        if (source) {
            mesh->RemoveVertexProperty(source);
        }
        if (flipped) {
            mesh->RemoveEdgeProperty(flipped);
        }
    }
    return true;
}

/**
 * @brief Interpolate sculpt channels in the same edge and face order as Catmull-Clark.
 * @param mesh Independent input with compact vertex, edge and polygon slots.
 */
void RefineSurface(S::Mesh& mesh) {
    auto mask   = mesh.GetVertexProperty<float>("v:sculpt:mask");
    auto paint  = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
    auto groups = mesh.GetFaceProperty<int>("f:sculpt:set");
    if (!mask && !paint && !groups) {
        S::CatmullClarkSubdivision(mesh);
        return;
    }
    const auto nv = mesh.VerticesSize(), ne = mesh.EdgesSize(), nf = mesh.FacesSize();
    const auto interpolate = [&](auto channel, auto value) {
        using T = decltype(value);
        std::vector<T> data;
        if (!channel) {
            return data;
        }
        data.reserve(ne + nf);
        for (auto e : mesh.Edges()) {
            auto h = mesh.GetHalfedge(e, 0);
            data.push_back((channel[mesh.FromVertex(h)] + channel[mesh.ToVertex(h)]) * .5f);
        }
        for (auto f : mesh.Faces()) {
            T            total(0.f);
            unsigned int count = 0;
            for (auto v : mesh.Vertices(f)) {
                total += channel[v];
                ++count;
            }
            data.push_back(total / static_cast<float>(count));
        }
        return data;
    };
    const auto       masks  = interpolate(mask, 0.f);
    const auto       colors = interpolate(paint, glm::vec3(0.f));
    std::vector<int> labels;
    if (groups) {
        for (auto f : mesh.Faces()) {
            labels.push_back(groups[f]);
        }
    }
    S::CatmullClarkSubdivision(mesh);
    if (mesh.VerticesSize() != nv + ne + nf) {
        throw std::runtime_error("Unmapped subdivision");
    }
    for (unsigned i = 0; i < ne + nf; ++i) {
        const S::Vertex v(nv + i);
        if (mask) {
            mask.Set(v, masks[i]);
        }
        if (paint) {
            paint.Set(v, colors[i]);
        }
        if (groups && i >= ne) {
            for (auto f : mesh.Faces(v)) {
                groups.Set(f, labels[i - ne]);
            }
        }
    }
}

/**
 * @brief Follow the original point, both edge children or every child around a face center.
 * @param mesh Candidate before one Catmull-Clark level.
 * @param domain Current component kind.
 * @param selected In/out selection for this level.
 */
void RefineSelection(S::Mesh& mesh, int domain, PartIds& selected) {
    const auto nv = mesh.VerticesSize(), ne = mesh.EdgesSize();
    PartIds    next;
    if (domain == 1) {
        for (auto id : selected) {
            const auto a = static_cast<unsigned>(id), b = static_cast<unsigned>(id >> 32);
            const auto e = mesh.FindEdge(S::Vertex(a), S::Vertex(b));
            if (!e.IsValid()) {
                continue;
            }
            const auto mid = nv + e.Index();
            next.push_back(EdgeId(a, mid));
            next.push_back(EdgeId(b, mid));
        }
    }
    RefineSurface(mesh);
    if (domain == 2) {
        for (auto id : selected) {
            const S::Vertex center(nv + ne + id);
            if (mesh.Available(center)) {
                for (auto f : mesh.Faces(center)) {
                    next.push_back(f.Index());
                }
            }
        }
    }
    if (domain) {
        selected = std::move(next);
    }
}

/**
 * @brief Tessellate a valid surface for Nerion without recentering the object.
 * @param data Evaluated polygon data.
 * @param result Destination render buffers and bounds.
 * @return False when no drawable triangles can be generated.
 */
bool Display(const Cage& data, MeshVersion& result) {
    TS::SoupTrianglesIndicesContainer triangles;
    if (!Tessellate(data, triangles)) {
        return false;
    }
    const std::span ids{triangles.Indices().Data(), triangles.Indices().Count()};
    if (ids.empty()) {
        return false;
    }
    auto                        low = data.points_.front(), high = low;
    std::vector<Nerion::Vertex> positions(data.points_.size());
    for (std::size_t i = 0; i < positions.size(); ++i) {
        auto p                 = data.points_[i];
        low                    = glm::min(low, p);
        high                   = glm::max(high, p);
        positions[i].position_ = {p.x, p.y, p.z};
    }
    result.center_ = (low + high) * .5f;
    auto size      = high - low;
    result.size_   = {size.x, size.y, size.z};
    std::vector<Nerion::Color> colors;
    if (data.channels_) {
        const auto& mesh  = *data.channels_;
        const auto  mask  = mesh.GetVertexProperty<float>("v:sculpt:mask");
        const auto  paint = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
        const auto  sets  = mesh.GetFaceProperty<int>("f:sculpt:set");
        if (mask || paint || sets) {
            colors.resize(positions.size());
            for (auto v : mesh.Vertices()) {
                auto c = paint ? paint[v] : glm::vec3(1.f);
                if (sets) {
                    for (auto f : mesh.Faces(v)) {
                        if (sets[f] > 0) {
                            c *= GroupColor(sets[f]);
                            break;
                        }
                    }
                }
                if (mask) {
                    c *= 1.f - .83f * mask[v];
                }
                colors[v.Index()] = {c.r, c.g, c.b, 1};
            }
        }
    }
    auto geometry = std::make_shared<Nerion::Geometry>(
        std::move(positions),
        std::vector<std::uint32_t>(ids.begin(), ids.end()),
        std::vector<Nerion::SkinVertex>{},
        std::vector<Nerion::MorphTarget>{},
        std::vector<Nerion::Geometry::SecondaryUv>{},
        std::move(colors));
    if (result.smooth_) {
        geometry->ComputeVertexNormals();
    }
    result.display_ = std::move(geometry);
    return true;
}

}

std::shared_ptr<TS::Surface::Mesh> EditSurface(const Cage& data) {
    if (data.offsets_.size() < 2 || data.offsets_.front() ||
        data.offsets_.back() != data.corners_.size()) return {};
    for (std::size_t i = 1; i < data.offsets_.size(); ++i) {
        if (data.offsets_[i] <= data.offsets_[i - 1] ||
            data.offsets_[i] - data.offsets_[i - 1] < 3) return {};
    }
    auto mesh = BuildMesh(data);
    if (!mesh || mesh->FacesCount() + 1 != data.offsets_.size() ||
        mesh->VerticesCount() != data.points_.size() || !mesh->IsManifoldSurface()) {
        return {};
    }
    return mesh;
}

/**
 * @brief Import a private sculpt surface, omitting collapsed seams.
 * @param data Original indexed mesh and any retained sculpt channels.
 * @return Editable surface or null when topology cannot be reconstructed.
 */
std::shared_ptr<TS::Surface::Mesh> SculptSurface(const Cage& data) {
    if (data.channels_) {
        return BuildMesh(data);
    }
    // Display meshes can contain zero-area seam triangles. Only omit exact collapses in the sculpt
    // copy.
    auto mesh = std::make_shared<S::Mesh>();
    mesh->reserve(data.points_.size(), data.corners_.size() / 2, data.offsets_.size());
    std::size_t          collapsed = 0;
    S::Manifold::Builder builder(mesh.get());
    builder.BeginSurface();
    for (const auto& p : data.points_) {
        builder.AddVertex(p.x, p.y, p.z);
    }
    std::vector<S::Vertex> vertices;
    for (std::size_t i = 0; i + 1 < data.offsets_.size(); ++i) {
        vertices.clear();
        for (auto id : data.Face(i)) {
            if (id >= data.points_.size()) {
                return {};
            }
            vertices.emplace_back(id);
        }
        if (vertices.size() == 3) {
            const glm::dvec3 a = data.points_[vertices[0].Index()];
            const glm::dvec3 b = data.points_[vertices[1].Index()];
            const glm::dvec3 c = data.points_[vertices[2].Index()];
            if (glm::cross(b - a, c - a) == glm::dvec3(0)) {
                ++collapsed;
                continue;
            }
        }
        if (!builder.AddFace(vertices).IsValid()) {
            return {};
        }
    }
    builder.EndSurface(true);
    return mesh->FacesCount() + 1 + collapsed == data.offsets_.size() ? mesh : nullptr;
}

/**
 * @brief Capture stable rings after the sculpt importer has normalized topology.
 * @param mesh Read-only sculpt surface, never mutated during capture.
 * @return A compact cage, or null for an invalid surface.
 */
std::shared_ptr<const Cage> SculptCage(const TS::Surface::Mesh& mesh) {
    auto copy = mesh.MakeSnapshot();
    return Capture(*copy);
}

SculptResult SculptDisplay(const std::shared_ptr<TS::Surface::Mesh>& mesh) {
    if (!mesh) {
        return {};
    }
    auto result     = std::make_shared<MeshVersion>();
    result->smooth_ = true;
    result->cage_   = Capture(*mesh);
    result->sculpt_ = mesh;
    if (!result->cage_ || !Display(*result->cage_, *result)) {
        return {};
    }
    return result;
}

std::shared_ptr<const Nerion::Geometry> HighlightFaces(
    const Cage&                    cage,
    std::span<const std::uint64_t> faces) {
    Cage patch;
    for (const auto id : faces) {
        if (id >= cage.offsets_.size() - 1) {
            continue;
        }
        for (const auto vertex : cage.Face(id)) {
            patch.corners_.push_back(patch.points_.size());
            patch.points_.push_back(cage.points_[vertex]);
        }
        patch.offsets_.push_back(patch.corners_.size());
    }
    MeshVersion display;
    return !patch.points_.empty() && Display(patch, display) ? display.display_ : nullptr;
}

/**
 * @brief Rebuild previews from the same control cage to avoid accumulated smoothing.
 * @param original Immutable local input.
 * @param request One operation or preview level change.
 * @param output Receives mapped component ids on success.
 * @param stop Cancellation signal sampled between expensive stages.
 * @return Validated display and authored cage, or null without a partial publication.
 */
std::shared_ptr<const MeshVersion> EvaluateMesh(
    const std::shared_ptr<const Cage>& original,
    const MeshRequest&                 request,
    std::stop_token                    stop,
    PartIds*                           output) {
    try {
        PartIds mapped;
        if (!original || original->points_.empty() || request.axis_ < 0 || request.axis_ > 2 ||
            request.level_ < 0 || request.level_ > 6 || stop.stop_requested()) {
            return {};
        }
        if ((request.action_ == Action::PREVIEW || request.action_ == Action::APPLY) &&
            !FitsSubdivision(original->corners_.size(), request.level_)) {
            return {};
        }
        auto result     = std::make_shared<MeshVersion>();
        result->level_  = request.level_;
        result->smooth_ = request.smooth_;
        result->cage_   = original;
        if (request.action_ == Action::PREVIEW && !request.level_) {
            if (original->channels_) {
                result->sculpt_ = BuildMesh(*original);
            }
            if (!Display(*original, *result)) {
                return {};
            }
            if (output) {
                *output = request.selected_;
            }
            return result;
        }
        Mesh mesh;
        if (request.action_ == Action::MIRROR) {
            if (original->channels_ || !std::isfinite(request.tolerance_) ||
                request.tolerance_ < 0) {
                return {};
            }
            auto mirrored = std::make_shared<Cage>(Mirror(*original, request, mapped, stop));
            if (stop.stop_requested() || mirrored->corners_.empty() ||
                !FitsSubdivision(mirrored->corners_.size(), request.level_)) {
                return {};
            }
            mesh = BuildMesh(*mirrored);
            // A newly constructed mesh has no deleted ids. Retain the exact polygon order.
            result->cage_ = std::move(mirrored);
        } else {
            mesh = BuildMesh(*original);
        }
        if (!mesh || stop.stop_requested()) {
            return {};
        }
        if (request.action_ != Action::PREVIEW && request.action_ != Action::APPLY) {
            if (request.action_ == Action::RING_CUT) {
                if (!CutRings(mesh, request, output ? &mapped : nullptr, stop)) {
                    return {};
                }
            } else if (request.action_ != Action::MIRROR) {
                if (!EditAndTrack(mesh, request, output ? &mapped : nullptr)) {
                    return {};
                }
            } else if (request.domain_ == 1) {
                std::erase_if(mapped, [&](auto id) {
                    return !mesh->FindEdge(
                                    S::Vertex(id >> 32), S::Vertex(static_cast<unsigned>(id)))
                                .IsValid();
                });
            }
            if (request.action_ != Action::MIRROR) {
                result->cage_ = Capture(*mesh);
            }
            if (!result->cage_) {
                return {};
            }
        }
        if (result->cage_->channels_) {
            result->sculpt_ = mesh->MakeSnapshot();
        }
        if (request.level_) {
            std::size_t faces = result->cage_->corners_.size();
            for (int i = 0; i < request.level_; ++i) {
                if (stop.stop_requested() || faces > kSubdivisionQuadLimit) {
                    return {};
                }
                if (request.action_ == Action::APPLY && output && !request.selected_.empty()) {
                    if (i == 0) {
                        mapped = request.selected_;
                    }
                    RefineSelection(*mesh, request.domain_, mapped);
                } else {
                    RefineSurface(*mesh);
                }
                faces *= 4;
            }
            auto evaluated = Capture(*mesh);
            if (!evaluated) {
                return {};
            }
            if (request.action_ == Action::APPLY) {
                result->cage_   = evaluated;
                result->sculpt_ = evaluated->channels_;
                result->level_  = 0;
            }
            if (result->level_ > 0) {
                MeshVersion control;
                if (!Display(*result->cage_, control)) {
                    return {};
                }
                result->control_ = std::move(control.display_);
            }
            result->smooth_ = true;
            if (!Display(*evaluated, *result)) {
                return {};
            }
        } else if (!Display(*result->cage_, *result)) {
            return {};
        }
        if (output) {
            if (request.action_ == Action::PREVIEW) {
                mapped = request.selected_;
            }
            std::sort(mapped.begin(), mapped.end());
            mapped.erase(std::unique(mapped.begin(), mapped.end()), mapped.end());
            *output = std::move(mapped);
        }
        return result;
    } catch (const std::exception&) {
        return {};
    }
}
}
