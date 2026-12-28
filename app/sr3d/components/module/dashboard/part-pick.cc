/**
 * @file part-pick.cc
 * @brief Share one component picking policy between direct selection and edit tools.
 */
#include "renderer.h"
#include "app/sr3d/model/pick-view.h"
#include "components/nerion/scene/camera/axes.h"
#include "components/nerion/scene/camera/viewport.h"
#include "components/nerion/scene/object-3d.h"
#include "components/nerion/scene/object-transform.h"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/matrix.hpp>

namespace XOS::Sr3d::Detail {

std::shared_ptr<PickMesh> DashboardRenderer::IndexFor(int index) {
    const auto cage = CageFor(index);
    if (!cage) {
        return {};
    }
    auto& picks = entries_[index].picks_;
    if (!picks || &picks->Source() != cage.get()) {
        picks = std::make_shared<PickMesh>(cage);
    }
    return picks;
}

glm::mat4 DashboardRenderer::ClipTransform(SkSize size) const {
    const Nerion::Detail::CameraViewport view{
        *camera_, size.width() / size.height(), {size.width(), size.height()}
    };
    const auto& eye  = view.pose_.eye_;
    auto        axes = Nerion::Detail::CameraAxes(view.pose_);
    // Nerion stores forward as +Z. The OpenGL clip transform looks along -Z.
    axes[2] = -axes[2];
    glm::mat4 camera(glm::transpose(axes));
    camera[3]                             = camera * glm::vec4(-eye.x_, -eye.y_, -eye.z_, 1);
    const auto [left, right, bottom, top] = view.bounds_;
    const auto lens                       = view.orthographic_
                                                ? glm::orthoRH_NO(left, right, bottom, top, view.near_, view.far_)
                                                : glm::frustumRH_NO(left, right, bottom, top, view.near_, view.far_);
    return lens * camera;
}

std::shared_ptr<PickView> DashboardRenderer::Picking(SkSize size, const ObjectInteraction& input) {
    // A boolean can merge, remove or split bodies. Its two pick lists always
    // address the original assembly, even while the result is displayed.
    std::shared_ptr<PickMesh> mesh;
    if (input.surface_ && (input.surface_->InBoolean() || input.surface_->InCut()) &&
        input.surface_source_) {
        const auto& cage = input.surface_source_->cage_;
        auto& cache = entries_[input.active_].picks_;
        if (cage && (!cache || &cache->Source() != cage.get())) {
            cache = std::make_shared<PickMesh>(cage);
        }
        mesh = cage ? cache : nullptr;
    } else {
        mesh = IndexFor(input.active_);
    }
    if (!mesh || size.isEmpty() || !camera_) {
        return {};
    }
    const auto world = [](const Entry& entry) {
        return Nerion::Detail::LocalTransform(*entry.root_) * entry.residual_;
    };
    const auto model = world(entries_[input.active_]);
    if (glm::determinant(glm::mat3(model)) == 0) {
        return {};
    }
    auto query = std::make_shared<PickView>(
        mesh,
        model,
        ClipTransform(size),
        glm::vec2(size.width(), size.height()),
        input.pick_through_);
    if (!input.pick_through_ && !input.isolate_) {
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            if (i == static_cast<std::size_t>(input.active_) || !entries_[i].root_->visible_) {
                continue;
            }
            const auto matrix = world(entries_[i]);
            if (glm::determinant(glm::mat3(matrix)) != 0) {
                if (auto blocker = IndexFor(i)) {
                    query->Block(std::move(blocker), matrix);
                }
            }
        }
    }
    return query;
}

PartIds DashboardRenderer::HitParts(SkSize size) {
    if (!press_) {
        return {};
    }
    const auto view = Picking(size, input_);
    if (!view) {
        return {};
    }
    std::optional<glm::vec4> box;
    if (box_) {
        box.emplace(marquee_.left(), marquee_.top(), marquee_.right(), marquee_.bottom());
    }
    return view->Select(input_.domain_, {press_->x(), press_->y()}, box);
}
}
