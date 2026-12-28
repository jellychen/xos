/**
 * @file patch-builder.cc
 * @brief Patch builder for halfedge mesh.
 */

#include "patch-builder.h"

#include "mesh-geometry.h"
#include "oriented-patch.h"
#include "profile.h"
#include "vertex-inset.h"
#include "pair-key.h"
#include "pair-key-hash.h"
#include "edge-record.h"
#include "small-face-list.h"
#include "vertex-info.h"
#include "move-data.h"
#include "segment-data.h"
#include "bevel-vertex-result.h"
#include "corner-inset-patch.h"
#include "build-state.h"
#include "insert-loop-result.h"
#include "surface/algorithms/normals.h"
#include "surface/scoped-recycler.h"

#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace XOS::TS::Surface::Chamfer::E {

namespace {
using Detail::BevelVertexResult;
using Detail::BuildState;
using Detail::CornerInsetPatch;
using Detail::EdgeRecord;
using Detail::InsertLoopResult;
using Detail::MoveData;
using Detail::PairKey;
using Detail::PairKeyHash;
using Detail::SegmentData;
using Detail::SmallFaceList;
using Detail::VertexById;
using Detail::VertexInfo;
using Detail::VertexListById;

/**
 * @brief Geometry relative epsilon.
 */
constexpr float kGeometryRelativeEpsilon = 32.0f * std::numeric_limits<float>::epsilon();

/**
 * @brief Creates the pair.
 * @param a Vertex used by the operation.
 * @param b Vertex used by the operation.
 * @return Computed pair key.
 */
PairKey MakePair(Vertex a, Vertex b) {
    if (a.Index() < b.Index()) {
        return {a.Index(), b.Index()};
    }

    return {b.Index(), a.Index()};
}

/**
 * @brief Tests contains vertex for the supplied chamfer editing data.
 * @param vertices Vertex data in traversal order.
 * @param vertex Vertex handle in the active mesh.
 * @return True if the specified element is present.
 */
bool ContainsVertex(std::span<const Vertex> vertices, Vertex vertex) {
    return std::find(vertices.begin(), vertices.end(), vertex) != vertices.end();
}

/**
 * @brief Pushes the unique.
 * @param vertices Vertex data in traversal order.
 * @param vertex Vertex handle in the active mesh.
 */
void PushUnique(std::vector<Vertex>* vertices, Vertex vertex) {
    if (nullptr == vertices || ContainsVertex(*vertices, vertex)) {
        return;
    }
    vertices->push_back(vertex);
}

/**
 * @brief Tests contains edge ID for the supplied chamfer editing data.
 * @param edges Edges participating in the operation.
 * @param edge Edge to process.
 * @return True if the specified element is present.
 */
bool ContainsEdgeId(std::span<const Edge> edges, Edge edge) {
    return std::find_if(edges.begin(), edges.end(), [&](Edge item) {
               return item.Index() == edge.Index();
           }) != edges.end();
}

/**
 * @brief Finds the efficiency.
 * @param efficiencies Efficiencies.
 * @param edgeId Edge ID.
 * @return Borrowed pointer to the efficiency, valid while its owner retains the storage.
 */
const float* FindEfficiency(
    std::span<const std::pair<IndexType, float>> efficiencies,
    IndexType                                    edgeId) {
    const auto found =
        std::find_if(efficiencies.begin(), efficiencies.end(), [edgeId](const auto& item) {
            return item.first == edgeId;
        });
    return found == efficiencies.end() ? nullptr : &found->second;
}

/**
 * @brief Tests whether the chamfer editing is marked.
 * @param ids Element identifiers in traversal order.
 * @param index Zero-based element index.
 * @return True when the input is marked.
 */
bool IsMarked(const std::unordered_set<IndexType>& ids, IndexType index) {
    return ids.contains(index);
}

/**
 * @brief Marks the selected vertex.
 * @param state State shared by the current operation.
 * @param vertexId Vertex ID.
 */
void MarkSelectedVertex(BuildState* state, IndexType vertexId) {
    if (nullptr == state || !state->selected_vertices_.insert(vertexId).second) {
        return;
    }
    state->selected_vertex_ids_.push_back(vertexId);
}

/**
 * @brief Marks the affected face.
 * @param state State shared by the current operation.
 * @param faceId Face ID.
 */
void MarkAffectedFace(BuildState* state, IndexType faceId) {
    if (nullptr == state || !state->affected_faces_.insert(faceId).second) {
        return;
    }
    state->affected_face_ids_.push_back(faceId);
}

/**
 * @brief Marks the split face.
 * @param state State shared by the current operation.
 * @param faceId Face ID.
 */
void MarkSplitFace(BuildState* state, IndexType faceId) {
    if (nullptr == state) {
        return;
    }
    if (!state->split_faces_.insert(faceId).second) {
        return;
    }
    state->split_face_ids_.push_back(faceId);
}

/**
 * @brief Finds the vertex list.
 * @param items Items.
 * @param id Identifier in the owning collection.
 * @return Borrowed pointer to the vertex list, valid while its owner retains the storage.
 */
std::vector<Vertex>* FindVertexList(VertexListById* items, IndexType id) {
    if (nullptr == items) {
        return nullptr;
    }
    const auto found = std::find_if(
        items->begin(), items->end(), [id](const auto& item) { return item.first == id; });
    return found == items->end() ? nullptr : &found->second;
}

/**
 * @brief Finds the vertex list.
 * @param items Items.
 * @param id Identifier in the owning collection.
 * @return Borrowed pointer to the vertex list, valid while its owner retains the storage.
 */
const std::vector<Vertex>* FindVertexList(const VertexListById* items, IndexType id) {
    if (nullptr == items) {
        return nullptr;
    }
    const auto found = std::find_if(
        items->begin(), items->end(), [id](const auto& item) { return item.first == id; });
    return found == items->end() ? nullptr : &found->second;
}

/**
 * @brief Finds the vertex.
 * @param items Items.
 * @param id Identifier in the owning collection.
 * @return Borrowed pointer to the vertex, valid while its owner retains the storage.
 */
Vertex* FindVertex(VertexById* items, IndexType id) {
    if (nullptr == items) {
        return nullptr;
    }
    const auto found = std::find_if(
        items->begin(), items->end(), [id](const auto& item) { return item.first == id; });
    return found == items->end() ? nullptr : &found->second;
}

/**
 * @brief Finds the vertex.
 * @param items Items.
 * @param id Identifier in the owning collection.
 * @return Borrowed pointer to the vertex, valid while its owner retains the storage.
 */
const Vertex* FindVertex(const VertexById* items, IndexType id) {
    if (nullptr == items) {
        return nullptr;
    }
    const auto found = std::find_if(
        items->begin(), items->end(), [id](const auto& item) { return item.first == id; });
    return found == items->end() ? nullptr : &found->second;
}

/**
 * @brief Ensures storage for the vertex list.
 * @param items Items.
 * @param id Identifier in the owning collection.
 * @return Borrowed ensure vertex list reference, valid while the underlying storage is unchanged.
 */
std::vector<Vertex>& EnsureVertexList(VertexListById* items, IndexType id) {
    if (auto* found = FindVertexList(items, id)) {
        return *found;
    }
    items->emplace_back(id, std::vector<Vertex>{});
    return items->back().second;
}

/**
 * @brief Updates the vertex.
 * @param items Items.
 * @param id Identifier in the owning collection.
 * @param vertex Vertex handle in the active mesh.
 */
void SetVertex(VertexById* items, IndexType id, Vertex vertex) {
    if (auto* found = FindVertex(items, id)) {
        *found = vertex;
        return;
    }
    items->emplace_back(id, vertex);
}

/**
 * @brief Applies the face substitution operation to the current selection.
 * @param state State shared by the current operation.
 * @param faceId Face ID.
 * @param sourceVertexId Source vertex ID.
 * @return Borrowed face substitution reference, valid while the underlying storage is unchanged.
 */
std::vector<Vertex>&
FaceSubstitution(BuildState* state, IndexType faceId, IndexType sourceVertexId) {
    return EnsureVertexList(&state->face_substitutions_[faceId], sourceVertexId);
}

/**
 * @brief Transforms the point.
 * @param matrix Transformation matrix.
 * @param point Point in model coordinates.
 * @return Transform point.
 */
glm::vec3 TransformPoint(const glm::mat4& matrix, const glm::vec3& point) {
    const auto value = matrix * glm::vec4(point, 1.0f);
    return {value.x, value.y, value.z};
}

/**
 * @brief Tests whether the chamfer editing is finite.
 * @param value Value to store or compare.
 * @return True when the input is finite.
 */
bool IsFinite(const glm::vec3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

/**
 * @brief Accumulates the newell.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @param normal Normal direction in model space.
 */
void AccumulateNewell(const glm::vec3& a, const glm::vec3& b, glm::vec3* normal) {
    normal->x += (a.y - b.y) * (a.z + b.z);
    normal->y += (a.z - b.z) * (a.x + b.x);
    normal->z += (a.x - b.x) * (a.y + b.y);
}

/**
 * @brief Applies the world face area vector operation to the current selection.
 * @param mesh Surface mesh borrowed for the operation.
 * @param face Face to process.
 * @param world World.
 * @return World face area vector.
 */
glm::vec3 WorldFaceAreaVector(const Mesh* mesh, Face face, const glm::mat4& world) {
    if (nullptr == mesh || !mesh->Available(face)) {
        return {};
    }
    glm::vec3 normal{0, 0, 0};
    glm::vec3 first{0, 0, 0};
    glm::vec3 previous{0, 0, 0};
    size_t    count = 0;
    for (const auto vertex : mesh->Vertices(face)) {
        const auto point = TransformPoint(world, ToVec3(&mesh->GetPosition(vertex)));
        if (!IsFinite(point)) {
            return glm::vec3(std::numeric_limits<float>::quiet_NaN());
        }
        if (count == 0) {
            first = point;
        } else {
            AccumulateNewell(previous, point, &normal);
        }
        previous = point;
        ++count;
    }
    if (count < 3) {
        return {};
    }
    AccumulateNewell(previous, first, &normal);
    return normal;
}

/**
 * @brief Tests whether the chamfer editing is finite.
 * @param matrix Transformation matrix.
 * @return True when the input is finite.
 */
bool IsFinite(const glm::mat4& matrix) {
    for (size_t column = 0; column < 4; ++column) {
        for (size_t row = 0; row < 4; ++row) {
            if (!std::isfinite(matrix[column][row])) {
                return false;
            }
        }
    }

    return true;
}

/**
 * @brief Requires an interior twin on every replacement side and a single fan at each corner.
 * @param state Rebuilt patch including the surviving source faces along its border.
 * @return True when the replacement joins the untouched surface along every seam.
 */
bool JoinedPatch(const BuildState& state) {
    const auto& mesh = *state.out_;
    for (auto face : state.patch_faces_) {
        if (!mesh.Available(face)) {
            return false;
        }
        for (auto side : mesh.Halfedges(face)) {
            const auto other = mesh.OppositeHalfedge(side);
            if (!mesh.Available(mesh.GetFace(other)) || !mesh.IsManifold(mesh.ToVertex(side))) {
                return false;
            }
        }
    }
    return !state.patch_faces_.empty();
}

/**
 * @brief Projects the on plane.
 * @param vector Vector.
 * @param normal Normal direction in model space.
 * @return Project on plane.
 */
glm::vec3 ProjectOnPlane(const glm::vec3& vector, const glm::vec3& normal) {
    return vector - normal * glm::dot(vector, normal);
}

/**
 * @brief Applies the quadratic bezier operation to the current selection.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @param c Third operand.
 * @param t Interpolation or ray parameter.
 * @return Quadratic bezier.
 */
glm::vec3 QuadraticBezier(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, float t) {
    const float inv = 1.0f - t;
    return inv * inv * a + 2.0f * inv * t * b + t * t * c;
}

/**
 * @brief Updates the vertex origin.
 * @param state State shared by the current operation.
 * @param vertex Vertex handle in the active mesh.
 * @param origin Origin in model coordinates.
 */
void SetVertexOrigin(BuildState* state, Vertex vertex, Vertex origin) {
    state->vertex_origins_[vertex.Index()] = origin;
}

/**
 * @brief Applies the vertex origin operation to the current selection.
 * @param state State shared by the current operation.
 * @param vertex Vertex handle in the active mesh.
 * @return Vertex origin.
 */
Vertex VertexOrigin(const BuildState* state, Vertex vertex) {
    const auto found = state->vertex_origins_.find(vertex.Index());
    return found == state->vertex_origins_.end() ? Vertex() : found->second;
}

/**
 * @brief Filters the valid edges.
 * @param mesh Surface mesh borrowed for the operation.
 * @param edges Edges participating in the operation.
 * @return Filter valid edges.
 */
std::vector<Edge> FilterValidEdges(const Mesh* mesh, std::span<const Edge> edges) {
    std::vector<Edge> out;
    if (nullptr == mesh) {
        return out;
    }
    out.reserve(edges.size());
    std::unordered_set<IndexType> used;
    used.reserve(edges.size());
    for (const auto edge : edges) {
        if (!IsValidBevelEdge(mesh, &edge)) {
            return {};
        }
        if (used.insert(edge.Index()).second) {
            out.push_back(edge);
        }
    }

    return out;
}

/**
 * @brief Applies the capture topology operation to the current selection.
 * @param state State shared by the current operation.
 */
void CaptureTopology(BuildState* state) {
    if (nullptr == state || nullptr == state->source_ || nullptr == state->out_) {
        return;
    }

    for (const auto vertexId : state->selected_vertex_ids_) {
        const Vertex vertex(vertexId);
        SetVertexOrigin(state, vertex, vertex);
        auto& vertexFaces = state->vertex_faces_[vertexId];
        for (const auto face : state->source_->Faces(vertex)) {
            if (state->source_->Available(face)) {
                vertexFaces.push_back(face);
                MarkAffectedFace(state, face.Index());
            }
        }
        auto& vertexEdges = state->vertex_edges_[vertexId];
        for (const auto edge : state->source_->Edges(vertex)) {
            if (state->source_->Available(edge)) {
                vertexEdges.push_back(edge);
            }
        }
    }
    std::sort(state->affected_face_ids_.begin(), state->affected_face_ids_.end());

    for (const auto faceId : state->affected_face_ids_) {
        const Face          face(faceId);
        std::vector<Vertex> sourceLoop;
        std::vector<Vertex> outputLoop;
        sourceLoop.reserve(state->source_->Valence(face));
        outputLoop.reserve(state->source_->Valence(face));
        for (const auto vertex : state->source_->Vertices(face)) {
            sourceLoop.push_back(vertex);
            SetVertexOrigin(state, vertex, vertex);
            if (!IsMarked(state->selected_vertices_, vertex.Index())) {
                state->original_vertices_.try_emplace(vertex.Index(), vertex);
                outputLoop.push_back(vertex);
            }
        }
        state->source_face_loops_[faceId] = std::move(sourceLoop);
        state->output_face_loops_[faceId] = std::move(outputLoop);

        auto& faceEdges = state->face_edges_[faceId];
        for (const auto halfedge : state->source_->Halfedges(face)) {
            const auto edge = state->source_->GetEdge(halfedge);
            if (state->source_->Available(edge)) {
                faceEdges.push_back(edge);
            }
        }
    }

    for (const auto& [vertexId, vertexEdges] : state->vertex_edges_) {
        (void)vertexId;
        for (const auto edge : vertexEdges) {
            if (state->edges_.contains(edge.Index())) {
                continue;
            }
            EdgeRecord record;
            record.edge_ = edge;
            Halfedge oriented;
            Face     lowestFace;
            for (size_t side = 0; side < 2; ++side) {
                const auto halfedge = state->source_->GetHalfedge(edge, side);
                const auto face     = state->source_->GetFace(halfedge);
                if (!state->source_->Available(face)) {
                    continue;
                }
                record.faces_.push_back(face);
                if (!lowestFace.IsValid() || face.Index() < lowestFace.Index()) {
                    lowestFace = face;
                    oriented   = halfedge;
                }
            }
            if (!oriented.IsValid()) {
                oriented = state->source_->GetHalfedge(edge, 0);
            }
            record.v1_ = state->source_->Source(oriented);
            record.v2_ = state->source_->Target(oriented);
            state->edges_.emplace(edge.Index(), std::move(record));
        }
    }
}

/**
 * @brief Reserves the state.
 * @param state State shared by the current operation.
 * @param selectedEdgesCount Selected edges count.
 */
void ReserveState(BuildState* state, size_t selectedEdgesCount) {
    if (nullptr == state || nullptr == state->source_) {
        return;
    }

    const auto vertexCapacity = selectedEdgesCount * 2 + 1;
    const auto faceCapacity   = selectedEdgesCount * 4 + 1;
    const auto edgeCapacity   = selectedEdgesCount * 8 + 1;
    state->selected_vertex_ids_.reserve(vertexCapacity);
    state->selected_vertices_.reserve(vertexCapacity);
    state->affected_face_ids_.reserve(faceCapacity);
    state->affected_faces_.reserve(faceCapacity);
    state->original_vertices_.reserve(edgeCapacity);
    state->vertex_origins_.reserve(edgeCapacity);
    state->edges_.reserve(edgeCapacity);
    state->vertex_edges_.reserve(vertexCapacity);
    state->vertex_faces_.reserve(vertexCapacity);
    state->face_edges_.reserve(faceCapacity);
    state->source_face_loops_.reserve(faceCapacity);
    state->output_face_loops_.reserve(faceCapacity);
    state->face_substitutions_.reserve(faceCapacity);
    state->split_faces_.reserve(faceCapacity);
    state->split_face_ids_.reserve(selectedEdgesCount * 4 + 1);
    state->bridge_faces_.reserve(selectedEdgesCount * std::max<size_t>(state->segments_count_, 1));
    state->move_data_.reserve(selectedEdgesCount * 8 + 8);
    state->segment_data_.reserve(
        selectedEdgesCount * std::max<size_t>(state->segments_count_, 1) * 4 + 8);
    state->segment_edge_map_.reserve(selectedEdgesCount * 4 + 8);
    state->corner_inset_patches_.reserve(selectedEdgesCount * 2 + 1);
    state->patch_faces_.reserve(
        selectedEdgesCount * std::max<size_t>(state->segments_count_, 1) * 8 + 8);
}

/**
 * @brief Finds the edge record.
 * @param state State shared by the current operation.
 * @param edge Edge to process.
 * @return Borrowed pointer to the edge record, valid while its owner retains the storage.
 */
const EdgeRecord* FindEdgeRecord(const BuildState* state, Edge edge) {
    if (nullptr == state) {
        return nullptr;
    }
    const auto found = state->edges_.find(edge.Index());
    return found == state->edges_.end() ? nullptr : &found->second;
}

/**
 * @brief Finds the source edge.
 * @param state State shared by the current operation.
 * @param a Vertex used by the operation.
 * @param b Vertex used by the operation.
 * @return Handle of the requested edge.
 */
Edge FindSourceEdge(const BuildState* state, Vertex a, Vertex b) {
    if (nullptr == state || nullptr == state->source_) {
        return {};
    }
    const auto edge = state->source_->FindEdge(a, b);
    return edge.IsValid() ? edge : Edge();
}

/**
 * @brief Applies the shared faces operation to the current selection.
 * @param state State shared by the current operation.
 * @param a Edge used by the operation.
 * @param b Edge used by the operation.
 * @return Shared faces.
 */
SmallFaceList SharedFaces(const BuildState* state, Edge a, Edge b) {
    SmallFaceList out;
    const auto*   edgeA = FindEdgeRecord(state, a);
    const auto*   edgeB = FindEdgeRecord(state, b);
    if (nullptr == edgeA || nullptr == edgeB) {
        return out;
    }

    for (const auto faceA : edgeA->faces_) {
        for (const auto faceB : edgeB->faces_) {
            if (faceA == faceB) {
                out.push_back(faceA);
            }
        }
    }

    return out;
}

/**
 * @brief Applies the face contains vertex operation to the current selection.
 * @param state State shared by the current operation.
 * @param face Face to process.
 * @param vertex Vertex handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool FaceContainsVertex(const BuildState* state, Face face, Vertex vertex) {
    const auto found = state->source_face_loops_.find(face.Index());
    if (found == state->source_face_loops_.end()) {
        return false;
    }

    return ContainsVertex(found->second, vertex);
}

/**
 * @brief Applies the world point operation to the current selection.
 * @param state State shared by the current operation.
 * @param vertex Vertex handle in the active mesh.
 * @return World point.
 */
glm::vec3 WorldPoint(const BuildState* state, Vertex vertex) {
    const auto local = ToVec3(&state->source_->GetPosition(vertex));
    return TransformPoint(state->world_, local);
}

/**
 * @brief Applies the world direction between operation to the current selection.
 * @param state State shared by the current operation.
 * @param from Source element.
 * @param to Destination element.
 * @return World direction between.
 */
glm::vec3 WorldDirectionBetween(const BuildState* state, Vertex from, Vertex to) {
    auto direction = WorldPoint(state, to) - WorldPoint(state, from);
    return NormalizeOrZero(&direction);
}

/**
 * @brief Applies the world face normal operation to the current selection.
 * @param state State shared by the current operation.
 * @param face Face to process.
 * @return World face normal.
 */
glm::vec3 WorldFaceNormal(const BuildState* state, Face face) {
    auto normal = WorldFaceAreaVector(state->source_, face, state->world_);
    return NormalizeOrZero(&normal);
}

/**
 * @brief Computes the unit vertex normal from incident faces.
 * @param state State shared by the current operation.
 * @param vertex Vertex handle in the active mesh.
 * @return Unit normal in model space.
 */
glm::vec3 VertexNormal(const BuildState* state, Vertex vertex) {
    glm::vec3  normal{0, 0, 0};
    const auto found = state->vertex_faces_.find(vertex.Index());
    if (found == state->vertex_faces_.end()) {
        return normal;
    }

    for (const auto face : found->second) {
        normal += WorldFaceNormal(state, face);
    }

    return NormalizeOrZero(&normal);
}

/**
 * @brief Applies the face center world operation to the current selection.
 * @param state State shared by the current operation.
 * @param face Face to process.
 * @return Face center world.
 */
glm::vec3 FaceCenterWorld(const BuildState* state, Face face) {
    const auto center = FaceCentroid(state->source_, &face);
    return TransformPoint(state->world_, center);
}

/**
 * @brief Adds the bevel vertex.
 * @param state State shared by the current operation.
 * @param originalVertex Original vertex.
 * @param baseWorld Base world.
 * @param direction Direction in model coordinates.
 * @param valence Valence.
 * @param constraintEdges Constraint edges.
 * @param edgeDirections Edge directions.
 * @return Handle of the requested vertex.
 */
Vertex AddBevelVertex(
    BuildState*                state,
    Vertex                     originalVertex,
    const glm::vec3&           baseWorld,
    const glm::vec3&           direction,
    size_t                     valence,
    std::span<const Edge>      constraintEdges,
    std::span<const glm::vec3> edgeDirections) {
    const auto local  = ToVec3(&state->source_->GetPosition(originalVertex));
    const auto vertex = state->out_->AddVertex(ToPoint(&local));
    state->out_->CopyVertexCustomProperties(originalVertex, vertex);
    SetVertexOrigin(state, vertex, originalVertex);

    MoveData data;
    data.original_vertex_ = originalVertex;
    data.vertex_          = vertex;
    data.base_position_   = baseWorld;
    data.direction_       = direction;
    data.valence_         = valence;
    data.constraint_edge_order_.assign(constraintEdges.begin(), constraintEdges.end());
    data.edge_directions_.assign(edgeDirections.begin(), edgeDirections.end());
    state->move_data_[vertex.Index()] = std::move(data);
    return vertex;
}

/**
 * @brief Applies the link vertex neighbors operation to the current selection.
 * @param state State shared by the current operation.
 * @param a Vertex used by the operation.
 * @param b Vertex used by the operation.
 */
void LinkVertexNeighbors(BuildState* state, Vertex a, Vertex b) {
    auto foundA = state->move_data_.find(a.Index());
    auto foundB = state->move_data_.find(b.Index());
    if (foundA == state->move_data_.end() || foundB == state->move_data_.end()) {
        return;
    }
    PushUnique(&foundA->second.neighbor_vertices_, b);
    PushUnique(&foundB->second.neighbor_vertices_, a);
}

/**
 * @brief Applies the group connected selected edges operation to the current selection.
 * @param state State shared by the current operation.
 * @param selectedEdges Edges selected for the edit.
 * @return Group connected selected edges.
 */
std::vector<std::vector<Edge>> GroupConnectedSelectedEdges(
    const BuildState*     state,
    std::span<const Edge> selectedEdges) {
    std::vector<std::vector<Edge>> components;
    if (nullptr == state || nullptr == state->source_ || selectedEdges.empty()) {
        return components;
    }

    std::vector<std::vector<size_t>> vertexToEdgeIndices(state->source_->VerticesSize());
    for (size_t edgeIndex = 0; edgeIndex < selectedEdges.size(); ++edgeIndex) {
        const auto  edge   = selectedEdges[edgeIndex];
        const auto* record = FindEdgeRecord(state, edge);
        if (nullptr == record) {
            continue;
        }
        vertexToEdgeIndices[record->v1_.Index()].push_back(edgeIndex);
        vertexToEdgeIndices[record->v2_.Index()].push_back(edgeIndex);
    }

    std::vector<std::uint8_t> visited(selectedEdges.size(), 0);
    std::vector<size_t>       stack;
    stack.reserve(selectedEdges.size());
    for (size_t startIndex = 0; startIndex < selectedEdges.size(); ++startIndex) {
        if (visited[startIndex] != 0) {
            continue;
        }
        stack.clear();
        stack.push_back(startIndex);
        std::vector<Edge> component;
        while (!stack.empty()) {
            const auto currentIndex = stack.back();
            stack.pop_back();
            if (visited[currentIndex] != 0) {
                continue;
            }
            visited[currentIndex] = 1;
            const auto current    = selectedEdges[currentIndex];
            component.push_back(current);

            const auto* record = FindEdgeRecord(state, current);
            if (nullptr == record) {
                continue;
            }

            for (const auto vertex : {record->v1_, record->v2_}) {
                for (const auto next : vertexToEdgeIndices[vertex.Index()]) {
                    if (visited[next] == 0) {
                        stack.push_back(next);
                    }
                }
            }
        }
        components.push_back(std::move(component));
    }

    return components;
}

/**
 * @brief Builds the selected vertex graph.
 * @param state State shared by the current operation.
 * @param selectedEdges Edges selected for the edit.
 * @return Selected vertex graph.
 */
std::map<IndexType, VertexInfo> BuildSelectedVertexGraph(
    const BuildState*     state,
    std::span<const Edge> selectedEdges) {
    std::map<IndexType, VertexInfo> info;
    for (const auto edge : selectedEdges) {
        const auto* record = FindEdgeRecord(state, edge);
        if (nullptr == record) {
            continue;
        }

        for (const auto vertex : {record->v1_, record->v2_}) {
            auto& vertexInfo   = info[vertex.Index()];
            vertexInfo.vertex_ = vertex;
            vertexInfo.selected_edges_.push_back(edge);
        }
    }

    return info;
}

/**
 * @brief Applies the group edges by shared face operation to the current selection.
 * @param state State shared by the current operation.
 * @param edges Edges participating in the operation.
 * @return Group edges by shared face.
 */
std::vector<std::vector<Edge>> GroupEdgesBySharedFace(
    const BuildState*     state,
    std::span<const Edge> edges) {
    std::vector<std::vector<Edge>> groups;
    if (edges.empty()) {
        return groups;
    }

    std::vector<std::vector<size_t>> adjacency(edges.size());
    for (size_t i = 0; i < edges.size(); ++i) {
        for (size_t j = i + 1; j < edges.size(); ++j) {
            if (SharedFaces(state, edges[i], edges[j]).empty()) {
                continue;
            }
            adjacency[i].push_back(j);
            adjacency[j].push_back(i);
        }
    }

    std::vector<bool>   visited(edges.size(), false);
    std::vector<size_t> stack;
    stack.reserve(edges.size());
    for (size_t edgeIndex = 0; edgeIndex < edges.size(); ++edgeIndex) {
        if (visited[edgeIndex]) {
            continue;
        }
        stack.clear();
        stack.push_back(edgeIndex);
        std::vector<Edge> group;
        while (!stack.empty()) {
            const auto current = stack.back();
            stack.pop_back();
            if (visited[current]) {
                continue;
            }
            visited[current] = true;
            group.push_back(edges[current]);
            for (const auto next : adjacency[current]) {
                if (!visited[next]) {
                    stack.push_back(next);
                }
            }
        }
        groups.push_back(std::move(group));
    }

    return groups;
}

/**
 * @brief Selects the most aligned edge.
 * @param state State shared by the current operation.
 * @param group Group.
 * @param normal Normal direction in model space.
 * @return Select most aligned edge.
 */
Edge SelectMostAlignedEdge(
    const BuildState*     state,
    std::span<const Edge> group,
    const glm::vec3&      normal) {
    Edge  best;
    float bestDot = -1e30f;
    for (const auto edge : group) {
        const auto* record = FindEdgeRecord(state, edge);
        if (nullptr == record) {
            continue;
        }
        const auto  direction = WorldDirectionBetween(state, record->v1_, record->v2_);
        const float value     = std::abs(glm::dot(direction, normal));
        if (value > bestDot) {
            bestDot = value;
            best    = edge;
        }
    }

    return best;
}

/**
 * @brief Calculates the average group direction.
 * @param state State shared by the current operation.
 * @param edges Edges participating in the operation.
 * @param centralVertex Central vertex.
 * @return Calculate average group direction.
 */
glm::vec3 CalculateAverageGroupDirection(
    const BuildState*     state,
    std::span<const Edge> edges,
    Vertex                centralVertex) {
    if (edges.empty()) {
        return {};
    }
    glm::vec3  groupDirection{0, 0, 0};
    const auto center = WorldPoint(state, centralVertex);
    for (const auto edge : edges) {
        const auto* record = FindEdgeRecord(state, edge);
        if (nullptr == record) {
            continue;
        }
        const auto neighbor  = record->v1_ == centralVertex ? record->v2_ : record->v1_;
        auto       direction = WorldPoint(state, neighbor) - center;
        direction            = NormalizeOrZero(&direction);
        groupDirection += direction;
    }
    groupDirection /= static_cast<float>(edges.size());
    return NormalizeOrZero(&groupDirection);
}

/**
 * @brief Computes the aligned bisector.
 * @param state State shared by the current operation.
 * @param vertex Vertex handle in the active mesh.
 * @param group Group.
 * @param bisector Bisector.
 * @return Aligned bisector.
 */
std::optional<glm::vec3> ComputeAlignedBisector(
    const BuildState*     state,
    Vertex                vertex,
    std::span<const Edge> group,
    const glm::vec3&      bisector) {
    std::vector<std::pair<IndexType, int>> faceCount;
    faceCount.reserve(group.size() * 2);
    for (const auto edge : group) {
        const auto* record = FindEdgeRecord(state, edge);
        if (nullptr == record) {
            continue;
        }

        for (const auto face : record->faces_) {
            const auto found =
                std::find_if(faceCount.begin(), faceCount.end(), [face](const auto& item) {
                    return item.first == face.Index();
                });
            if (found == faceCount.end()) {
                faceCount.emplace_back(face.Index(), 1);
            } else {
                ++found->second;
            }
        }
    }
    std::sort(faceCount.begin(), faceCount.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.first < rhs.first;
    });

    glm::vec3 groupSurface{0, 0, 0};
    int       count = 0;
    for (const auto& [faceId, repeats] : faceCount) {
        if (repeats < 2) {
            continue;
        }
        const Face face(faceId);
        if (!FaceContainsVertex(state, face, vertex)) {
            continue;
        }
        groupSurface += WorldFaceNormal(state, face);
        ++count;
    }
    if (count == 0) {
        return std::nullopt;
    }

    groupSurface                = NormalizeOrZero(&groupSurface);
    auto direction              = ProjectOnPlane(bisector, groupSurface);
    direction                   = NormalizeOrZero(&direction);
    const auto averageDirection = CalculateAverageGroupDirection(state, group, vertex);
    if (glm::dot(direction, averageDirection) < 0.0f) {
        return direction * -1.0f;
    }

    return std::nullopt;
}

/**
 * @brief Finds the connected edges with group edges.
 * @param state State shared by the current operation.
 * @param group Group.
 * @param selectedEdges Edges selected for the edit.
 * @return Connected edges with group edges.
 */
std::vector<Edge> FindConnectedEdgesWithGroupEdges(
    const BuildState*     state,
    std::span<const Edge> group,
    std::span<const Edge> selectedEdges) {
    std::unordered_set<IndexType> selectedIds;
    selectedIds.reserve(selectedEdges.size());
    for (const auto edge : selectedEdges) {
        selectedIds.insert(edge.Index());
    }

    std::vector<Edge> connected;
    for (const auto edge : group) {
        const auto* record = FindEdgeRecord(state, edge);
        if (nullptr == record) {
            continue;
        }

        for (const auto face : record->faces_) {
            const auto faceEdges = state->face_edges_.find(face.Index());
            if (faceEdges == state->face_edges_.end()) {
                continue;
            }

            for (const auto faceEdge : faceEdges->second) {
                if (selectedIds.contains(faceEdge.Index()) &&
                    !ContainsEdgeId(connected, faceEdge)) {
                    connected.push_back(faceEdge);
                }
            }
        }
    }

    return connected;
}

/**
 * @brief Tests which end of an oriented profile belongs to the outgoing segment.
 * @param mesh Original surface.
 * @param edge Profile edge with two incident faces.
 * @param face One of the incident faces.
 * @param vertex Profile endpoint.
 * @return True when the face traverses the selected edge from this endpoint.
 */
bool IsOutgoing(const Mesh& mesh, Edge edge, Face face, Vertex vertex) {
    const auto h = mesh.GetHalfedge(edge, 0);
    return (mesh.GetFace(h) == face) == (mesh.Source(h) == vertex);
}

/**
 * @brief Stops a bevel where a collinear continuation leaves the selected region.
 * @param state Private patch under construction.
 * @param selected Selected edge with a face on each side.
 * @param edgeDirection Unit vector toward the selected half, in world space.
 * @param connectedEdges Unselected edges incident to this endpoint.
 * @param result Endpoint record receiving both rails and the stationary stop.
 * @return True after installing substitutions for the complete endpoint fan.
 */
bool TryStopProfile(
    BuildState*           state,
    const EdgeRecord&     selected,
    const glm::vec3&      edgeDirection,
    std::span<const Edge> connectedEdges,
    BevelVertexResult&    result) {
    if (selected.faces_.size() != 2 || connectedEdges.size() > 2) {
        return false;
    }
    const auto vertex       = result.original_vertex_;
    const auto selectedEdge = selected.edge_;
    for (const auto edge : connectedEdges) {
        const auto* record = FindEdgeRecord(state, edge);
        if (!record || record->faces_.size() != 2) {
            continue;
        }
        const auto other        = record->v1_ == vertex ? record->v2_ : record->v1_;
        const auto continuation = WorldDirectionBetween(state, vertex, other);
        if (glm::dot(continuation, edgeDirection) > -1.f + 1.e-6f) {
            continue;
        }
        const auto shared = SharedFaces(state, edge, selectedEdge);
        Face       sliced, adjacent;
        bool       retainDiagonal = false;
        if (connectedEdges.size() == 2 && shared.size_ == 1) {
            const auto opposite = [&](const EdgeRecord& pair) {
                return pair.faces_[pair.faces_[0] == shared.front() ? 1 : 0];
            };
            sliced   = opposite(selected);
            adjacent = opposite(*record);
            const auto difference =
                WorldFaceNormal(state, sliced) - WorldFaceNormal(state, adjacent);
            if (glm::dot(difference, difference) >
                kGeometryRelativeEpsilon * kGeometryRelativeEpsilon) {
                continue;
            }

            /*
             * A diagonal heading away from the cut can keep its original endpoint.
             * A diagonal heading into removed material must start on the new rail.
             */
            const auto  diagonal = connectedEdges[connectedEdges.front() == edge ? 1 : 0];
            const auto* link     = FindEdgeRecord(state, diagonal);
            if (!link) {
                continue;
            }
            const auto tip = link->v1_ == vertex ? link->v2_ : link->v1_;
            retainDiagonal = glm::dot(WorldDirectionBetween(state, vertex, tip), edgeDirection) <
                             -kGeometryRelativeEpsilon;
        } else if (connectedEdges.size() != 1 || shared.size_ != 2) {
            continue;
        }

        result.stop_ = state->out_->AddVertex(vertex);
        state->out_->CopyVertexCustomProperties(vertex, result.stop_);
        SetVertexOrigin(state, result.stop_, vertex);
        for (const auto face : selected.faces_) {
            const bool forward = IsOutgoing(*state->source_, selectedEdge, face, vertex);
            const auto tangent = forward ? edgeDirection : -edgeDirection;
            auto       inward  = glm::cross(WorldFaceNormal(state, face), tangent);
            inward             = NormalizeOrZero(&inward);
            const auto rail    = AddBevelVertex(
                state,
                vertex,
                WorldPoint(state, vertex),
                inward,
                1,
                {&selectedEdge, 1},
                {&edgeDirection, 1});
            result.new_vertices_.push_back(rail);
            EnsureVertexList(&result.face_vertex_map_, face.Index()).push_back(rail);

            /*
             * Whichever polygon contains the cap segment must traverse
             * its two vertices in the original orientation.
             */
            Face closing = face;
            if (face == sliced) {
                if (retainDiagonal) {
                    FaceSubstitution(state, adjacent.Index(), vertex.Index()) = {result.stop_};
                } else {
                    FaceSubstitution(state, face.Index(), vertex.Index()) = {rail};
                    closing                                               = adjacent;
                }
            }
            auto& corner = FaceSubstitution(state, closing.Index(), vertex.Index());
            corner       = {rail};
            corner.insert(forward ? corner.begin() : corner.end(), result.stop_);
        }
        return true;
    }
    return false;
}

/**
 * @brief Applies the bevel end vertex operation to the current selection.
 * @param state State shared by the current operation.
 * @param info Info.
 * @return Bevel end vertex.
 */
std::optional<BevelVertexResult> BevelEndVertex(BuildState* state, const VertexInfo& info) {
    if (info.selected_edges_.size() != 1) {
        return std::nullopt;
    }
    const auto  selectedEdge   = info.selected_edges_[0];
    const auto* selectedRecord = FindEdgeRecord(state, selectedEdge);
    if (nullptr == selectedRecord) {
        return std::nullopt;
    }

    const auto otherVertex =
        selectedRecord->v1_ == info.vertex_ ? selectedRecord->v2_ : selectedRecord->v1_;
    const auto edgeDirection = WorldDirectionBetween(state, info.vertex_, otherVertex);

    std::vector<Edge> connectedEdges;
    for (const auto edge : state->vertex_edges_.at(info.vertex_.Index())) {
        if (edge.Index() != selectedEdge.Index()) {
            connectedEdges.push_back(edge);
        }
    }

    BevelVertexResult result;
    result.valence_         = 1;
    result.original_vertex_ = info.vertex_;

    /*
     * Check the whole fan before allocating ordinary corner vertices.
     * This keeps the result independent of incident edge iteration order.
     */
    if (TryStopProfile(state, *selectedRecord, edgeDirection, connectedEdges, result)) {
        return result;
    }

    for (const auto connectedEdge : connectedEdges) {
        const auto* connectedRecord = FindEdgeRecord(state, connectedEdge);
        if (nullptr == connectedRecord) {
            continue;
        }
        const auto other =
            connectedRecord->v1_ == info.vertex_ ? connectedRecord->v2_ : connectedRecord->v1_;
        auto direction = WorldDirectionBetween(state, info.vertex_, other);

        if (std::abs(glm::dot(direction, edgeDirection)) >= 1.0f - 1e-6f) {
            const auto sharedFaces = SharedFaces(state, connectedEdge, selectedEdge);
            if (!sharedFaces.empty()) {
                auto faceNormal = WorldFaceNormal(state, sharedFaces.front());
                direction       = glm::cross(faceNormal, direction);
                direction       = NormalizeOrZero(&direction);
                const auto inward =
                    FaceCenterWorld(state, sharedFaces.front()) - WorldPoint(state, info.vertex_);
                if (glm::dot(direction, inward) < 0.0f) {
                    direction *= -1.0f;
                }
            }
        }

        const Edge      constraints[] = {selectedEdge};
        const glm::vec3 directions[]  = {edgeDirection};
        const auto      newVertex     = AddBevelVertex(
            state,
            info.vertex_,
            WorldPoint(state, info.vertex_),
            direction,
            result.valence_,
            constraints,
            directions);
        result.new_vertices_.push_back(newVertex);

        for (const auto face : connectedRecord->faces_) {
            if (FaceContainsVertex(state, face, info.vertex_)) {
                PushUnique(&EnsureVertexList(&result.face_vertex_map_, face.Index()), newVertex);
            }
        }
        SetVertex(&result.edge_vertex_map_, connectedEdge.Index(), newVertex);
    }

    return result;
}

/** @brief An inward vector from the local winding also works outside the face centroid. */
glm::vec3 CornerInward(const BuildState* state, Face face, Vertex corner, Vertex neighbor) {
    const auto& loop = state->source_face_loops_.at(face.Index());
    const auto pos = std::find(loop.begin(), loop.end(), corner) - loop.begin();
    const float sign = loop[(pos + 1) % loop.size()] == neighbor ? 1.f : -1.f;
    return sign * glm::cross(WorldFaceNormal(state, face),
                             WorldDirectionBetween(state, corner, neighbor));
}

/**
 * @brief Applies the bevel corner vertex operation to the current selection.
 * @param state State shared by the current operation.
 * @param info Info.
 * @return Bevel corner vertex.
 */
std::optional<BevelVertexResult> BevelCornerVertex(BuildState* state, const VertexInfo& info) {
    if (info.selected_edges_.size() != 2) {
        return std::nullopt;
    }

    const auto  edge1   = info.selected_edges_[0];
    const auto  edge2   = info.selected_edges_[1];
    const auto* record1 = FindEdgeRecord(state, edge1);
    const auto* record2 = FindEdgeRecord(state, edge2);
    if (nullptr == record1 || nullptr == record2) {
        return std::nullopt;
    }

    const auto v1         = record1->v1_ == info.vertex_ ? record1->v2_ : record1->v1_;
    const auto v2         = record2->v1_ == info.vertex_ ? record2->v2_ : record2->v1_;
    const auto dir1       = WorldDirectionBetween(state, info.vertex_, v1);
    const auto dir2       = WorldDirectionBetween(state, info.vertex_, v2);
    auto       faceNormal = glm::cross(dir1, dir2);
    faceNormal            = NormalizeOrZero(&faceNormal);

    BevelVertexResult result;
    result.valence_         = 2;
    result.original_vertex_ = info.vertex_;
    result.selected_edges_  = info.selected_edges_;

    const Edge      constraints[] = {edge1, edge2};
    const glm::vec3 directions[]  = {dir1, dir2};
    for (const auto face : SharedFaces(state, edge1, edge2)) {
        auto bisector = dir1 + dir2;
        bisector      = NormalizeOrZero(&bisector);
        if (glm::length(bisector) <= 1e-8f) {
            auto normal = WorldFaceNormal(state, face);
            bisector    = glm::cross(normal, dir1);
            bisector    = NormalizeOrZero(&bisector);
        }
        const auto inward = CornerInward(state, face, info.vertex_, v1);
        if (glm::dot(bisector, inward) < 0.0f) {
            bisector *= -1.0f;
        }

        const auto newVertex = AddBevelVertex(
            state,
            info.vertex_,
            WorldPoint(state, info.vertex_),
            bisector,
            result.valence_,
            constraints,
            directions);
        result.new_vertices_.push_back(newVertex);
        EnsureVertexList(&result.face_vertex_map_, face.Index()).push_back(newVertex);
    }

    std::vector<Edge> connectedEdges;
    for (const auto edge : state->vertex_edges_.at(info.vertex_.Index())) {
        if (edge.Index() != edge1.Index() && edge.Index() != edge2.Index()) {
            connectedEdges.push_back(edge);
        }
    }

    for (const auto& group : GroupEdgesBySharedFace(state, connectedEdges)) {
        const auto  bestEdge   = SelectMostAlignedEdge(state, group, faceNormal);
        const auto* bestRecord = FindEdgeRecord(state, bestEdge);
        if (nullptr == bestRecord) {
            continue;
        }
        const auto other     = bestRecord->v1_ == info.vertex_ ? bestRecord->v2_ : bestRecord->v1_;
        auto       direction = WorldDirectionBetween(state, info.vertex_, other);
        auto       bisector  = dir1 + dir2;
        bisector             = NormalizeOrZero(&bisector);
        if (const auto aligned = ComputeAlignedBisector(state, info.vertex_, group, bisector)) {
            direction = *aligned;
        }

        const auto newVertex = AddBevelVertex(
            state,
            info.vertex_,
            WorldPoint(state, info.vertex_),
            direction,
            result.valence_,
            constraints,
            directions);
        result.new_vertices_.push_back(newVertex);

        for (const auto groupEdge : group) {
            const auto* groupRecord = FindEdgeRecord(state, groupEdge);
            if (nullptr == groupRecord) {
                continue;
            }

            for (const auto face : groupRecord->faces_) {
                if (FaceContainsVertex(state, face, info.vertex_)) {
                    PushUnique(
                        &EnsureVertexList(&result.face_vertex_map_, face.Index()), newVertex);
                }
            }
        }
        SetVertex(&result.edge_vertex_map_, bestEdge.Index(), newVertex);
    }

    return result;
}

/**
 * @brief Applies the bevel junction vertex operation to the current selection.
 * @param state State shared by the current operation.
 * @param info Info.
 * @return Bevel junction vertex.
 */
std::optional<BevelVertexResult> BevelJunctionVertex(BuildState* state, const VertexInfo& info) {
    if (info.selected_edges_.size() <= 2) {
        return std::nullopt;
    }

    BevelVertexResult result;
    result.valence_         = info.selected_edges_.size();
    result.original_vertex_ = info.vertex_;
    result.selected_edges_  = info.selected_edges_;

    std::vector<IndexType> processedFaces;
    processedFaces.reserve(info.selected_edges_.size() * 2);
    for (size_t i = 0; i < info.selected_edges_.size(); ++i) {
        for (size_t j = i + 1; j < info.selected_edges_.size(); ++j) {
            const auto  edgeA   = info.selected_edges_[i];
            const auto  edgeB   = info.selected_edges_[j];
            const auto* recordA = FindEdgeRecord(state, edgeA);
            const auto* recordB = FindEdgeRecord(state, edgeB);
            if (nullptr == recordA || nullptr == recordB) {
                continue;
            }
            const auto vA   = recordA->v1_ == info.vertex_ ? recordA->v2_ : recordA->v1_;
            const auto vB   = recordB->v1_ == info.vertex_ ? recordB->v2_ : recordB->v1_;
            const auto dirA = WorldDirectionBetween(state, info.vertex_, vA);
            const auto dirB = WorldDirectionBetween(state, info.vertex_, vB);

            for (const auto face : SharedFaces(state, edgeA, edgeB)) {
                if (std::find(processedFaces.begin(), processedFaces.end(), face.Index()) !=
                    processedFaces.end()) {
                    continue;
                }
                processedFaces.push_back(face.Index());

                auto direction = dirA + dirB;
                direction      = NormalizeOrZero(&direction);
                if (glm::length(direction) <= 1e-8f) {
                    auto normal = WorldFaceNormal(state, face);
                    direction   = glm::cross(normal, dirA);
                    direction   = NormalizeOrZero(&direction);
                }
                // A multi-strip miter in an acute reentrant notch can fold
                // back over its neighbors. Keep the conservative join there.
                const bool acute = glm::dot(dirA, dirB) > kGeometryRelativeEpsilon;
                if ((!acute || state->segments_count_ == 1) &&
                    glm::dot(direction, CornerInward(state, face, info.vertex_, vA)) < 0.f) {
                    direction *= -1.f;
                }

                const Edge      constraints[] = {edgeA, edgeB};
                const glm::vec3 directions[]  = {dirA, dirB};
                const auto      newVertex     = AddBevelVertex(
                    state,
                    info.vertex_,
                    WorldPoint(state, info.vertex_),
                    direction,
                    result.valence_,
                    constraints,
                    directions);
                result.new_vertices_.push_back(newVertex);
                EnsureVertexList(&result.face_vertex_map_, face.Index()).push_back(newVertex);
            }
        }
    }

    std::vector<Edge> connectedEdges;
    for (const auto edge : state->vertex_edges_.at(info.vertex_.Index())) {
        if (!ContainsEdgeId(info.selected_edges_, edge)) {
            connectedEdges.push_back(edge);
        }
    }

    const auto vertexNormal = VertexNormal(state, info.vertex_);
    for (const auto& group : GroupEdgesBySharedFace(state, connectedEdges)) {
        const auto  bestEdge   = SelectMostAlignedEdge(state, group, vertexNormal);
        const auto* bestRecord = FindEdgeRecord(state, bestEdge);
        if (nullptr == bestRecord) {
            continue;
        }
        const auto other     = bestRecord->v1_ == info.vertex_ ? bestRecord->v2_ : bestRecord->v1_;
        auto       direction = WorldDirectionBetween(state, info.vertex_, other);
        const auto connectedSelected =
            FindConnectedEdgesWithGroupEdges(state, group, info.selected_edges_);
        const auto bisector =
            CalculateAverageGroupDirection(state, connectedSelected, info.vertex_);
        if (const auto aligned = ComputeAlignedBisector(state, info.vertex_, group, bisector)) {
            direction = *aligned;
        }

        std::vector<Edge>      constraints;
        std::vector<glm::vec3> directions;
        constraints.reserve(info.selected_edges_.size());
        directions.reserve(info.selected_edges_.size());
        for (const auto selectedEdge : info.selected_edges_) {
            const auto* selectedRecord = FindEdgeRecord(state, selectedEdge);
            if (nullptr == selectedRecord) {
                continue;
            }
            const auto selectedOther =
                selectedRecord->v1_ == info.vertex_ ? selectedRecord->v2_ : selectedRecord->v1_;
            constraints.push_back(selectedEdge);
            directions.push_back(WorldDirectionBetween(state, info.vertex_, selectedOther));
        }

        const auto newVertex = AddBevelVertex(
            state,
            info.vertex_,
            WorldPoint(state, info.vertex_),
            direction,
            result.valence_,
            constraints,
            directions);
        result.new_vertices_.push_back(newVertex);

        for (const auto groupEdge : group) {
            const auto* groupRecord = FindEdgeRecord(state, groupEdge);
            if (nullptr == groupRecord) {
                continue;
            }

            for (const auto face : groupRecord->faces_) {
                if (FaceContainsVertex(state, face, info.vertex_)) {
                    PushUnique(
                        &EnsureVertexList(&result.face_vertex_map_, face.Index()), newVertex);
                }
            }
        }
        SetVertex(&result.edge_vertex_map_, bestEdge.Index(), newVertex);
    }

    return result;
}

/**
 * @brief Retrieves the ordered split.
 * @param state State shared by the current operation.
 * @param face Face to process.
 * @param oldVertex Old vertex.
 * @param edgeVertexMap Edge vertex map.
 * @return Ordered split.
 */
std::vector<Vertex> GetOrderedSplit(
    const BuildState* state,
    Face              face,
    Vertex            oldVertex,
    const VertexById& edgeVertexMap) {
    const auto found = state->source_face_loops_.find(face.Index());
    if (found == state->source_face_loops_.end()) {
        return {};
    }
    const auto& loop = found->second;
    auto        it   = std::find(loop.begin(), loop.end(), oldVertex);
    if (it == loop.end()) {
        return {};
    }
    const size_t index   = static_cast<size_t>(std::distance(loop.begin(), it));
    const auto   prev    = loop[(index + loop.size() - 1) % loop.size()];
    const auto   next    = loop[(index + 1) % loop.size()];
    const auto   inEdge  = FindSourceEdge(state, oldVertex, prev);
    const auto   outEdge = FindSourceEdge(state, oldVertex, next);
    if (!inEdge.IsValid() || !outEdge.IsValid()) {
        return {};
    }
    const auto* inVertex  = FindVertex(&edgeVertexMap, inEdge.Index());
    const auto* outVertex = FindVertex(&edgeVertexMap, outEdge.Index());
    if (nullptr == inVertex || nullptr == outVertex) {
        return {};
    }

    return {*inVertex, *outVertex};
}

/**
 * @brief Applies the bevel face substitutions.
 * @param state State shared by the current operation.
 * @param results Results.
 */
void ApplyBevelFaceSubstitutions(
    BuildState*                                   state,
    const std::map<IndexType, BevelVertexResult>& results) {
    for (const auto& [sourceVertexId, result] : results) {
        if (result.stop_.IsValid()) {
            continue;
        }
        const Vertex sourceVertex(sourceVertexId);
        for (const auto& [faceId, new_vertices] : result.face_vertex_map_) {
            if (new_vertices.size() >= 2) {
                const auto ordered =
                    GetOrderedSplit(state, Face(faceId), sourceVertex, result.edge_vertex_map_);
                if (ordered.size() == 2) {
                    FaceSubstitution(state, faceId, sourceVertexId) = ordered;
                    MarkSplitFace(state, faceId);
                }
            } else if (new_vertices.size() == 1) {
                auto& replacement = FaceSubstitution(state, faceId, sourceVertexId);
                replacement       = {new_vertices.front()};
            }
        }
    }

    for (const auto& [faceId, substitutions] : state->face_substitutions_) {
        const auto sourceLoop = state->source_face_loops_.find(faceId);
        if (substitutions.empty() || sourceLoop == state->source_face_loops_.end()) {
            continue;
        }
        std::vector<Vertex> finalLoop;
        finalLoop.reserve(sourceLoop->second.size() * 2);
        for (const auto sourceVertex : sourceLoop->second) {
            const auto* replacement = FindVertexList(&substitutions, sourceVertex.Index());
            if (nullptr != replacement) {
                finalLoop.insert(finalLoop.end(), replacement->begin(), replacement->end());
            } else {
                const auto outputVertex = state->original_vertices_.find(sourceVertex.Index());
                if (outputVertex != state->original_vertices_.end() &&
                    outputVertex->second.IsValid()) {
                    finalLoop.push_back(outputVertex->second);
                }
            }
        }
        state->output_face_loops_[faceId] = std::move(finalLoop);
    }
}

/**
 * @brief Builds the segment chain.
 * @param state State shared by the current operation.
 * @param start Initial position or index.
 * @param end End position or past-the-end index.
 * @param edgeDirection Edge direction.
 * @return Segment chain.
 */
std::vector<Vertex>
BuildSegmentChain(BuildState* state, Vertex start, Vertex end, const glm::vec3& edgeDirection) {
    const auto key = MakePair(start, end);
    if (const auto found = state->segment_edge_map_.find(key);
        found != state->segment_edge_map_.end()) {
        auto chain = found->second;
        if (!chain.empty() && chain.front() != start) {
            std::reverse(chain.begin(), chain.end());
        }

        return chain;
    }

    std::vector<Vertex> chain{start};
    chain.reserve(state->segments_count_ + 1);
    const auto midpoint = glm::mix(
        ToVec3(&state->out_->GetPosition(start)), ToVec3(&state->out_->GetPosition(end)), 0.5f);
    auto origins = state->out_->GetVertexProperty<Base::VertexStencil>(Base::kVertexStencil);
    for (size_t i = 1; i < state->segments_count_; ++i) {
        const auto vertex  = state->out_->AddVertex(ToPoint(&midpoint));
        const auto originA = VertexOrigin(state, start);
        const auto originB = VertexOrigin(state, end);
        if (originA.IsValid() && originA == originB) {
            state->out_->CopyVertexCustomProperties(originA, vertex);
            SetVertexOrigin(state, vertex, originA);
        }
        if (origins) {
            const double                             t = double(i) / state->segments_count_;
            const std::array<Base::VertexStencil, 2> endpoints{origins[start], origins[end]};
            origins.Set(vertex, Base::VertexStencil::Blend(endpoints, std::array{1 - t, t}));
        }
        state->segment_data_[vertex.Index()] = SegmentData{vertex, start, end, i, edgeDirection};
        chain.push_back(vertex);
    }
    chain.push_back(end);
    state->segment_edge_map_.emplace(key, chain);
    return chain;
}

/**
 * @brief Builds the segment chains.
 * @param state State shared by the current operation.
 * @param nv1Face1 Nv1 face1.
 * @param nv1Face2 Nv1 face2.
 * @param nv2Face1 Nv2 face1.
 * @param nv2Face2 Nv2 face2.
 * @param edge Edge to process.
 * @return Segment chains.
 */
std::pair<std::vector<Vertex>, std::vector<Vertex>> BuildSegmentChains(
    BuildState* state,
    Vertex      nv1Face1,
    Vertex      nv1Face2,
    Vertex      nv2Face1,
    Vertex      nv2Face2,
    Edge        edge) {
    const auto* record = FindEdgeRecord(state, edge);
    if (nullptr == record) {
        return {{}, {}};
    }

    const auto edgeDirection = WorldDirectionBetween(state, record->v1_, record->v2_);

    return {
        BuildSegmentChain(state, nv1Face1, nv1Face2, edgeDirection),
        BuildSegmentChain(state, nv2Face1, nv2Face2, edgeDirection * -1.0f),
    };
}

/**
 * @brief Creates the bridge faces.
 * @param state State shared by the current operation.
 * @param edgeGroup Edge group.
 * @param results Results.
 */
void CreateBridgeFaces(
    BuildState*                                   state,
    std::span<const Edge>                         edgeGroup,
    const std::map<IndexType, BevelVertexResult>& results) {
    for (const auto edge : edgeGroup) {
        const auto* record = FindEdgeRecord(state, edge);
        if (nullptr == record || record->faces_.size() != 2) {
            continue;
        }

        const auto result1 = results.find(record->v1_.Index());
        const auto result2 = results.find(record->v2_.Index());
        if (result1 == results.end() || result2 == results.end()) {
            continue;
        }

        const auto  face1 = record->faces_[0];
        const auto  face2 = record->faces_[1];
        const auto* g1a   = FindVertexList(&result1->second.face_vertex_map_, face1.Index());
        const auto* g1b   = FindVertexList(&result1->second.face_vertex_map_, face2.Index());
        const auto* g2a   = FindVertexList(&result2->second.face_vertex_map_, face1.Index());
        const auto* g2b   = FindVertexList(&result2->second.face_vertex_map_, face2.Index());
        if (nullptr == g1a || nullptr == g1b || nullptr == g2a || nullptr == g2b || g1a->empty() ||
            g1b->empty() || g2a->empty() || g2b->empty()) {
            continue;
        }

        const auto chains =
            BuildSegmentChains(state, g1a->front(), g1b->front(), g2a->front(), g2b->front(), edge);
        const auto& c1 = chains.first;
        const auto& c2 = chains.second;
        if (c1.size() < 2 || c2.size() < 2) {
            continue;
        }

        const auto face1Loop = state->source_face_loops_.find(face1.Index());
        if (face1Loop == state->source_face_loops_.end()) {
            continue;
        }
        const auto& loop = face1Loop->second;
        auto        i1   = std::find(loop.begin(), loop.end(), record->v1_);
        auto        i2   = std::find(loop.begin(), loop.end(), record->v2_);
        if (i1 == loop.end() || i2 == loop.end()) {
            continue;
        }
        const size_t index1    = static_cast<size_t>(std::distance(loop.begin(), i1));
        const size_t index2    = static_cast<size_t>(std::distance(loop.begin(), i2));
        const bool   isForward = (index1 + 1) % loop.size() == index2;

        for (size_t i = 0; i + 1 < c1.size(); ++i) {
            if (isForward) {
                state->bridge_faces_.push_back({c2[i], c1[i], c1[i + 1], c2[i + 1]});
            } else {
                state->bridge_faces_.push_back({c1[i], c2[i], c2[i + 1], c1[i + 1]});
            }
        }
        /*
         * Retain one end face per stopped profile. Its rim must traverse
         * every shared segment in the opposite direction to the strip.
         */
        const auto cap = [&](Vertex stop, const std::vector<Vertex>& chain, bool reverse) {
            if (stop.IsValid()) {
                auto& rim = state->bridge_faces_.emplace_back(chain);
                if (reverse) {
                    std::reverse(rim.begin(), rim.end());
                }
                rim.push_back(stop);
            }
        };
        cap(result1->second.stop_, c1, isForward);
        cap(result2->second.stop_, c2, !isForward);
        LinkVertexNeighbors(state, g1a->front(), g2a->front());
        LinkVertexNeighbors(state, g1b->front(), g2b->front());
    }
}

/**
 * @brief Inserts the segments into loop.
 * @param state State shared by the current operation.
 * @param vertices Vertex data in traversal order.
 * @return Insert segments into loop.
 */
InsertLoopResult InsertSegmentsIntoLoop(const BuildState* state, std::span<const Vertex> vertices) {
    InsertLoopResult out;
    for (size_t i = 0; i < vertices.size(); ++i) {
        const auto v1 = vertices[i];
        const auto v2 = vertices[(i + 1) % vertices.size()];
        out.new_loop_.push_back(v1);
        out.new_order_.push_back(v1);

        const auto found = state->segment_edge_map_.find(MakePair(v1, v2));
        if (found == state->segment_edge_map_.end()) {
            continue;
        }

        const auto&         chain = found->second;
        std::vector<Vertex> edgeVertices;
        if (v1 == chain.front() && v2 == chain.back()) {
            for (size_t j = 1; j + 1 < chain.size(); ++j) {
                out.new_loop_.push_back(chain[j]);
                edgeVertices.push_back(chain[j]);
            }
        } else if (v2 == chain.front() && v1 == chain.back()) {
            for (size_t j = chain.size() - 1; j-- > 1;) {
                out.new_loop_.push_back(chain[j]);
                edgeVertices.push_back(chain[j]);
            }
        }
        if (!edgeVertices.empty()) {
            out.new_order_.push_back(std::move(edgeVertices));
        }
    }

    return out;
}

/**
 * @brief Inserts the face segments.
 * @param state State shared by the current operation.
 */
void InsertFaceSegments(BuildState* state) {
    for (const auto faceId : state->split_face_ids_) {
        const auto found = state->output_face_loops_.find(faceId);
        if (found == state->output_face_loops_.end() || found->second.empty()) {
            continue;
        }
        found->second = InsertSegmentsIntoLoop(state, found->second).new_loop_;
    }
}

/**
 * @brief Builds the ordered vertex loop.
 * @param state State shared by the current operation.
 * @param vertices Vertex data in traversal order.
 * @return Ordered vertex loop.
 */
std::vector<Vertex> BuildOrderedVertexLoop(
    const BuildState*       state,
    std::span<const Vertex> vertices) {
    if (vertices.empty()) {
        return {};
    }

    std::unordered_set<IndexType> vertexIds;
    vertexIds.reserve(vertices.size());
    for (const auto vertex : vertices) {
        if (state->out_->Available(vertex)) {
            vertexIds.insert(vertex.Index());
        }
    }
    if (vertexIds.size() < 3) {
        return {};
    }

    std::vector<std::pair<IndexType, std::vector<Vertex>>> adjacency;
    adjacency.reserve(vertices.size());
    for (const auto vertex : vertices) {
        auto& neighbors = adjacency.emplace_back(vertex.Index(), std::vector<Vertex>{}).second;
        if (!state->out_->Available(vertex)) {
            continue;
        }

        for (const auto edge : state->out_->Edges(vertex)) {
            const auto h0    = state->out_->GetHalfedge(edge, 0);
            const auto a     = state->out_->Source(h0);
            const auto b     = state->out_->Target(h0);
            const auto other = a == vertex ? b : a;
            if (vertexIds.contains(other.Index())) {
                neighbors.push_back(other);
                continue;
            }
            const auto segment = state->segment_data_.find(other.Index());
            if (segment == state->segment_data_.end()) {
                continue;
            }
            const auto endA = segment->second.end_a_;
            const auto endB = segment->second.end_b_;
            Vertex     next;
            if (vertex == endA && vertexIds.contains(endB.Index())) {
                next = endB;
            } else if (vertex == endB && vertexIds.contains(endA.Index())) {
                next = endA;
            }
            if (next.IsValid()) {
                neighbors.push_back(next);
            }
        }
    }

    for (auto& [vertexId, neighbors] : adjacency) {
        (void)vertexId;
        std::sort(neighbors.begin(), neighbors.end(), [](Vertex lhs, Vertex rhs) {
            return lhs.Index() < rhs.Index();
        });
        neighbors.erase(std::unique(neighbors.begin(), neighbors.end()), neighbors.end());
        if (neighbors.size() != 2) {
            return {};
        }
    }

    std::vector<Vertex> ordered;
    ordered.reserve(vertexIds.size());
    std::unordered_set<IndexType> visited;
    visited.reserve(vertexIds.size());
    auto   current = vertices.front();
    Vertex previous;
    while (current.IsValid() && !visited.contains(current.Index())) {
        ordered.push_back(current);
        visited.insert(current.Index());
        Vertex     next;
        const auto found =
            std::find_if(adjacency.begin(), adjacency.end(), [current](const auto& item) {
                return item.first == current.Index();
            });
        if (found == adjacency.end()) {
            break;
        }

        for (const auto candidate : found->second) {
            if (candidate != previous) {
                next = candidate;
                break;
            }
        }
        previous = current;
        current  = next;
    }

    return current == ordered.front() && ordered.size() == vertexIds.size() ? ordered
                                                                            : std::vector<Vertex>{};
}

/**
 * @brief Calculates the virtual normal from directions.
 * @param state State shared by the current operation.
 * @param vertices Vertex data in traversal order.
 * @return Calculate virtual normal from directions.
 */
glm::vec3 CalculateVirtualNormalFromDirections(
    const BuildState*       state,
    std::span<const Vertex> vertices) {
    if (vertices.size() < 3) {
        return {0, 1, 0};
    }
    const auto a = state->move_data_.find(vertices[0].Index());
    const auto b = state->move_data_.find(vertices[1].Index());
    const auto c = state->move_data_.find(vertices[2].Index());
    if (a == state->move_data_.end() || b == state->move_data_.end() ||
        c == state->move_data_.end()) {
        return {0, 1, 0};
    }
    auto normal = glm::cross(
        b->second.direction_ - a->second.direction_, c->second.direction_ - a->second.direction_);
    return NormalizeOrZero(&normal);
}

/**
 * @brief Inserts the segment chains per edge.
 * @param state State shared by the current operation.
 * @param vertices Vertex data in traversal order.
 * @return Insert segment chains per edge.
 */
std::vector<std::vector<Vertex>> InsertSegmentChainsPerEdge(
    const BuildState*       state,
    std::span<const Vertex> vertices) {
    std::vector<std::vector<Vertex>> chains;
    for (size_t i = 0; i < vertices.size(); ++i) {
        const auto          v1 = vertices[i];
        const auto          v2 = vertices[(i + 1) % vertices.size()];
        std::vector<Vertex> chain{v1};
        const auto          found = state->segment_edge_map_.find(MakePair(v1, v2));
        if (found != state->segment_edge_map_.end()) {
            const auto& sourceChain = found->second;
            if (v1 == sourceChain.front() && v2 == sourceChain.back()) {
                for (size_t j = 1; j + 1 < sourceChain.size(); ++j) {
                    chain.push_back(sourceChain[j]);
                }
            } else if (v2 == sourceChain.front() && v1 == sourceChain.back()) {
                for (size_t j = sourceChain.size() - 1; j-- > 1;) {
                    chain.push_back(sourceChain[j]);
                }
            }
        }
        chain.push_back(v2);
        chains.push_back(std::move(chain));
    }

    return chains;
}

/**
 * @brief Applies the triangulate edges corner operation to the current selection.
 * @param state State shared by the current operation.
 * @param edgeChains Edge chains.
 * @return True if the requested operation succeeds.
 */
bool TriangulateEdgesCorner(BuildState* state, const std::vector<std::vector<Vertex>>& edgeChains) {
    std::vector<Vertex> loop;
    for (const auto& chain : edgeChains) {
        for (size_t i = 0; i + 1 < chain.size(); ++i) {
            loop.push_back(chain[i]);
        }
    }
    if (loop.size() < 3) {
        return false;
    }

    size_t originIndex = 0;
    for (size_t i = 0; i < edgeChains.size(); ++i) {
        const auto& current = edgeChains[i];
        const auto& next    = edgeChains[(i + 1) % edgeChains.size()];
        if (current.size() == 2 && next.size() == 2) {
            const auto origin = current[1];
            auto       found  = std::find(loop.begin(), loop.end(), origin);
            if (found != loop.end()) {
                originIndex = static_cast<size_t>(std::distance(loop.begin(), found));
            }
            break;
        }
    }

    std::vector<Vertex> rotated;
    rotated.insert(
        rotated.end(), loop.begin() + static_cast<std::ptrdiff_t>(originIndex), loop.end());
    rotated.insert(
        rotated.end(), loop.begin(), loop.begin() + static_cast<std::ptrdiff_t>(originIndex));
    const auto origin = rotated.front();
    for (size_t i = 1; i + 1 < rotated.size(); ++i) {
        const auto face =
            Detail::AttachPatchFace(state->out_, {origin, rotated[i], rotated[i + 1]});
        if (!face.IsValid()) {
            return false;
        }
        state->patch_faces_.push_back(face);
    }

    return true;
}

/**
 * @brief Restores the deleted unselected vertices.
 * @param state State shared by the current operation.
 */
void RestoreDeletedUnselectedVertices(BuildState* state) {
    for (auto& [sourceVertexId, outputVertex] : state->original_vertices_) {
        const Vertex sourceVertex(sourceVertexId);
        if (state->out_->Available(outputVertex)) {
            continue;
        }
        const auto replacement = state->out_->AddVertex(state->source_->GetPosition(sourceVertex));
        state->out_->CopyVertexCustomProperties(sourceVertex, replacement);
        SetVertexOrigin(state, replacement, sourceVertex);
        outputVertex = replacement;
        for (auto& [faceId, loop] : state->output_face_loops_) {
            (void)faceId;
            std::replace(loop.begin(), loop.end(), sourceVertex, replacement);
        }
    }
}

/**
 * @brief Adds the source and bridge faces.
 * @param state State shared by the current operation.
 * @return True on success, false if the input or operation is invalid.
 */
bool AddSourceAndBridgeFaces(BuildState* state) {
    for (const auto faceId : state->affected_face_ids_) {
        const auto found = state->output_face_loops_.find(faceId);
        if (found != state->output_face_loops_.end() && !found->second.empty()) {
            const auto& loop = found->second;
            const auto  face = Detail::AttachPatchFace(state->out_, loop);
            if (!face.IsValid()) {
                return false;
            }
            state->out_->CopyFaceCustomProperties(Face(faceId), face);
            state->patch_faces_.push_back(face);
            state->rebuilt_source_faces_.emplace_back(Face(faceId), face);
        }
    }

    for (const auto& loop : state->bridge_faces_) {
        const auto face = Detail::AttachPatchFace(state->out_, loop);
        if (!face.IsValid()) {
            return false;
        }
        state->patch_faces_.push_back(face);
    }

    return true;
}

/**
 * @brief Applies the propagate generated edge properties operation to the current selection.
 * @param state State shared by the current operation.
 */
void PropagateGeneratedEdgeProperties(BuildState* state) {
    const auto                    sourceEdgeCount = state->source_->EdgesSize();
    std::unordered_set<IndexType> edgeIds;
    edgeIds.reserve(state->patch_faces_.size() * 4);
    for (const auto face : state->patch_faces_) {
        for (const auto halfedge : state->out_->Halfedges(face)) {
            const auto edge = state->out_->GetEdge(halfedge);
            if (edge.Index() < sourceEdgeCount || !edgeIds.insert(edge.Index()).second) {
                continue;
            }

            for (size_t side = 0; side < 2; ++side) {
                const auto outputHalfedge = state->out_->GetHalfedge(edge, side);
                const auto sourceVertex = VertexOrigin(state, state->out_->Source(outputHalfedge));
                const auto targetVertex = VertexOrigin(state, state->out_->Target(outputHalfedge));
                if (!sourceVertex.IsValid() || !targetVertex.IsValid() ||
                    sourceVertex == targetVertex) {
                    continue;
                }
                const auto sourceHalfedge =
                    state->source_->FindHalfedge(sourceVertex, targetVertex);
                if (!sourceHalfedge.IsValid() || !state->source_->Available(sourceHalfedge)) {
                    continue;
                }
                if (side == 0) {
                    state->out_->CopyEdgeCustomProperties(
                        state->source_->GetEdge(sourceHalfedge), edge);
                }
                state->out_->CopyHalfedgeCustomProperties(sourceHalfedge, outputHalfedge);
            }
        }
    }
}

/**
 * @brief Applies the fill bevel corner faces operation to the current selection.
 * @param state State shared by the current operation.
 * @return True if the requested operation succeeds.
 */
bool FillBevelCornerFaces(BuildState* state) {
    for (auto& [sourceVertexId, result] : state->bevel_results_) {
        if (result.new_vertices_.size() < 3) {
            continue;
        }

        auto ordered = BuildOrderedVertexLoop(state, result.new_vertices_);
        if (ordered.size() < 3) {
            continue;
        }

        auto referenceNormal = VertexNormal(state, Vertex(sourceVertexId));
        auto virtualNormal   = CalculateVirtualNormalFromDirections(state, ordered);
        if (glm::dot(virtualNormal, referenceNormal) < 0.0f) {
            std::reverse(ordered.begin(), ordered.end());
        }

        const auto targetPosition = state->source_->GetPosition(Vertex(sourceVertexId));
        if (ordered.size() == 3 && result.valence_ == 1) {
            if (!TriangulateEdgesCorner(state, InsertSegmentChainsPerEdge(state, ordered))) {
                return false;
            }
            continue;
        }

        const auto inserted = InsertSegmentsIntoLoop(state, ordered);
        if (result.valence_ == 1) {
            const auto face = Detail::AttachPatchFace(state->out_, inserted.new_loop_);
            if (!face.IsValid()) {
                return false;
            }
            state->patch_faces_.push_back(face);
            continue;
        }

        std::vector<Face> newFaces;
        auto              layers = CreateInsetSubdivideVertices(
            state->out_, inserted.new_order_, state->segments_count_, &targetPosition, &newFaces);
        if (layers.empty()) {
            return false;
        }
        state->patch_faces_.insert(state->patch_faces_.end(), newFaces.begin(), newFaces.end());
        state->corner_inset_patches_.push_back(CornerInsetPatch{std::move(layers), targetPosition});
    }

    return true;
}

/**
 * @brief Applies the solve bevel scales operation to the current selection.
 * @param state State shared by the current operation.
 */
void SolveBevelScales(BuildState* state) {
    /*
     * Miter limit.
     */
    constexpr float kMiterLimit = 5.0f;

    /*
     * Epsilon.
     */
    constexpr float kEpsilon = 1e-6f;

    for (auto& [vertexId, data] : state->move_data_) {
        (void)vertexId;
        data.efficiencies_.clear();
        data.efficiencies_.reserve(data.constraint_edge_order_.size());
        for (size_t i = 0;
             i < data.constraint_edge_order_.size() && i < data.edge_directions_.size();
             ++i) {
            const auto  edge     = data.constraint_edge_order_[i];
            const auto  cross    = glm::cross(data.direction_, data.edge_directions_[i]);
            const float sinTheta = glm::length(cross);
            data.efficiencies_.emplace_back(
                edge.Index(),
                std::abs(sinTheta) < kEpsilon ? 1.0f : std::max(sinTheta, 1.0f / kMiterLimit));
        }

        float sum = 0.0f;
        for (const auto& [edgeId, efficiency] : data.efficiencies_) {
            (void)edgeId;
            sum += 1.0f / efficiency;
        }
        if (!data.efficiencies_.empty()) {
            data.scale_factor_ = sum / static_cast<float>(data.efficiencies_.size());
        }
    }

    std::vector<float> nextScales;
    nextScales.reserve(state->move_data_.size());
    for (size_t iteration = 0; iteration < 1000; ++iteration) {
        nextScales.clear();
        for (const auto& [vertexId, data] : state->move_data_) {
            (void)vertexId;
            float accumulated = data.scale_factor_;
            float weightSum   = 1.0f;
            for (const auto neighbor : data.neighbor_vertices_) {
                const auto neighborData = state->move_data_.find(neighbor.Index());
                if (neighborData == state->move_data_.end()) {
                    continue;
                }

                for (const auto& [edgeId, efficiency] : data.efficiencies_) {
                    const auto* otherEfficiency =
                        FindEfficiency(neighborData->second.efficiencies_, edgeId);
                    if (nullptr == otherEfficiency) {
                        continue;
                    }
                    accumulated +=
                        neighborData->second.scale_factor_ * (*otherEfficiency / efficiency);
                    weightSum += 1.0f;
                }
            }
            nextScales.push_back(accumulated / weightSum);
        }

        float  maxDelta = 0.0f;
        size_t index    = 0;
        for (auto& [vertexId, data] : state->move_data_) {
            (void)vertexId;
            const auto next    = std::min(nextScales[index++], kMiterLimit);
            maxDelta           = std::max(maxDelta, std::abs(next - data.scale_factor_));
            data.scale_factor_ = next;
        }
        if (maxDelta == 0.0f) {
            break;
        }
    }
}

/** @brief A rim sample moves linearly from its source corner to the proposed bevel. */
struct RimMotion {
    Vertex source_;
    glm::dvec3 start_;
    glm::dvec3 delta_;
};

/**
 * @brief First contact of a moving notch with a nonincident moving segment.
 * The signed projected area of the three samples is quadratic in the fraction
 * of the requested width. Test both roots and reject contacts outside the
 * finite segment or at different elevations on a nonplanar polygon.
 */
double NotchContact(const RimMotion& p, const RimMotion& a, const RimMotion& b,
                    glm::dvec3 normal, double limit) {
    if (p.source_ == a.source_ || p.source_ == b.source_) {
        return limit;
    }
    const auto u = b.start_ - a.start_, du = b.delta_ - a.delta_;
    const auto v = p.start_ - a.start_, dv = p.delta_ - a.delta_;
    const double c0 = glm::dot(normal, glm::cross(u, v));
    const double c1 = glm::dot(normal, glm::cross(du, v) + glm::cross(u, dv));
    const double c2 = glm::dot(normal, glm::cross(du, dv));
    const double disc = c1 * c1 - 4 * c0 * c2;
    if (disc < 0) {
        return limit;
    }
    const auto check = [&](double t) {
        if (!(t > 0 && t < limit)) {
            return;
        }
        const auto edge = u + du * t, point = v + dv * t;
        const double span = glm::dot(edge, edge);
        const double dot = glm::dot(edge, point);
        if (span > 0 && dot >= 0 && dot <= span &&
            glm::length(point - edge * (dot / span)) <= kGeometryRelativeEpsilon * std::sqrt(span)) {
            limit = t;
        }
    };
    const double q = -.5 * (c1 + std::copysign(std::sqrt(disc), c1));
    if (c2 != 0) {
        check(q / c2);
    }
    if (q != 0) {
        check(c0 / q);
    }
    return limit;
}

/** @brief Limit inward corners of a concave polygon before they cut through its opposite rim. */
float LimitSweptRims(const BuildState& state, float width) {
    const double clearance = std::sqrt(kGeometryRelativeEpsilon);
    double hit = 1. / (1. - clearance);
    // On intersecting loops a middle profile sample can run past the next
    // corner while both outer rails are still valid. Test longitudinal spans
    // of the generated strip as well as the original polygon edges.
    for (const auto& quad : state.bridge_faces_) {
        if (quad.size() != 4) {
            continue;
        }
        const auto a = VertexOrigin(&state, quad[0]);
        const auto b = VertexOrigin(&state, quad[1]);
        if (!a.IsValid() || !b.IsValid() || a == b ||
            a != VertexOrigin(&state, quad[3]) || b != VertexOrigin(&state, quad[2])) {
            continue;
        }
        const glm::dvec3 initial = WorldPoint(&state, b) - WorldPoint(&state, a);
        const double span = glm::dot(initial, initial);
        for (size_t i : {0u, 3u}) {
            const auto& left = state.out_->GetPosition(quad[i]);
            const auto& right = state.out_->GetPosition(quad[i == 0 ? 1 : 2]);
            const glm::dvec3 delta = glm::mat3(state.world_) * (ToVec3(&right) - ToVec3(&left));
            const double closing = span - glm::dot(initial, delta);
            if (closing > 0) {
                hit = std::min(hit, span / closing);
            }
        }
    }
    std::vector<RimMotion> ring;
    std::unordered_set<IndexType> reflex;
    for (const auto& [source, face] : state.rebuilt_source_faces_) {
        const auto& loop = state.source_face_loops_.at(source.Index());
        if (loop.size() < 4) {
            continue;
        }
        const glm::dvec3 normal = WorldFaceNormal(&state, source);
        reflex.clear();
        for (size_t i = 0; i < loop.size(); ++i) {
            const auto prev = WorldPoint(&state, loop[(i + loop.size() - 1) % loop.size()]);
            const auto here = WorldPoint(&state, loop[i]);
            const auto next = WorldPoint(&state, loop[(i + 1) % loop.size()]);
            const glm::dvec3 turn = glm::cross(here - prev, next - here);
            if (glm::dot(normal, turn) < 0) {
                reflex.insert(loop[i].Index());
            }
        }
        if (reflex.empty()) {
            continue;
        }
        ring.clear();
        for (auto vertex : state.out_->Vertices(face)) {
            const auto origin = VertexOrigin(&state, vertex);
            if (!origin.IsValid()) {
                ring.clear();
                break;
            }
            const glm::dvec3 start = WorldPoint(&state, origin);
            const glm::dvec3 end = TransformPoint(state.world_, ToVec3(&state.out_->GetPosition(vertex)));
            ring.push_back({origin, start, end - start});
        }
        for (const auto& point : ring) {
            if (reflex.contains(point.source_.Index())) {
                for (size_t i = 0; i < ring.size(); ++i) {
                    hit = NotchContact(point, ring[i], ring[(i + 1) % ring.size()], normal, hit);
                }
            }
        }
    }
    return width * float(hit * (1. - clearance));
}

/**
 * @brief Applies the limit miter width operation to the current selection.
 * @param state State shared by the current operation.
 * @param requestedWidth Requested width.
 * @return Limit miter width.
 */
float LimitMiterWidth(const BuildState* state, float requestedWidth) {
    const float relativeClearance = std::sqrt(kGeometryRelativeEpsilon);
    float       limitedWidth      = requestedWidth;

    for (const auto& [source_face, output_face] : state->rebuilt_source_faces_) {
        (void)source_face;
        for (const auto halfedge : state->out_->Halfedges(output_face)) {
            const auto outputA = state->out_->Source(halfedge);
            const auto outputB = state->out_->Target(halfedge);
            const auto sourceA = VertexOrigin(state, outputA);
            const auto sourceB = VertexOrigin(state, outputB);
            if (!sourceA.IsValid() || !sourceB.IsValid() || sourceA == sourceB) {
                continue;
            }
            const auto sourceEdge = FindSourceEdge(state, sourceA, sourceB);
            if (!sourceEdge.IsValid()) {
                continue;
            }

            const auto  sourceDelta  = WorldPoint(state, sourceB) - WorldPoint(state, sourceA);
            const float sourceLength = glm::length(sourceDelta);
            if (!std::isfinite(sourceLength) || sourceLength <= 0.0f) {
                return 0.0f;
            }

            glm::vec3 velocityA{0, 0, 0};
            glm::vec3 velocityB{0, 0, 0};
            if (const auto move = state->move_data_.find(outputA.Index());
                move != state->move_data_.end()) {
                velocityA = move->second.direction_ * move->second.scale_factor_;
            }
            if (const auto move = state->move_data_.find(outputB.Index());
                move != state->move_data_.end()) {
                velocityB = move->second.direction_ * move->second.scale_factor_;
            }
            if (!IsFinite(velocityA) || !IsFinite(velocityB)) {
                return 0.0f;
            }

            const auto  relativeVelocity = velocityB - velocityA;
            // A rail loses its orientation once its signed span reaches zero.
            // The endpoints can pass one another without meeting in 3D when
            // the two neighboring miters also slide sideways.
            const float closing = -glm::dot(sourceDelta / sourceLength, relativeVelocity);
            if (closing > 0.f) {
                const float safe = (sourceLength / closing) * (1.f - relativeClearance);
                limitedWidth = std::min(limitedWidth, safe);
            }
        }
    }

    return limitedWidth;
}

/**
 * @brief Converts the chosen width convention to per-rail travel before collision limiting.
 * @param state Captured source faces and incident edges in world space.
 * @param mode Measurement associated with a unit user amount.
 * @return False if the local dihedral does not define a finite offset.
 */
bool RailTravel(BuildState& state, BevelMeasure mode) {
    if (mode == BevelMeasure::OFFSET) {
        return true;
    }
    for (auto& entry : state.move_data_) {
        auto& data = entry.second;
        if (mode == BevelMeasure::ABSOLUTE) {
            data.scale_factor_ = 1;
            continue;
        }
        if (mode == BevelMeasure::PERCENT) {
            /*
             * Follow the incident edge that most closely agrees with the
             * outgoing rail direction. Each end has its own reference length.
             */
            float      best = -2, length = 0;
            const auto origin = data.original_vertex_;
            for (auto edge : state.vertex_edges_.at(origin.Index())) {
                const auto& record    = state.edges_.at(edge.Index());
                const auto  other     = record.v1_ == origin ? record.v2_ : record.v1_;
                const auto  direction = WorldPoint(&state, other) - data.base_position_;
                const float size      = glm::length(direction);
                if (size > 0 && glm::dot(direction / size, data.direction_) > best) {
                    best   = glm::dot(direction / size, data.direction_);
                    length = size;
                }
            }
            if (!(length > 0)) {
                return false;
            }
            data.scale_factor_ = length * .01f;
            continue;
        }

        /*
         * Adjacent outward normals subtend the supplement of the
         * interior wedge. Solve the right triangle on its bisector.
         */
        float sum = 0;
        for (auto edge : data.constraint_edge_order_) {
            const auto& faces = state.edges_.at(edge.Index()).faces_;
            if (faces.size() != 2) {
                return false;
            }
            const auto a = WorldFaceNormal(&state, faces[0]), b = WorldFaceNormal(&state, faces[1]);
            const auto divisor =
                mode == BevelMeasure::WIDTH ? glm::length(a + b) : .5f * glm::length(a - b);
            if (!(divisor > 1e-7f)) {
                return false;
            }
            sum += 1 / divisor;
        }
        if (!data.constraint_edge_order_.empty()) {
            data.scale_factor_ *= sum / data.constraint_edge_order_.size();
        }
    }
    return true;
}

/**
 * @brief Assigns strip face materials and marks rails on the retained source polygons.
 * @param state Generated patch with face provenance.
 * @param style Optional seam, sharp and face material settings.
 * @return False if a named property already has an incompatible type.
 */
bool StylePatch(BuildState& state, const BevelOptions& style) {
    auto& mesh = *state.out_;
    if (style.material_) {
        auto material = mesh.EnsureFaceProperty<unsigned>("f:material", 0u);
        if (!material) {
            return false;
        }
        for (size_t i = state.rebuilt_source_faces_.size(); i < state.patch_faces_.size(); ++i) {
            material.Set(state.patch_faces_[i], *style.material_);
        }
    }
    if (!style.mark_seam_ && !style.mark_sharp_) {
        return true;
    }
    const auto mark = [&](const char* name) {
        auto property = mesh.EnsureEdgeProperty<bool>(name, false);
        if (!property) {
            return false;
        }
        std::vector<bool> strip(mesh.FacesSize());
        for (size_t i = state.rebuilt_source_faces_.size(); i < state.patch_faces_.size(); ++i) {
            strip[state.patch_faces_[i].Index()] = true;
        }
        for (auto [oldFace, face] : state.rebuilt_source_faces_) {
            for (auto h : mesh.Halfedges(face)) {
                const auto opposite = mesh.GetFace(mesh.OppositeHalfedge(h));
                if (opposite.IsValid() && strip[opposite.Index()] &&
                    VertexOrigin(&state, mesh.Source(h)) != VertexOrigin(&state, mesh.Target(h))) {
                    property.Set(mesh.GetEdge(h), true);
                }
            }
        }
        return true;
    };
    return (!style.mark_seam_ || mark("e:seam")) && (!style.mark_sharp_ || mark("e:feature"));
}

/**
 * @brief Continue the quadratic strip across a three-way junction.
 * For a unit direction d in a coordinate plane, the quadratic strip satisfies
 * (x-y)^2 + 2(x+y) = 3. Its positive radial root depends only on p = dx*dy.
 * Extending p symmetrically keeps every boundary exact and the transverse
 * derivative zero at the seams with the extruded strips.
 */
glm::vec3 QuadraticOctant(glm::vec3 d) {
    const float p = glm::length(glm::vec3(d.x * d.y, d.y * d.z, d.z * d.x));
    return d * (3.f / (std::sqrt(1.f + 2.f * p) + 2.f * std::sqrt(1.f - p)));
}

using Sector = std::vector<std::vector<glm::vec3>>;

/**
 * @brief Relax one sector on the unit sphere and rotate it for the other two.
 * Row k spans the two adjacent cube faces between their symmetry seams.
 * Fixed rim samples preserve the Layer3D strip and all shared vertex ids.
 */
Sector JunctionSector(size_t n) {
    const auto slope = [n](size_t k) {
        const float t = float(k) / n;
        return t * (2 - t) / (1 - t * t);
    };
    Sector rows(n / 2 + 1);
    for (size_t k = 0; k < rows.size(); ++k) {
        for (size_t u = k; u <= n - k; ++u) {
            const auto d = 2 * u <= n ? glm::vec3(1, slope(u), slope(k))
                                      : glm::vec3(slope(n - u), 1, slope(k));
            rows[k].push_back(glm::normalize(d));
        }
    }
    auto next = rows;
    for (size_t pass = 0; pass < std::min<size_t>(32, 2 * n); ++pass) {
        for (size_t k = 1; 2 * k < n; ++k) {
            const auto& row = rows[k];
            auto& out = next[k];
            const size_t span = n - 2 * k;
            // Two of the four neighbors at the seam mirror across y=z.
            const auto pair = rows[k - 1][1] + row[1];
            out[0] = glm::normalize(pair + glm::vec3(pair.x, pair.z, pair.y));
            out[span] = {out[0].y, out[0].x, out[0].z};
            for (size_t j = 1; j < span; ++j) {
                out[j] = glm::normalize(row[j - 1] + row[j + 1] +
                                        rows[k - 1][j + 1] + rows[k + 1][j - 1]);
            }
        }
        rows.swap(next);
    }
    for (auto& row : rows) {
        for (auto& d : row) {
            d = QuadraticOctant(d);
        }
    }
    return rows;
}

/** @brief Only replace the interior of a verified orthogonal three-rail junction. */
bool BlendJunction(BuildState& state, const CornerInsetPatch& patch, Sector& sector) {
    const auto& rim = patch.layers_.front();
    const size_t n = state.segments_count_;
    if (rim.size() != 6 || n < 2) {
        return false;
    }
    const auto position = [&](Vertex v) {
        return TransformPoint(state.world_, ToVec3(&state.out_->GetPosition(v)));
    };
    const auto tip = TransformPoint(state.world_, ToVec3(&patch.target_position_));
    std::array<glm::vec3, 3> axes;
    for (size_t i = 0; i < 3; ++i) {
        const auto* v = std::get_if<Vertex>(&rim[2 * i]);
        if (!v) {
            return false;
        }
        const auto it = state.move_data_.find(v->Index());
        if (it == state.move_data_.end() || it->second.valence_ != 3) {
            return false;
        }
        axes[i] = position(*v) - tip;
    }
    const auto offset = (axes[0] + axes[1] + axes[2]) * .5f;
    const auto center = tip + offset;
    for (auto& axis : axes) {
        axis -= offset;
    }
    const float radius = glm::length(axes[0]);
    if (!(radius > 0)) {
        return false;
    }
    for (size_t i = 0; i < 3; ++i) {
        const auto& a = axes[i];
        const auto& b = axes[(i + 1) % 3];
        const auto* chain = std::get_if<std::vector<Vertex>>(&rim[2 * i + 1]);
        if (!chain || chain->size() != n - 1 ||
            std::abs(glm::length(a) - radius) > radius * 1e-4f ||
            std::abs(glm::dot(a, b)) > radius * radius * 1e-4f) {
            return false;
        }
        for (size_t j = 1; j < n; ++j) {
            const float t = float(j) / n;
            const auto expected = center + a * (1 - t * t) + b * (t * (2 - t));
            if (glm::distance(position((*chain)[j - 1]), expected) > radius * 2e-4f) {
                return false;
            }
        }
    }
    if (sector.empty()) {
        sector = JunctionSector(n);
    }
    for (size_t k = 1; k < sector.size(); ++k) {
        const auto& ring = patch.layers_[k];
        const size_t span = n - 2 * k;
        for (size_t i = 0; i < (span ? 3 : 1); ++i) {
            const size_t index = span > 1 ? 2 * i : i;
            for (size_t j = 0; j < std::max<size_t>(1, span); ++j) {
                const auto v = j ? std::get<std::vector<Vertex>>(ring[index + 1])[j - 1]
                                 : std::get<Vertex>(ring[index]);
                const auto w = sector[k][j];
                const auto p = center + axes[i] * w.x + axes[(i + 1) % 3] * w.y +
                               axes[(i + 2) % 3] * w.z;
                const auto local = TransformPoint(state.inverse_world_, p);
                state.out_->SetPosition(v, ToPoint(&local));
            }
        }
    }
    return true;
}

/**
 * @brief Applies the width.
 * @param state State shared by the current operation.
 * @param width Width in model units.
 * @param samples Shared rail weights. Empty requests the original quadratic.
 * @param blend Fit compatible quadratic junctions to the shared octant.
 */
void ApplyWidth(BuildState* state, float width, std::span<const glm::vec2> samples, bool blend) {
    for (auto& [vertexId, data] : state->move_data_) {
        (void)vertexId;
        const auto worldPosition =
            data.base_position_ + data.direction_ * (width * data.scale_factor_);
        const auto local = TransformPoint(state->inverse_world_, worldPosition);
        state->out_->SetPosition(data.vertex_, ToPoint(&local));
    }

    for (const auto& [segment_id, data] : state->segment_data_) {
        (void)segment_id;
        if (!state->out_->Available(data.end_a_) || !state->out_->Available(data.end_b_)) {
            continue;
        }
        const auto startWorld =
            TransformPoint(state->world_, ToVec3(&state->out_->GetPosition(data.end_a_)));
        const auto endWorld =
            TransformPoint(state->world_, ToVec3(&state->out_->GetPosition(data.end_b_)));
        const auto midWorld = (startWorld + endWorld) * 0.5f;

        const auto move = state->move_data_.find(data.end_a_.Index());
        if (move == state->move_data_.end()) {
            continue;
        }
        auto        controlPoint = move->second.base_position_;
        const float projected =
            glm::dot(midWorld - move->second.base_position_, data.edge_direction_);
        if (move->second.valence_ > 2) {
            controlPoint += data.edge_direction_ * projected;
        }

        const float t =
            static_cast<float>(data.segment_index_) / static_cast<float>(state->segments_count_);
        glm::vec3 worldPosition;
        if (samples.empty()) {
            worldPosition = QuadraticBezier(startWorld, controlPoint, endWorld, t);
        } else {
            const auto weight = samples[data.segment_index_];
            worldPosition     = controlPoint + (startWorld - controlPoint) * (1 - weight.x) +
                            (endWorld - controlPoint) * (1 - weight.y);
        }
        const auto local = TransformPoint(state->inverse_world_, worldPosition);
        state->out_->SetPosition(data.vertex_, ToPoint(&local));
    }

    Sector sector;
    for (auto& patch : state->corner_inset_patches_) {
        if (blend && samples.empty() && BlendJunction(*state, patch, sector)) {
            continue;
        }
        UpdateInsetSubdivideVertices(
            state->out_,
            &patch.layers_,
            state->segments_count_,
            &patch.target_position_,
            &state->world_);
    }
}

/**
 * @brief Applies the process edge group operation to the current selection.
 * @param state State shared by the current operation.
 * @param edgeGroup Edge group.
 */
void ProcessEdgeGroup(BuildState* state, std::span<const Edge> edgeGroup) {
    auto                                   vertexGraph = BuildSelectedVertexGraph(state, edgeGroup);
    std::map<IndexType, BevelVertexResult> groupResults;

    for (const auto& [vertexId, info] : vertexGraph) {
        std::optional<BevelVertexResult> result;
        if (info.selected_edges_.size() == 1) {
            result = BevelEndVertex(state, info);
        } else if (info.selected_edges_.size() == 2) {
            result = BevelCornerVertex(state, info);
        } else {
            result = BevelJunctionVertex(state, info);
        }
        if (result) {
            groupResults.emplace(vertexId, std::move(*result));
        }
    }

    ApplyBevelFaceSubstitutions(state, groupResults);
    CreateBridgeFaces(state, edgeGroup, groupResults);
    state->bevel_results_.merge(groupResults);
}

}

