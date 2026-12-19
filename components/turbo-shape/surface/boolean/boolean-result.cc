/**
 * @file boolean-result.cc
 * @brief Converts checked Boolean boundaries to editable polygon cages with face provenance.
 */

#include "boolean-result.h"

#include "boolean-transfer.h"
#include "boolean/combine.h"
#include "surface/scoped-recycler.h"

#include <limits>
#include <stdexcept>
#include <utility>

namespace XOS::TS::Surface::Detail {

namespace {

using XOS::TS::Detail::Boundary;

/**
 * @brief Compacts live vertices and records physical face slots only when necessary.
 * @param mesh Checked input with complete face ownership.
 * @param slots Original face handles in clipping order when tombstones exist.
 * @return Owned boundary in double precision.
 */
Boundary Export(const Mesh& mesh, std::vector<Face>& slots) {
    Boundary result;
    result.points_.reserve(mesh.VerticesCount());
    result.corners_.reserve(mesh.HalfedgesCount());
    result.offsets_.reserve(mesh.FacesCount() + 1);
    const bool sparse = mesh.FacesSize() != mesh.FacesCount();
    if (sparse) {
        slots.reserve(mesh.FacesCount());
    }
    std::vector<int> indices;
    if (mesh.VerticesSize() != mesh.VerticesCount()) {
        indices.resize(mesh.VerticesSize());
    }
    for (auto v : mesh.Vertices()) {
        const auto& p = mesh.GetPosition(v);
        if (!indices.empty()) {
            indices[v.Index()] = static_cast<int>(result.points_.size());
        }
        result.points_.emplace_back(p[0], p[1], p[2]);
    }
    for (auto f : mesh.Faces()) {
        if (sparse) {
            slots.push_back(f);
        }
        for (auto h : mesh.Halfedges(f)) {
            const auto v = mesh.ToVertex(h).Index();
            result.corners_.push_back(indices.empty() ? static_cast<int>(v) : indices[v]);
        }
        result.CloseLoop();
    }
    return result;
}

/**
 * @brief Pairs directed edges without exposing an intermediate incomplete vertex fan.
 * @param boundary Completed clipping result in polygon order.
 * @param mesh Fresh destination whose slots correspond to the boundary indices.
 * @return True when all pre-paired sides were imported, including an empty set.
 */
bool Import(const Boundary& boundary, Mesh& mesh) {
    if (!boundary.Count()) {
        return boundary.points_.empty() && boundary.corners_.empty();
    }
    const ScopedRecycler scope;
    mesh.reserve(boundary.points_.size(), boundary.corners_.size() / 2, boundary.Count());
    for (const auto& p : boundary.points_) {
        mesh.AddVertex(p.x, p.y, p.z);
    }

    /*
     * Each new edge contributes its unused side to the destination bucket.
     * Remove it as soon as its opposite polygon is processed. This also
     * handles faces whose encounter order is unsuitable for incremental AddFace.
     */
    std::vector<Halfedge> heads(mesh.VerticesSize()), links;
    links.reserve(boundary.corners_.size() / 2);
    for (size_t i = 0; i < boundary.Count(); ++i) {
        const auto ring = boundary.Loop(i);
        const auto face = mesh.NewFace();
        Vertex     from(ring.back());
        Halfedge   first, previous;
        for (auto id : ring) {
            const Vertex to(id);
            auto*        slot = &heads[from.Index()];
            while (slot->IsValid() && mesh.ToVertex(*slot) != to) {
                slot = &links[mesh.GetEdge(*slot).Index()];
            }
            Halfedge h = *slot;
            if (h.IsValid()) {
                *slot = links[mesh.GetEdge(h).Index()];
            } else {
                h = mesh.NewEdge(from, to);
                links.push_back(std::exchange(heads[id], mesh.OppositeHalfedge(h)));
            }
            mesh.SetHalfedge(from, h);
            mesh.SetFace(h, face);
            if (previous.IsValid()) {
                mesh.SetNextHalfedge(previous, h);
            } else {
                first = h;
            }
            previous = h;
            from     = to;
        }
        mesh.SetNextHalfedge(previous, first);
        mesh.SetHalfedge(face, first);
    }
    /*
     * ContourAssembler already consumed every edge and closed each vertex
     * link. No diagnostic-driven diagonal changes are needed on import.
     */
    return mesh.HalfedgesSize() == boundary.corners_.size();
}

}

/**
 * @brief Creates identity provenance on a previously checked operand.
 * @param mesh Shared immutable version.
 * @param operand Position in the expression.
 * @return Immutable input record.
 */
std::shared_ptr<const BooleanResult> BooleanResult::Input(
    std::shared_ptr<const Mesh> mesh,
    size_t                      operand) {
    auto result = std::make_shared<BooleanResult>();
    result->map_.faces_.resize(mesh->FacesSize());
    for (auto f : mesh->Faces()) {
        result->map_.faces_[f.Index()] = {operand, f.Index(), false};
    }
    result->mesh_ = std::move(mesh);
    return result;
}

/**
 * @brief Evaluates one checked operation, including empty intermediates and reversed fragments.
 * @param left Running solid including the original owner of each surviving face.
 * @param right Checked immutable operand.
 * @param operand Position of the right operand in the expression.
 * @param op Directed set operation.
 * @return Immutable checked result or null if the boundary cannot be represented.
 */
std::shared_ptr<const BooleanResult> BooleanResult::Combine(
    const std::shared_ptr<const BooleanResult>& left,
    const std::shared_ptr<const Mesh>&          right,
    size_t                                      operand,
    Boolean                                     op) {
    const auto& base = *left->mesh_;
    if (!base.FacesCount() || !right->FacesCount()) {
        const bool keepLeft = op == Boolean::A_NOT_B ||
                              ((op == Boolean::UNION || op == Boolean::XOR) && base.FacesCount()) ||
                              (op == Boolean::INTERSECTION && !base.FacesCount());
        return keepLeft ? left : Input(right, operand);
    }

    constexpr auto limit = std::numeric_limits<int>::max();
    if (base.VerticesCount() > limit || right->VerticesCount() > limit ||
        base.HalfedgesCount() > UINT32_MAX || right->HalfedgesCount() > UINT32_MAX) {
        return {};
    }
    auto                            result  = std::make_shared<BooleanResult>();
    auto&                           origins = result->map_.faces_;
    std::shared_ptr<const Boundary> boundary;
    std::vector<Face>               first, second;
    try {
        boundary = XOS::TS::Detail::CombineBoundaries(
            Export(base, first), Export(*right, second), op, &origins);
    } catch (const std::logic_error&) {
        return {};
    } catch (const std::runtime_error&) {
        return {};
    }

    /*
     * Loop numbering is unchanged by shell pairing, even when it compacts
     * vertices. Restore physical input slots before reading property columns.
     */
    if (boundary->Count() != origins.size()) {
        return {};
    }
    for (auto& origin : origins) {
        const auto& slots = origin.operand_ ? second : first;
        if (!slots.empty()) {
            origin.face_ = slots[origin.face_].Index();
        }
    }
    auto mesh = std::make_shared<Mesh>();
    if (!Import(*boundary, *mesh) ||
        !BooleanTransfer::Run(base, *right, boundary->points_, origins, *mesh)) {
        return {};
    }

    /*
     * A second subtraction may reverse an already reversed inner wall.
     * Compose winding parity and rebuild the selection on current edges.
     */
    for (auto& origin : origins) {
        if (origin.operand_) {
            origin.operand_ = operand;
        } else {
            const auto& source = left->map_.faces_[origin.face_];
            origin = {source.operand_, source.face_, source.reversed_ != origin.reversed_};
        }
    }
    for (auto edge : mesh->Edges()) {
        const auto a = mesh->GetFace(mesh->GetHalfedge(edge, 0));
        const auto b = mesh->GetFace(mesh->GetHalfedge(edge, 1));
        if (origins[a.Index()].operand_ != origins[b.Index()].operand_) {
            result->map_.seams_.push_back(edge);
        }
    }
    result->mesh_ = std::move(mesh);
    return result;
}

}
