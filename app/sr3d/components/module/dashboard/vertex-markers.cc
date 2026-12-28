/**
 * @file vertex-markers.cc
 * @brief Give each edit marker one visibility decision for both its rim and fill.
 */
#include "renderer.h"
#include "app/sr3d/model/pick-mesh.h"
#include "components/nerion/renderable/points.h"
#include "components/nerion/scene/group.h"

namespace XOS::Sr3d::Detail {
/**
 * @brief Attach immutable vertex batches once per cage or selection change.
 * @param input Edit domain, through-selection mode and selected component indices.
 */
void DashboardRenderer::RefreshMarkers(const ObjectInteraction& input) {
    auto&      buffers  = wire_buffers_;
    const bool faceDots = input.domain_ == 2 && input.pick_through_;
    if (input.domain_ != 0 && !faceDots) {
        return;
    }
    const auto mesh = buffers.source_.lock();
    if (!wire_ || !mesh) {
        return;
    }
    if (buffers.face_centers_ != faceDots) {
        buffers.dots_.reset();
        buffers.face_centers_ = faceDots;
    }
    const auto&             cage  = mesh->Source();
    const auto              group = wire_->CreateChild<Nerion::Group>();
    constexpr Nerion::Color kInk{.009f, .014f, .025f, 1};
    constexpr Nerion::Color kGold{1, .64f, .04f, 1};
    constexpr Nerion::Color kWhite{1, 1, 1, 1};
    const bool              detailed = cage.corners_.size() > 12000;
    const auto              count    = faceDots ? cage.offsets_.size() - 1 : cage.points_.size();
    const auto              dot      = [&](std::size_t id) {
        const auto p = faceDots ? cage.FaceCenter(id) : cage.points_[id];
        return Nerion::PointVertex{
            Nerion::Vec3{p.x, p.y, p.z}
        };
    };
    for (int index = 0; index < 2; ++index) {
        std::shared_ptr<const Nerion::Geometry> geometry;
        if (index == 0) {
            if (!input.show_cage_ || !count) {
                continue;
            }
            if (!buffers.dots_) {
                std::vector<Nerion::PointVertex> dots;
                dots.reserve(count);
                for (std::size_t id = 0; id < count; ++id) {
                    dots.push_back(dot(id));
                }
                buffers.dots_ = std::make_shared<Nerion::Geometry>(std::move(dots));
            }
            geometry = buffers.dots_;
        } else {
            std::vector<Nerion::PointVertex> dots;
            dots.reserve(input.parts_.size());
            for (auto id : input.parts_) {
                if (id < count) {
                    dots.push_back(dot(id));
                }
            }
            if (dots.empty()) {
                continue;
            }
            geometry = std::make_shared<Nerion::Geometry>(std::move(dots));
        }
        Nerion::PointsMaterial material;
        material.surface_marker_   = true;
        material.size_             = faceDots ? 2.5f : index ? 5.5f : detailed ? 2.75f : 4.f;
        material.size_attenuation_ = false;
        material.depth_test_       = !input.pick_through_;
        material.depth_write_      = false;
        material.transparent_      = true;
        material.fog_              = false;
        // One full GPU batch per style. Picking has its own independent visibility queries.
        const auto attach = [&](const Nerion::PointsMaterial& style, int order) {
            auto batch             = group->CreateChild<Nerion::Points>(geometry, style);
            batch->frustum_culled_ = false;
            batch->render_order_   = order;
            return batch;
        };
        if (index || !detailed) {
            auto rim   = material;
            rim.color_ = kInk;
            rim.size_ += index ? 1.5f : 1.f;
            attach(rim, 6 + 2 * index);
        }
        material.color_ = index ? kGold : kWhite;
        auto markers    = attach(material, 7 + 2 * index);
        if (!index) {
            buffers.markers_ = markers;
        }
    }
}
}
