/**
 * @file op-calc-ringcut-line-segment-sequence.cc
 * @brief Op calc ringcut line segment sequence for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Calculates the ring cut line segment sequence.
 * @param h Halfedge handle in the active mesh.
 * @param path Input or output path.
 * @param closed Flag controlling closed.
 * @return True if the requested operation succeeds.
 */
bool OP::CalcRingCutLineSegmentSequence(
    const Halfedge                    h,
    XOS::TS::Math3D::LineSegmentPath* path,
    bool*                             closed) const {
    assert(mesh_);

    /*
     * Check if the mesh is valid.
     */
    if (!mesh_ || !mesh_->IsValid(h) || mesh_->IsDeleted(h) || mesh_->IsBoundary(h) || !path) {
        return false;
    }

    if (closed) {
        *closed = false;
    }

    auto current = h;

    path->MoveTo(ToGLM(mesh_->HalfedgeCenterPosition(current)));
    while (true) {
        if (mesh_->IsBoundary(current)) {
            break;
        }

        /*
         * Count the number of face halfedges.
         */
        size_t faceHalfedgesCount = 1;

        /*
         * Find the next halfedge that is not the current halfedge.
         */
        auto ht = current;
        while (true) {
            /*
             * Get the next halfedge.
             */
            ht = mesh_->NextHalfedge(ht);

            if (ht == current) {
                break;
            }

            /*
             * Increment the number of face halfedges.
             */
            faceHalfedgesCount++;
        }

        if (1 == faceHalfedgesCount % 2) {
            break;
        }

        /*
         * For even number of face halfedges, we need to find the opposite halfedge.
         */
        for (int i = 0; i < faceHalfedgesCount / 2; ++i) {
            current = mesh_->NextHalfedge(current);
        }
        current = mesh_->OppositeHalfedge(current);

        if (current == h) {
            path->Close();

            if (closed) {
                *closed = true;
            }
            break;
        } else {
            /*
             * Otherwise, we need to move to the center position of the opposite halfedge.
             */
            path->LineTo(ToGLM(mesh_->HalfedgeCenterPosition(current)));
        }
    }

    /*
     * Reset the status of path.
     */
    path->Reset();

    return true;
}

/**
 * @brief Calculates the ring cut line segment sequence.
 * @param edge Edge to process.
 * @param path Input or output path.
 * @param closed Flag controlling closed.
 * @return True if the requested operation succeeds.
 */
bool OP::CalcRingCutLineSegmentSequence(
    const Edge                        edge,
    XOS::TS::Math3D::LineSegmentPath* path,
    bool*                             closed) const {
    assert(mesh_);
    if (!mesh_ || !mesh_->IsValid(edge) || mesh_->IsDeleted(edge) || !path) {
        return false;
    }

    if (closed) {
        *closed = false;
    }

    /*
     * Flag.
     */
    bool success = false, isClosed = false;

    auto h0 = mesh_->GetHalfedge(edge, 0);

    success |= CalcRingCutLineSegmentSequence(h0, path, &isClosed);

    /*
     * Then it is considered closed.
     */
    if (success && isClosed) {
        if (closed) {
            /*
             * Set the closed flag.
             */
            *closed = true;
        }

        return true;
    }

    /*
     * Find the first edge of the ring.
     */
    auto h1 = mesh_->GetHalfedge(edge, 1);

    /*
     * Calculate the cut line segment sequence.
     */
    success |= CalcRingCutLineSegmentSequence(h1, path, &isClosed);

    if (success && isClosed) {
        if (closed) {
            /*
             * Set the closed flag.
             */
            *closed = true;
        }

        return true;
    }

    return success;
}

}
