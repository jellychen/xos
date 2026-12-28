#pragma once
#include "model.h"

namespace XOS::Sr3d::Detail {
// Keep size in full millimetres. The rim moves by half the size change,
// plus the placement offset for an additional piece.
struct PrimitiveGrip {
    glm::dvec3 point_, velocity_;

    static PrimitiveGrip For(const SurfaceModel& source, const SurfaceOperation& op,
                             const SurfaceModel* candidate) {
        const bool flat = op.tool_ == SurfaceTool::PATCH || op.tool_ == SurfaceTool::DISK;
        glm::dvec3 radius(0.), shift(0.), base(0.);
        radius[flat ? (op.axis_ + 1) % 3 : op.axis_] = .5;
        if (!source.pieces_.empty()) {
            shift[op.axis_] = SurfaceOperation::kPlacementScale;
            // Reuse the exact placement of the last preview while a new size
            // is pending. Avoid querying the kernel on every pointer move.
            const auto& anchor = source.pieces_.at(op.piece_);
            base = anchor.CutCenter(op.axis_, anchor.reach_[op.axis_]);
            if (candidate && candidate->pieces_.size() == source.pieces_.size() + 1 &&
                !candidate->history_.empty()) {
                const auto& previous = candidate->history_.back();
                if (previous.tool_ == op.tool_ && previous.axis_ == op.axis_ &&
                    previous.piece_ == op.piece_) {
                    base = candidate->pieces_.back().center_ - shift * previous.amount_;
                }
            }
        }
        const auto velocity = shift + radius;
        return {base + velocity * op.amount_, velocity};
    }
};
}