/**
 * @brief Builds the patch builder from the current inputs.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedEdges Edges selected for the edit.
 * @param width Width in model units.
 * @param segmentsCount Number of segments along the generated profile.
 * @param clampOverlap Flag controlling clamp overlap.
 * @param objectWorld Object world.
 * @param style Optional shared profile and layer settings.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Mesh> PatchBuilder::Build(
    const Mesh*           mesh,
    std::span<const Edge> selectedEdges,
    float                 width,
    size_t                segmentsCount,
    bool                  clampOverlap,
    const glm::mat4*      objectWorld,
    const BevelOptions*   style) {
    if (nullptr == mesh || nullptr == objectWorld || width <= 0.0f || !std::isfinite(width) ||
        segmentsCount < 1 || segmentsCount > 128 || selectedEdges.empty()) {
        return nullptr;
    }
    if (!IsFinite(*objectWorld)) {
        return nullptr;
    }

    /*
     * Transform epsilon.
     */
    constexpr float kTransformEpsilon = 1e-8f;
    const float     determinant       = glm::determinant(*objectWorld);
    if (std::abs((*objectWorld)[0][3]) > kTransformEpsilon ||
        std::abs((*objectWorld)[1][3]) > kTransformEpsilon ||
        std::abs((*objectWorld)[2][3]) > kTransformEpsilon ||
        std::abs((*objectWorld)[3][3] - 1.0f) > kTransformEpsilon || !std::isfinite(determinant) ||
        std::abs(determinant) <= kTransformEpsilon) {
        return nullptr;
    }
    const auto inverseWorld = glm::inverse(*objectWorld);
    if (!IsFinite(inverseWorld)) {
        return nullptr;
    }

    std::vector<glm::vec2> samples;
    if (style && (!Detail::SampleProfile(*style, segmentsCount, samples) ||
                  (style->measure_ == BevelMeasure::PERCENT && width >= 100))) {
        return nullptr;
    }
    auto validEdges = FilterValidEdges(mesh, selectedEdges);
    if (validEdges.empty()) {
        return nullptr;
    }

    const Surface::Detail::ScopedRecycler scope;
    auto                                  out = mesh->MakeSnapshot();
    BuildState                            state;
    state.source_         = mesh;
    state.out_            = out.get();
    state.world_          = *objectWorld;
    state.inverse_world_  = inverseWorld;
    state.segments_count_ = segmentsCount;
    ReserveState(&state, validEdges.size());
    for (const auto edge : validEdges) {
        const auto halfedge = mesh->GetHalfedge(edge, 0);
        MarkSelectedVertex(&state, mesh->Source(halfedge).Index());
        MarkSelectedVertex(&state, mesh->Target(halfedge).Index());
    }
    CaptureTopology(&state);

    if (validEdges.size() == 1) {
        ProcessEdgeGroup(&state, validEdges);
    } else {
        for (const auto& component : GroupConnectedSelectedEdges(&state, validEdges)) {
            ProcessEdgeGroup(&state, component);
        }
    }

    InsertFaceSegments(&state);

    /*
     * Faces are replaced as a single patch. Intermediate gaps in a vertex fan
     * disappear during reconstruction. Source handles still index the
     * captured loops and properties, so retire these slots until the
     * whole patch has been rebuilt.
     */
    {
        const Surface::Detail::ScopedRecycler retired;
        for (const auto faceId : state.affected_face_ids_) {
            const Face face(faceId);
            if (out->Available(face)) {
                out->EraseFace(face, nullptr);
            }
        }
    }

    RestoreDeletedUnselectedVertices(&state);
    if (!AddSourceAndBridgeFaces(&state) || !FillBevelCornerFaces(&state)) {
        return nullptr;
    }
    SolveBevelScales(&state);
    if (style && !RailTravel(state, style->measure_)) {
        return nullptr;
    }
    const float limitedWidth = clampOverlap ? LimitMiterWidth(&state, width) : width;
    if (limitedWidth <= 0.0f) {
        return nullptr;
    }
    const bool blend = style && style->smooth_junctions_;
    ApplyWidth(&state, limitedWidth, samples, blend);
    if (clampOverlap) {
        const float safe = LimitSweptRims(state, limitedWidth);
        if (!(safe > 0)) {
            return nullptr;
        }
        if (safe < limitedWidth) {
            ApplyWidth(&state, safe, samples, blend);
        }
    }
    if (!JoinedPatch(state)) {
        return nullptr;
    }
    PropagateGeneratedEdgeProperties(&state);
    if (style && !StylePatch(state, *style)) {
        return nullptr;
    }
    if (!RefreshEditNormals(*out)) {
        return nullptr;
    }

    return out;
}

}
