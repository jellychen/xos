/**
 * @file selection.cc
 * @brief Resolves simple face, shell, edge and opening choices against an immutable revision.
 */

#include "state.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::SoupDoctor {
namespace {

/**
 * @brief Filters invalid model-space measurements before storing a choice.
 * @param point Requested point.
 * @return True for three finite coordinates.
 */
bool Finite(glm::dvec3 point) {
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
}

}

/**
 * @brief Locks one original face.
 * @param face Source face number.
 * @return False for an invalid face.
 */
bool Session::ProtectFace(uint32_t face) {
    return ProtectFaces({face});
}

/**
 * @brief Locks the entire selection only when every id exists.
 * @param faces Source polygon numbers.
 * @return False for a partially invalid selection.
 */
bool Session::ProtectFaces(std::span<const uint32_t> faces) {
    if (std::ranges::any_of(faces, [&](auto id) { return id >= state_->Source().FacesCount(); })) {
        return state_->Select(false);
    }
    auto& selected = state_->Edits().faces_;
    selected.insert(selected.end(), faces.begin(), faces.end());
    return state_->Select(true);
}

/**
 * @brief Copies literal face selections into this revision.
 * @param faces Source ids.
 * @return False if any id is unavailable.
 */
bool Session::ProtectFaces(std::initializer_list<uint32_t> faces) {
    return ProtectFaces(std::span(faces.begin(), faces.size()));
}

/**
 * @brief Locks all source polygons incident to a diagnostic selection.
 * @param region Diagnostic index.
 * @return False for a missing or faceless region.
 */
bool Session::ProtectRegion(uint32_t region) {
    const auto& regions = Analyze().regions_;
    if (region >= regions.size() || regions[region].faces_.empty()) {
        return state_->Select(false);
    }
    return ProtectFaces(regions[region].faces_);
}

/**
 * @brief Records an exact geometric feature without locking its surrounding polygons.
 * @param a First vertex.
 * @param b Second vertex.
 * @return False for a missing or collapsed side.
 */
bool Session::ProtectEdge(uint32_t a, uint32_t b) {
    const auto& source = state_->Source();
    if (!Analyze().HasEdge(a, b) || source.Vertices()[a] == source.Vertices()[b]) {
        return state_->Select(false);
    }
    state_->Edits().edges_.push_back({a, b});
    return state_->Select(true);
}

/**
 * @brief Replaces a role by edge-connected face set, including a different picked face.
 * @param face Representative source polygon.
 * @param positive Desired material side.
 * @return False if the selection is unavailable.
 */
bool Session::State::Mark(uint32_t face, bool positive) {
    const auto& ids = analysis_->shell_ids_;
    if (face >= ids.size()) {
        return Select(false);
    }
    auto&      edits    = Edits();
    const auto same     = [&](auto id) { return ids[id] == ids[face]; };
    auto&      selected = positive ? edits.solids_ : edits.cavities_;
    selected.reserve(selected.size() + 1);
    std::erase_if(edits.solids_, same);
    std::erase_if(edits.cavities_, same);
    selected.push_back(face);
    return Select(true);
}

/**
 * @brief Marks a positive shell participating in an internal crossing.
 * @param face Source face on the shell.
 * @return False if the face is invalid.
 */
bool Session::MarkSolid(uint32_t face) {
    static_cast<void>(Analyze());
    return state_->Mark(face, true);
}

/**
 * @brief Marks a negative shell participating in an internal crossing.
 * @param face Source face on the shell.
 * @return False if the face is invalid.
 */
bool Session::MarkCavity(uint32_t face) {
    static_cast<void>(Analyze());
    return state_->Mark(face, false);
}

/**
 * @brief Requires an interior sample on the final mesh.
 * @param point Finite test point.
 * @return False for a nonfinite value.
 */
bool Session::KeepSolid(glm::dvec3 point) {
    if (!Finite(point)) {
        return state_->Select(false);
    }
    state_->Edits().inside_.push_back(point);
    return state_->Select(true);
}

/**
 * @brief Requires an exterior or cavity sample on the final mesh.
 * @param point Finite test point.
 * @return False for a nonfinite value.
 */
bool Session::KeepVoid(glm::dvec3 point) {
    if (!Finite(point)) {
        return state_->Select(false);
    }
    state_->Edits().outside_.push_back(point);
    return state_->Select(true);
}

/**
 * @brief Stores one closure after confirming that the pairing graph stays disjoint.
 * @param id Target cycle.
 * @param choice Closure instruction and optional parent or tip.
 * @return True for a conflict-free assignment.
 */
