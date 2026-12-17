/**
 * @file op-center-split.cc
 * @brief Op center split for halfedge mesh.
 */

#include "op.h"

#include "surface/algorithms/normals.h"
#include "op-center-split-context.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Splits the selection through its center.
 * @param context Shared operation center split context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::CenterSplit(std::shared_ptr<OPCenterSplitContext> context) {
    if (mesh_) {
        for (auto face : mesh_->Faces()) {
            /*
             * Call the function for each face.
             */
            CenterSplit(face, context);
        }

        return true;
    }

    return false;
}

/**
 * @brief Splits the selection through its center.
 * @param face Face to process.
 * @param context Shared operation center split context handle passed by reference.
 * @return True if the requested operation succeeds.
 */
bool OP::CenterSplit(const Face face, std::shared_ptr<OPCenterSplitContext>& context) {
    if (!mesh_ || !mesh_->IsValid(face) || mesh_->IsDeleted(face)) {
        return false;
    }

    Point point;
    point[0] = 0;
    point[1] = 0;
    point[2] = 0;

    int count = 0;

    for (auto v : mesh_->Vertices(face)) {
        point += mesh_->GetPosition(v);

        ++count;
    }

    /*
     * Divide the point by the count.
     */
    point /= count;

    /*
     * Split the face at the point.
     */
    if (!context) {
        mesh_->Split(face, point);
    } else {
        OPCenterSplitContext::V v;
        v.start_position_ = glm::vec3(point[0], point[1], point[2]);
        v.dir_            = ToGLM(FaceNormal(*mesh_, face));
        v.vertex_         = mesh_->Split(face, point);
        context->vs_.emplace_back(v);
    }

    return true;
}

}
