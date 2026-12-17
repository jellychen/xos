/**
 * @file op-mirror.cc
 * @brief Reflects one coordinate while preserving COW snapshots and signed zeros.
 */

#include "op.h"

#include "surface/property-pages.h"

namespace XOS::TS::Surface::DeformationOps {

namespace {

/**
 * @brief Reflects each live point in an independent position directory.
 * @param source Valid surface whose element and property handles must survive the edit.
 * @return Working snapshot with exactly one component reflected.
 */
template <int Axis>
std::shared_ptr<Mesh> Reflect(const Mesh& source) {
    auto       result = source.MakeSnapshot();
    const bool dense  = source.VerticesSize() == source.VerticesCount();
    const auto points = result->GetVertexProperty<Point>("v:point");
    Surface::Detail::EditPropertyPages(
        points, source.VerticesSize(), 96, [&](size_t first, std::span<Point> page) {
            /*
             * A coordinate sign change is an exact isometry. Keep the sign of
             * zero in untouched slots, as a conditional point assignment would.
             */
            if (dense) {
                for (auto& point : page) {
                    auto& value = point[Axis];
                    value       = value == 0 ? value : -value;
                }
            } else {
                for (size_t i = 0; i < page.size(); ++i) {
                    if (!source.IsDeleted(Vertex(first + i)) && page[i][Axis] != 0) {
                        page[i][Axis] = -page[i][Axis];
                    }
                }
            }
        });
    return result;
}

}

/**
 * @brief Reflects the surface about the YZ plane.
 * @return True if the point directory was published.
 */
bool OP::MirrorX() {
    return mesh_ && mesh_->TryCommitPositions(*Reflect<0>(*mesh_));
}

/**
 * @brief Reflects the surface about the XZ plane.
 * @return True if the point directory was published.
 */
bool OP::MirrorY() {
    return mesh_ && mesh_->TryCommitPositions(*Reflect<1>(*mesh_));
}

/**
 * @brief Reflects the surface about the XY plane.
 * @return True if the point directory was published.
 */
bool OP::MirrorZ() {
    return mesh_ && mesh_->TryCommitPositions(*Reflect<2>(*mesh_));
}

}
