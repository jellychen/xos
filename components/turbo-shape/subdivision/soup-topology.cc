/**
 * @file soup-topology.cc
 * @brief Borrows polygon connectivity while building a reusable subdivision plan.
 */

#include "subdivision-consecutiveness.h"
#include "soup/soup.h"
#include "soup/subdivision/subdivision-input.h"

namespace XOS::TS::Parallel {

/**
 * @brief Builds the topo.
 * @param soup Polygon soup borrowed for the operation.
 * @param level Refinement or hierarchy level.
 * @return True on success, false if the input or operation is invalid.
 */
bool SubdivisionConsecutiveness::BuildTopo(const Soup* soup, int level) {
    if (!soup || level < 1 || soup->Empty() || soup->VerticesCount() > UINT32_MAX ||
        soup->FacesCount() > UINT32_MAX) {
        return false;
    }
    XOS::TS::Detail::SubdivisionInput input;
    if (!input.Build(*soup, {soup->VerticesUv().View(), soup->FacesVerticesUv().View()}, level)) {
        return false;
    }
    TopoInfo info;
    info.nverts_ = static_cast<unsigned>(soup->VerticesCount());
    info.nfaces_ = static_cast<unsigned>(soup->FacesCount());
    info.vertes_pre_face_ =
        const_cast<uint32_t*>(static_cast<const uint32_t*>(soup->FacesVerticesCount().BytesAddr()));
    info.vert_indices_ = const_cast<uint32_t*>(input.indices_.data());
    info.uv_           = input.uv_;
    return BuildTopo(info, level);
}

}