bool Session::State::Assign(uint32_t id, Detail::Choice choice) {
    using Detail::Closure;
    const auto count = analysis_->boundaries_.size();
    if (id >= count) {
        return Select(false);
    }
    auto& actions = Edits().choices_;
    actions.resize(count);
    if (choice.closure_ == Closure::BRIDGE && actions[id].closure_ == Closure::BRIDGE &&
        actions[id].outer_ == choice.outer_) {
        return Select(true);
    }
    if (choice.closure_ == Closure::AUTOMATIC) {
        for (auto& child : actions) {
            if (child.outer_ == id) {
                child = {};
            }
        }
    } else {
        /*
         * A boundary can have multiple children but cannot be both the inner
         * and outer side of a manually requested patch.
         */
        if (actions[id].closure_ == Closure::BRIDGE ||
            std::ranges::any_of(actions, [&](const auto& child) { return child.outer_ == id; })) {
            return Select(false);
        }
        if (choice.closure_ == Closure::BRIDGE &&
            (choice.outer_ >= count || choice.outer_ == id ||
             (actions[choice.outer_].closure_ != Closure::AUTOMATIC &&
              actions[choice.outer_].closure_ != Closure::DEFER) ||
             (actions[id].closure_ != Closure::AUTOMATIC &&
              actions[id].closure_ != Closure::DEFER))) {
            return Select(false);
        }
    }
    if (choice.closure_ == Closure::BRIDGE) {
        actions[choice.outer_] = {};
    }
    actions[id] = choice;
    return Select(true);
}

/**
 * @brief Identifies the outer rim by translation-stable vector area.
 * @return True for a uniquely ordered pair, subject to the regular preview audit.
 */
bool Session::BridgeBoundaries() {
    const auto& diagnosis = Analyze();
    const auto& loops     = diagnosis.boundaries_;
    if (loops.size() != 2 ||
        loops[0].size() + loops[1].size() != diagnosis.report_.open_edges_.size()) {
        return state_->Select(false);
    }
    const auto positions = state_->Source().Vertices().View();
    const auto area      = [&](const auto& ring) {
        const glm::dvec3 origin = positions[ring.front()];
        glm::dvec3       sum(0);
        for (size_t i = 2; i < ring.size(); ++i) {
            const auto a = glm::dvec3(positions[ring[i - 1]]) - origin;
            const auto b = glm::dvec3(positions[ring[i]]) - origin;
            sum += glm::cross(a, b);
        }
        return glm::dot(sum, sum);
    };
    const auto first = area(loops[0]), second = area(loops[1]);
    if (first == second) {
        return state_->Select(false);
    }
    return first > second ? BridgeBoundaries(0, 1) : BridgeBoundaries(1, 0);
}

/**
 * @brief Pairs an inner rim with an outer contour for joint closure.
 * @param outer Source boundary enclosing the other projection.
 * @param inner Source boundary delimiting the bore.
 * @return False for a conflicting pair.
 */
bool Session::BridgeBoundaries(uint32_t outer, uint32_t inner) {
    static_cast<void>(Analyze());
    return state_->Assign(inner, {Detail::Closure::BRIDGE, outer});
}

/**
 * @brief Selects a lid only when the source has exactly one simple opening.
 * @return False for multiple, absent or branching openings.
 */
bool Session::CapBoundary() {
    const auto& index = Analyze();
    if (index.boundaries_.size() != 1 ||
        index.boundaries_[0].size() != index.report_.open_edges_.size()) {
        return state_->Select(false);
    }
    return CapBoundary(0);
}

/**
 * @brief Requests a separate lid for an opening.
 * @param boundary Simple boundary index.
 * @return False for a missing or paired rim.
 */
bool Session::CapBoundary(uint32_t boundary) {
    static_cast<void>(Analyze());
    return state_->Assign(boundary, {Detail::Closure::CAP});
}

/**
 * @brief Selects a tip only when the input offers exactly one simple opening.
 * @param point Tip in the coordinate system of the source.
 * @return False for an ambiguous opening or invalid measurement.
 */
bool Session::SetPeak(glm::vec3 point) {
    const auto& index = Analyze();
    if (index.boundaries_.size() != 1 ||
        index.boundaries_[0].size() != index.report_.open_edges_.size()) {
        return state_->Select(false);
    }
    return SetPeak(0, point);
}

/**
 * @brief Sets an apex without altering measured input positions.
 * @param boundary Simple boundary index.
 * @param point Desired apex in model coordinates.
 * @return False on an invalid point or boundary.
 */
bool Session::SetPeak(uint32_t boundary, glm::vec3 point) {
    static_cast<void>(Analyze());
    if (!Finite(point)) {
        return state_->Select(false);
    }
    return state_->Assign(boundary, {Detail::Closure::PEAK, UINT32_MAX, point});
}

/**
 * @brief Requires a user decision before any solid version can be committed.
 * @param boundary Simple cycle awaiting review.
 * @return False for an invalid or paired cycle.
 */
bool Session::DeferBoundary(uint32_t boundary) {
    static_cast<void>(Analyze());
    return state_->Assign(boundary, {Detail::Closure::DEFER});
}

/**
 * @brief Restores automatic behavior for one cycle and any dependent children.
 * @param boundary Input boundary index.
 * @return False for an unknown index.
 */
bool Session::ResetBoundary(uint32_t boundary) {
    static_cast<void>(Analyze());
    return state_->Assign(boundary, {});
}

}
