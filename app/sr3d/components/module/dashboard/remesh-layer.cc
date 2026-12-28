/**
 * @file remesh-layer.cc
 * @brief Render opposing source and candidate half-spaces with contour-only wires.
 */
#include "remesh-layer.h"

#include "components/nerion/renderable/line.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/material/inspect.h"
#include "components/nerion/scene/mesh.h"

#include <algorithm>
#include <glm/gtc/type_ptr.hpp>

namespace XOS::Sr3d::Detail {

/**
 * @brief Install a detached branch after both halves have been built.
 * @param root Object transform with an existing display child.
 * @param residual Authored affine remainder.
 * @param preview Validated source and candidate buffers.
 */
RemeshLayer::RemeshLayer(
    Nerion::Object3D& root, const glm::mat4& residual, const RemeshPreview& preview)
    : source_(root.Children().front()), group_(std::make_shared<Nerion::Group>()) {
    std::array<float, 16> matrix{};
    std::copy_n(glm::value_ptr(residual), matrix.size(), matrix.begin());
    group_->matrix_ = matrix;
    for (std::size_t i = 0; i < surfaces_.size(); ++i) {
        Nerion::MeshInspectMaterial clay;
        clay.flat_shaded_ = false;
        clay.color_ = i ? Nerion::Color{.48f, .68f, 1.f, 1.f}
                        : Nerion::Color{.78f, .84f, .94f, 1.f};
        clay.roughness_ = .48f;
        surfaces_[i] = group_->CreateChild<Nerion::Mesh>(
            i ? preview.candidate_ : preview.source_, Nerion::MeshMaterial(clay));

        /*
         * Offset the filled triangles instead of relying on line bias, which some
         * raster backends apply only to polygons.
         */
        auto& fill = surfaces_[i]->GetMaterial();
        fill.polygon_offset_        = true;
        fill.polygon_offset_factor_ = 1.f;
        fill.polygon_offset_units_  = 1.f;
        Nerion::LineBasicMaterial ink;
        ink.color_                = {.014f, .026f, .049f, 1.f};
        ink.fog_                  = false;
        ink.depth_write_override_ = false;
        edges_[i] = group_->CreateChild<Nerion::Line>(i ? preview.after_ : preview.before_, ink);
        edges_[i]->render_order_ = 2;
    }
    root.Add(group_);
    if (auto original = source_.lock()) {
        visible_           = original->visible_;
        original->visible_ = false;
    }
}

/**
 * @brief Restore even when the window closes during a drag.
 */
RemeshLayer::~RemeshLayer() {
    group_->Remove();
    if (auto original = source_.lock()) {
        original->visible_ = visible_;
    }
}

/**
 * @brief Select a single uncut surface or both clipped layers.
 * @param mode Comparison mode in display order.
 * @param wire Draw polygon rings over the visible surface.
 */
void RemeshLayer::Show(int mode, bool wire) {
    for (std::size_t i = 0; i < surfaces_.size(); ++i) {
        const bool visible = mode == 1 || mode == int(i * 2);
        surfaces_[i]->visible_ = visible;
        edges_[i]->visible_    = visible && wire;
        if (mode != 1) {
            auto& material = surfaces_[i]->GetMaterial();
            material.clipping_.SetPlanes({});
            material.MarkNeedsUpdate();
            edges_[i]->material_.clipping_.SetPlanes({});
        }
    }
}

/**
 * @brief Keep source on the left and result on the right in both camera projections.
 * @param plane Positive half-space in the camera's horizontal direction.
 */
void RemeshLayer::Split(Nerion::ClippingPlane plane) {
    for (const auto i : {1, 0}) {
        auto& fill = surfaces_[i]->GetMaterial();
        fill.clipping_.SetPlanes({&plane, 1});
        fill.MarkNeedsUpdate();
        edges_[i]->material_.clipping_.SetPlanes({&plane, 1});
        plane.normal_   = {-plane.normal_.x_, -plane.normal_.y_, -plane.normal_.z_};
        plane.constant_ = -plane.constant_;
    }
}

}
