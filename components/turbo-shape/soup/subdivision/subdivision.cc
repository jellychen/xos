/**
 * @file subdivision.cc
 * @brief Subdivision for polygon soup.
 */

#include "subdivision.h"

#include "subdivision-input.h"
#include "subdivision/subdivision.h"
#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Computes the perform result for polygon soup.
 * @param soup Polygon soup borrowed for the operation.
 * @param result Destination for the result.
 * @param level Refinement or hierarchy level.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupSubdivision::Perform(Soup* soup, Soup* result, int level) {
    return soup &&
           Perform(
               soup, result, level, {soup->VerticesUv().View(), soup->FacesVerticesUv().View()});
}

/**
 * @brief Refines packed polygon geometry and both optional UV domains in one transaction.
 * @param soup Borrowed source.
 * @param result Destination, possibly the source.
 * @param level Positive number of refinements.
 * @param uv Explicit controls borrowed until the last stencil evaluation.
 * @return Whether the result was committed.
 */
bool SoupSubdivision::Perform(Soup* soup, Soup* result, int level, const SubdivisionUV& uv) {
    if (nullptr == soup || nullptr == result || level < 1) {
        return false;
    }

    Detail::SubdivisionInput input;
    if (!input.Build(*soup, uv, level) || !soup->IsManifoldSurface()) {
        return false;
    }

    Parallel::Subdivision       subdivisionExecutor;
    Parallel::Subdivision::Desc desc;
    desc.nverts_          = soup->VerticesCount();
    desc.nfaces_          = soup->FacesCount();
    desc.verts_           = (float*)soup->Vertices().BytesAddr();
    desc.vertes_pre_face_ = (uint32_t*)soup->FacesVerticesCount().BytesAddr();
    desc.vert_indices_    = const_cast<uint32_t*>(input.indices_.data());
    desc.use_threads_     = true;
    desc.uv_              = input.uv_;
    if (!subdivisionExecutor.CheckAndExec(desc, level)) {
        return false;
    }

    auto& verts         = subdivisionExecutor.verts_;
    auto& vertesPreFace = subdivisionExecutor.vertes_pre_face_;
    auto& vertIndices   = subdivisionExecutor.vert_indices_;

    if (verts.empty() || vertesPreFace.empty() || vertIndices.empty()) {
        return false;
    }

    Soup child;
    child.vertices_.SetBuffer(
        (void*)verts.data(), (sizeof(Parallel::PositionV3F32) * verts.size()), (false));
    verts.TransferOwnership();

    child.faces_indices_.SetBuffer(
        (void*)vertIndices.data(), (sizeof(unsigned int) * vertIndices.size()), (false));
    vertIndices.TransferOwnership();

    child.faces_vertices_count_.SetBuffer(
        (void*)vertesPreFace.data(), (sizeof(unsigned int) * vertesPreFace.size()), (false));
    vertesPreFace.TransferOwnership();

    auto&        charts      = subdivisionExecutor.uv_;
    const size_t vertexBytes = charts.vertices_.Count() * sizeof(Span::Vec2F32);
    const size_t cornerBytes = charts.corners_.Count() * sizeof(Span::Vec2F32);
    child.SetVerticesUV(charts.vertices_.TransferOwnership(), vertexBytes);
    child.SetFacesVerticesUV(charts.corners_.TransferOwnership(), cornerBytes);
    if (!child.IsManifoldSurface()) {
        return false;
    }
    *result = std::move(child);
    return true;
}

}
