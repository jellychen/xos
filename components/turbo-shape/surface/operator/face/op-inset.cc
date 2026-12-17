/**
 * @file op-inset.cc
 * @brief Op inset for halfedge mesh.
 */

#include "op.h"

#include "op-haulout-context.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Applies the inset operation to the current selection.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param separately Flag controlling separately.
 * @param context Shared operation haulout context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Inset(
    const Face*                       faces,
    size_t                            count,
    bool                              separately,
    std::shared_ptr<OPHauloutContext> context) {
    return Haulout(faces, count, separately, context);
}

}
