/**
 * @file build-state.h
 * @brief Build state used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_BUILD_STATE_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_BUILD_STATE_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"
#include "edge-record.h"
#include "vertex-info.h"
#include "move-data.h"
#include "segment-data.h"
#include "bevel-vertex-result.h"
#include "corner-inset-patch.h"
#include "pair-key-hash.h"
#include "small-face-list.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Build state for chamfer editing.
 */
struct BuildState {
    /**
     * @brief Pointer to the source.
     */
    const Mesh* source_ = nullptr;

    /**
     * @brief Pointer to the out.
     */
    Mesh* out_ = nullptr;

    /**
     * @brief World.
     */
    glm::mat4 world_{1.0f};

    /**
     * @brief Inverse world.
     */
    glm::mat4 inverse_world_{1.0f};

    /**
     * @brief Number of segments entries.
     */
    size_t segments_count_ = 1;

    /**
     * @brief Selected vertex ids in storage order.
     */
    std::vector<IndexType> selected_vertex_ids_;

    /**
     * @brief Selected vertices.
     */
    std::unordered_set<IndexType> selected_vertices_;

    /**
     * @brief Affected face ids in storage order.
     */
    std::vector<IndexType> affected_face_ids_;

    /**
     * @brief Affected faces.
     */
    std::unordered_set<IndexType> affected_faces_;

    /**
     * @brief Original vertices.
     */
    std::unordered_map<IndexType, Vertex> original_vertices_;

    /**
     * @brief Vertex origins.
     */
    std::unordered_map<IndexType, Vertex> vertex_origins_;

    /**
     * @brief Edges in storage order.
     */
    std::unordered_map<IndexType, EdgeRecord> edges_;

    /**
     * @brief Vertex edges in storage order.
     */
    std::unordered_map<IndexType, std::vector<Edge>> vertex_edges_;

    /**
     * @brief Vertex faces in storage order.
     */
    std::unordered_map<IndexType, std::vector<Face>> vertex_faces_;

    /**
     * @brief Face edges in storage order.
     */
    std::unordered_map<IndexType, std::vector<Edge>> face_edges_;

    /**
     * @brief Source face loops in storage order.
     */
    std::unordered_map<IndexType, std::vector<Vertex>> source_face_loops_;

    /**
     * @brief Output face loops in storage order.
     */
    std::unordered_map<IndexType, std::vector<Vertex>> output_face_loops_;

    /**
     * @brief Face substitutions.
     */
    std::unordered_map<IndexType, VertexListById> face_substitutions_;

    /**
     * @brief Split faces.
     */
    std::unordered_set<IndexType> split_faces_;

    /**
     * @brief Split face ids in storage order.
     */
    std::vector<IndexType> split_face_ids_;

    /**
     * @brief Bridge faces in storage order.
     */
    std::vector<std::vector<Vertex>> bridge_faces_;

    /**
     * @brief Patch faces in storage order.
     */
    std::vector<Face> patch_faces_;

    /**
     * @brief Rebuilt source faces in storage order.
     */
    std::vector<std::pair<Face, Face>> rebuilt_source_faces_;

    /**
     * @brief Bevel results.
     */
    std::map<IndexType, BevelVertexResult> bevel_results_;

    /**
     * @brief Move data.
     */
    std::unordered_map<IndexType, MoveData> move_data_;

    /**
     * @brief Segment data.
     */
    std::unordered_map<IndexType, SegmentData> segment_data_;

    /**
     * @brief Segment edge map in storage order.
     */
    std::unordered_map<PairKey, std::vector<Vertex>, PairKeyHash> segment_edge_map_;

    /**
     * @brief Corner inset patches in storage order.
     */
    std::vector<CornerInsetPatch> corner_inset_patches_;
};
}

#endif
