/**
 * @file op-merge-preflight.cc
 * @brief Op merge preflight for halfedge mesh.
 */

#include "op-merge-preflight.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <vector>

namespace XOS::TS::Surface::VertexOps {

namespace MergeDetail {

namespace {

/**
 * @brief Finds the root.
 * @param parents Parents.
 * @param item Item.
 * @return Computed size t.
 */
size_t FindRoot(std::vector<size_t>* parents, size_t item) {
    while ((*parents)[item] != item) {
        (*parents)[item] = (*parents)[(*parents)[item]];
        item             = (*parents)[item];
    }

    return item;
}

/**
 * @brief Applies the unite operation to the current selection.
 * @param parents Parents.
 * @param ranks Ranks.
 * @param first First element or initial index.
 * @param second Second element or index.
 */
void Unite(
    std::vector<size_t>*       parents,
    std::vector<std::uint8_t>* ranks,
    const size_t               first,
    const size_t               second) {
    auto firstRoot  = FindRoot(parents, first);
    auto secondRoot = FindRoot(parents, second);
    if (firstRoot == secondRoot) {
        return;
    }
    if ((*ranks)[firstRoot] < (*ranks)[secondRoot]) {
        std::swap(firstRoot, secondRoot);
    }
    (*parents)[secondRoot] = firstRoot;
    if ((*ranks)[firstRoot] == (*ranks)[secondRoot]) {
        ++(*ranks)[firstRoot];
    }
}

/**
 * @brief Validates the selection connectivity.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedMask Selection mask indexed by mesh element.
 * @return Validate selection connectivity.
 */
MergeFailure ValidateSelectionConnectivity(
    const Mesh*                         mesh,
    const std::span<const std::uint8_t> selectedMask) {
    std::vector<size_t>       parents(selectedMask.size());
    std::vector<std::uint8_t> ranks(selectedMask.size(), 0);
    std::iota(parents.begin(), parents.end(), size_t{0});

    for (const auto edge : mesh->Edges()) {
        const auto halfedge = mesh->GetHalfedge(edge, 0);
        const auto from     = mesh->FromVertex(halfedge);
        const auto to       = mesh->ToVertex(halfedge);
        if (!mesh->Available(from) || !mesh->Available(to) || from.Index() >= selectedMask.size() ||
            to.Index() >= selectedMask.size()) {
            return MergeFailure::INVALID_INPUT;
        }
        if (selectedMask[from.Index()] != 0 && selectedMask[to.Index()] != 0) {
            Unite(&parents, &ranks, from.Index(), to.Index());
        }
    }

    size_t selectedCount = 0;
    size_t selectedRoot  = std::numeric_limits<size_t>::max();
    for (size_t vertexId = 0; vertexId < selectedMask.size(); ++vertexId) {
        if (selectedMask[vertexId] == 0) {
            continue;
        }
        ++selectedCount;
        const auto root = FindRoot(&parents, vertexId);
        if (selectedRoot == std::numeric_limits<size_t>::max()) {
            selectedRoot = root;
        } else if (selectedRoot != root) {
            return MergeFailure::DISCONNECTED_SELECTION;
        }
    }

    return selectedCount >= 2 ? MergeFailure::NONE : MergeFailure::INVALID_INPUT;
}

}

/**
 * @brief Validates the merge preflight.
 * @param mesh Surface mesh borrowed for the operation.
 * @param selectedMask Selection mask indexed by mesh element.
 * @param mergedVertex Merged vertex.
 * @param mergedPosition Merged position.
 * @param plans Plans.
 * @return Validate merge preflight.
 */
MergeFailure ValidateMergePreflight(
    const Mesh*                         mesh,
    const std::span<const std::uint8_t> selectedMask,
    const Vertex                        mergedVertex,
    const Point*                        mergedPosition,
    const std::vector<FacePlan>*        plans) {
    if (!mesh || !mergedPosition || !plans || selectedMask.size() != mesh->VerticesSize() ||
        mergedVertex.Index() != mesh->VerticesSize()) {
        return MergeFailure::INVALID_INPUT;
    }

    const auto connectivity = ValidateSelectionConnectivity(mesh, selectedMask);
    if (connectivity != MergeFailure::NONE) {
        return connectivity;
    }

    /*
     * Geometry can be evaluated on virtual loops before a working mesh exists.
     */
    for (const auto& plan : *plans) {
        if (plan.result_vertices_.size() != plan.result_source_halfedges_.size()) {
            return MergeFailure::INVALID_FACE_LOOP;
        }
        if (plan.result_vertices_.size() < 3) {
            continue;
        }

        PolygonMetrics resultMetrics;
        if (!CalculatePolygonMetricsWithOverride(
                mesh, plan.result_vertices_, mergedVertex, mergedPosition, &resultMetrics)) {
            return MergeFailure::INVALID_FACE_LOOP;
        }
        if (!IsNonDegenerate(&resultMetrics)) {
            return MergeFailure::DEGENERATE_FACE;
        }
    }

    return MergeFailure::NONE;
}

}

}
