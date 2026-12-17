/**
 * @file op-cut-performer.h
 * @brief Op cut performer for halfedge mesh.
 */

#ifndef TS_SURFACE_OPERATOR_EDGE_OP_CUT_PERFORMER_H
#define TS_SURFACE_OPERATOR_EDGE_OP_CUT_PERFORMER_H

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "base/math/matrix.h"
#include "base/math/vector.h"
#include "base/math/spatial/line-segment.h"
#include "base/math/spatial/line-segment-sequence.h"
#include "base/math/spatial/plane.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief operation cut performer for edge editing.
 */
class OPCutPerformer final : public XOS::TS::Base::Nonheap {
public:

    /**
     * @brief Initializes the operation cut performer from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     * @param plane Reference plane.
     */
    OPCutPerformer(Mesh* mesh, const XOS::TS::Math3D::Plane& plane);

    /**
     * @brief Appends section segments without modifying the source face.
     * @param face Face to process.
     * @param segments Receives chords in intersection order.
     * @return True if the requested operation succeeds.
     */
    bool Calc(Face face, XOS::TS::Math3D::LineSegmentSequence& segments) const;

private:

    /**
     * @brief Plane.
     */
    XOS::TS::Math3D::Plane plane_;

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh* mesh_ = nullptr;
};

}

#endif
