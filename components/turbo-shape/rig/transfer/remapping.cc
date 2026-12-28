/**
 * @file remapping.cc
 * @brief Transfers a rig to edited rest geometry without altering its armature or clip.
 */

#include "vertex-map.h"

#include "surface.h"
#include "rig/state.h"

#include <algorithm>

namespace XOS::TS::Rig {

namespace {

/**
 * @brief Compares logical connectivity without treating buffer padding as topology.
 * @param a Retained rest mesh.
 * @param b Independently validated input mesh.
 * @return True for identical ordered logical rings.
 */
bool SameTopology(const Soup& a, const Soup& b) {
    const auto counts = a.FacesVerticesCount().View();
    if (a.Vertices().Count() != b.Vertices().Count() ||
        !std::ranges::equal(counts, b.FacesVerticesCount().View())) {
        return false;
    }
    const auto first = a.FacesVerticesStart().View(), second = b.FacesVerticesStart().View();
    size_t     offset = 0;
    for (size_t f = 0; f < counts.size(); ++f) {
        const auto x =
            a.FacesIndices().View().subspan(first.empty() ? offset : first[f], counts[f]);
        const auto y =
            b.FacesIndices().View().subspan(second.empty() ? offset : second[f], counts[f]);
        if (!std::ranges::equal(x, y)) {
            return false;
        }
        offset += counts[f];
    }
    return true;
}

}

/**
 * @brief Interpolates sparse rows in stable bone order, visiting only touched groups.
 * @param original Immutable source data.
 * @param map Checked destination stencils.
 * @param count Number of output rows.
 * @param next Candidate with the same skeleton and an independent new mesh.
 * @return Failure if an output row has no valid support.
 */
Result Detail::Transfer(
    const Detail::State& original,
    const VertexMap&     map,
    size_t               count,
    Detail::State&       next) {
    Detail::Rows rows;
    rows.resize(count);
    std::vector<double> sums(next.bones_.size(), -1);
    std::vector<BoneId> touched;
    for (uint32_t v = 0; v < count; ++v) {
        const auto row    = map.Row(v);
        auto&      target = rows[v];
        if (row.empty() || std::ranges::any_of(row, [&](const Source& term) {
                return term.vertex_ >= original.rows_.size();
            })) {
            return {Status::MAPPING_REQUIRED, v};
        }
        if (row.size() == 1) {
            target = original.rows_.Ref(row[0].vertex_);
            continue;
        }

        /*
         * A zero stencil term contributes no membership. A zero bone entry from
         * a participating vertex remains present for group-restricted painting.
         */
        touched.clear();
        for (const auto& source : row) {
            if (source.factor_ == 0) {
                continue;
            }
            for (const auto& entry : original.rows_.Ref(source.vertex_)) {
                auto& total = sums[entry.bone_];
                if (total < 0) {
                    total = 0;
                    touched.push_back(entry.bone_);
                }
                total += source.factor_ * entry.weight_;
            }
        }
        std::ranges::sort(touched);
        target.reserve(touched.size());
        double total = 0;
        for (auto bone : touched) {
            total += sums[bone];
        }
        if (!(total > 0)) {
            return {Status::INVALID_WEIGHTS, v};
        }
        for (auto bone : touched) {
            target.push_back({bone, sums[bone] / total});
            sums[bone] = -1;
        }
    }
    next.rows_ = std::move(rows);

    /*
     * A mesh edit changes the domain of every corrective, including inactive ones.
     * Their driver-local vectors use exactly the same interpolation as the skin.
     */
    for (auto& shape : next.shapes_) {
        if (!shape.offsets_) {
            continue;
        }
        auto offsets = std::make_shared<std::vector<glm::dvec3>>(count, glm::dvec3(0));
        for (uint32_t v = 0; v < count; ++v) {
            double total = 0;
            for (const auto& source : map.Row(v)) {
                (*offsets)[v] += (*shape.offsets_)[source.vertex_] * source.factor_;
                total += source.factor_;
            }
            (*offsets)[v] /= total;
        }
        shape.offsets_ = offsets;
    }
    return {};
}

/**
 * @brief Replaces rest coordinates and attributes without changing indexed connectivity.
 * @param mesh Updated rest mesh with the same vertex identity and ordered face loops.
 * @return Mapping required if vertex or polygon indexing changed.
 */
Result Session::UpdateRest(const Soup& mesh) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (!Detail::Safe(mesh)) {
        return {Status::UNSAFE_MESH};
    }
    if (!SameTopology(*current_->rest_, mesh)) {
        return {Status::MAPPING_REQUIRED};
    }
    auto next   = std::make_shared<Detail::State>(*current_);
    next->rest_ = mesh.MakeSnapshot();
    return Publish(next);
}

/**
 * @brief Changes rest positions while retaining attributes, weights and animation.
 * @param positions Complete logical vertex array borrowed for this call.
 * @return Failure for a mismatched size or an unsafe rest or posed mesh.
 */
Result Session::SetPositions(std::span<const glm::vec3> positions) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (positions.size() != current_->rows_.size()) {
        return {Status::MAPPING_REQUIRED};
    }
    auto mesh = current_->rest_->Duplicate();
    std::ranges::copy(positions, mesh->Vertices().View().begin());
    Detail::RefreshNormals(*mesh);
    if (!Detail::Safe(*mesh)) {
        return {Status::UNSAFE_MESH};
    }
    auto next   = std::make_shared<Detail::State>(*current_);
    next->rest_ = mesh;
    return Publish(next);
}

/**
 * @brief Transfers weights and corrective offsets through known editor stencils.
 * @param mesh New independent geometry, including any new UV or color layers.
 * @param map Complete map built against Rest().
 * @return Failure if the map is stale, incomplete or the candidate is unsafe.
 */
Result Session::Remap(const Soup& mesh, const VertexMap& map) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    if (!map.Matches(*current_->rest_, mesh.Vertices().Count())) {
        return {Status::MAPPING_REQUIRED};
    }
    if (!Detail::Safe(mesh)) {
        return {Status::UNSAFE_MESH};
    }
    auto next   = std::make_shared<Detail::State>(*current_);
    next->rest_ = mesh.MakeSnapshot();
    if (const auto result = Detail::Transfer(*current_, map, mesh.Vertices().Count(), *next);
        !result) {
        return result;
    }
    return Publish(next);
}

/**
 * @brief Reprojects a rebuilt rest mesh onto the bound rest surface.
 * @param mesh New rest mesh in the original coordinate system.
 * @param limits Finite distance, ambiguity and normal limits.
 * @return First failed vertex or maximum accepted distance on success.
 */
Result Session::Project(const Soup& mesh, const Projection& limits) {
    if (const auto ready = CheckIdle(); !ready) {
        return ready;
    }
    Detail::SurfaceIndex source, target;
    if (!mesh.IsManifoldSurface(true) || !source.Build(*current_->rest_) || !target.Build(mesh)) {
        return {Status::UNSAFE_MESH};
    }
    VertexMap  map(*current_->rest_);
    const auto result = source.Project(target, limits, map);
    if (!result) {
        return result;
    }
    if (const auto accepted = Remap(mesh, map); !accepted) {
        return accepted;
    }
    return result;
}

}
