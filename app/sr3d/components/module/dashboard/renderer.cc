/**
 * @file renderer.cc
 * @brief Place the display mesh on Nerion's XY floor and configure per-view projections.
 */

#include "renderer.h"
#include "app/sr3d/event/scene-copy.h"
#include "app/sr3d/model/topology.h"
#include "components/nerion/renderable/line.h"
#include "../base/metrics.h"
#include "app/sr3d/model/playback.h"
#include "app/sr3d/event/render-request.h"
#include "app/sr3d/event/light-preview.h"
#include "app/sr3d/event/reference-preview.h"
#include "app/sr3d/event/finish-preview.h"
#include "app/sr3d/event/place-on-bed.h"
#include "app/sr3d/event/sculpt.h"
#include "app/sr3d/model/surface/inspection-map.h"
#include "components/nerion/scene/material/matcap.h"
#include "components/nerion/scene/texture.h"
#include "components/nerion/scene/object-transform.h"
#include "app/sr3d/historical/items/document.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/material/inspect.h"
#include "reference-material.h"
#include <algorithm>
#include <iostream>
#include "spherical-camera.h"
#include "view-fit.h"
#include "construction-grid.h"

#include "../../res/assets.h"
#include "app/sr3d/event/basis.h"
#include "components/nerion/asset/gltf/gltf-loader.h"
#include "components/nerion/renderable/transformer.h"
#include "components/nerion/renderable/haft.h"
#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/camera/perspective.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/scene-bounds.h"
#include "components/nerion/scene/scene.h"
#include "components/nerion/view/view-group.h"
#include "components/nerion/view/scene-view.h"

#include <array>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Separate the default mesh layer from the editor-only construction grid.
 */
constexpr unsigned kMeshLayer = 0;

/**
 * @brief Give each object a centered local pivot and a neutral studio material.
 * @param data Polygon buffers owned by this document.
 * @return Detached object centered on the world origin.
 */
std::shared_ptr<Nerion::Group> NewRoot(const ModelImport& data) {
    auto root   = std::make_shared<Nerion::Group>();
    root->name_ = data.name_;
    if (data.geometry_->IsLine()) {
        auto line = root->CreateChild<Nerion::Line>(data.geometry_);
        line->name_ = data.name_;
        line->layers_.Set(kMeshLayer);
        return root;
    }
    Nerion::MeshInspectMaterial clay;
    // Zero normals on the source triangles select Nerion's flat shading fallback.
    clay.flat_shaded_ = false;
    clay.color_     = {.78f, .84f, .94f, 1.f};
    clay.roughness_ = .38f;
    clay.metalness_ = .08f;
    const auto material = data.reference_ ? Nerion::MeshMaterial(ReferenceMaterial(data.reference_))
                                          : Nerion::MeshMaterial(clay);
    const auto mesh = root->CreateChild<Nerion::Mesh>(data.geometry_, material);
    mesh->name_     = data.name_;
    mesh->layers_.Set(kMeshLayer);
    return root;
}

/**
 * @brief Separate the editable root from the baked sample orientation.
 */
struct SampleWorld {
    /**
     * @brief Object and guide visibility are selected on each camera.
     */
    std::shared_ptr<Nerion::Scene> scene_;
    std::shared_ptr<Nerion::Group> root_;
    /**
     * @brief Height of the original camera target above the world XY plane.
     */
    float     registration_z_;
    glm::vec3 center_{};
    /**
     * @brief Imported model dimensions before any interactive scale.
     */
    std::array<float, 3> extents_;
};

/**
 * @brief Restore the sample from its baked camera coordinates to a Z-up scene.
 * @return Shared geometry and the matching target for the registered inspection images.
 */
SampleWorld LoadWorld(bool loadSample) {
    /*
     * The GLB stores screen right, screen up and eye depth. Use those three
     * world vectors as matrix columns so the camera and gizmo share one basis.
     */
    auto scene  = std::make_shared<Nerion::Scene>();
    auto root   = scene->CreateChild<Nerion::Group>();
    auto sample = root->CreateChild<Nerion::Group>();
    if (loadSample) {
        auto model = Nerion::GLTFLoader().Load(FindAssets() / "scene" / "dragon.glb");
        sample->Add(std::move(model.scene_));
    }
    const auto [right, up, eye] = BasisFor(OrbitPose{});
    sample->matrix_             = std::array<float, 16>{
        right[0],
        right[1],
        right[2],
        0,
        up[0],
        up[1],
        up[2],
        0,
        eye[0],
        eye[1],
        eye[2],
        0,
        0,
        0,
        0,
        1};

    /*
     * Ground the lowest transformed vertex once. Only registered diagnostic
     * views inherit the lift. The free camera looks at the world origin.
     */
    const auto  bounds = Nerion::SceneBounds::From(*sample);
    const float lift   = bounds ? -bounds->minimum_.z_ : 0.f;
    root->position_.z_ = lift;

    /*
     * Start on the XY plane. Nerion adapts spacing to the lens and
     * performs depth testing and distance fading in the scene pass.
     */
    ConfigureGrid(*scene->CreateChild<Nerion::Coordinate>());
    std::array<float, 3> extents{};
    if (bounds) {
        extents = {
            bounds->maximum_.x_ - bounds->minimum_.x_,
            bounds->maximum_.y_ - bounds->minimum_.y_,
            bounds->maximum_.z_ - bounds->minimum_.z_};
    }
    const auto center = bounds ? glm::vec3{
        (bounds->minimum_.x_ + bounds->maximum_.x_) * .5f,
        (bounds->minimum_.y_ + bounds->maximum_.y_) * .5f,
        (bounds->minimum_.z_ + bounds->maximum_.z_) * .5f} : glm::vec3{};
    return {scene, root, lift, center, extents};
}

}

/**
 * @brief Keep the transform pivot above the floor, outside the baked import rotation.
 * @param events Per-document action bus.
 */
DashboardRenderer::DashboardRenderer(const std::shared_ptr<WindowEvents>& events, bool sample)
    : events_(events) {
    guide_layer_ = std::make_shared<UI::NerionView>();
    guide_layer_->SetAttribute("id", "trace-guides");
    guide_layer_->SetAttribute("position", "absolute");
    guide_layer_->SetAttribute("corner-radius", std::to_string(kPanelRadius));
    guide_layer_->SetAttribute("clip-to-outline", "true");
    guide_layer_->SetSize("100%", "100%");
    auto world             = LoadWorld(sample);
    scene_                 = std::move(world.scene_);
    for (const auto& child : scene_->Children()) {
        if (auto guide = std::dynamic_pointer_cast<Nerion::Coordinate>(child)) {
            grid_ = std::move(guide);
            break;
        }
    }
    extents_               = world.extents_;
    model_                 = std::move(world.root_);
    helpers_               = std::make_shared<Nerion::Scene>();
    helpers_->name_        = "EditorHelpers";
    helpers_->background_  = Nerion::Color{0, 0, 0, 0};
    helpers_->guide_depth_ = true;
    transformer_           = helpers_->CreateChild<Nerion::Transformer>();
    transformer_->SetSize(kTransformRadius);
    render_request_ = events->Subscribe<RenderRequest>(
        [this](const RenderRequest& request) { Capture(request); });
    split_preview_ = events->Subscribe<FinishSplit>([this](const FinishSplit& split) {
        if ((input_.render_ || remesh_layer_) && input_.finish_split_) {
            UpdateComparison(split.position_);
            Invalidate();
        }
    });
    finish_preview_ = events->Subscribe<FinishPreview>([this](const FinishPreview& preview) {
        if (input_.render_ && input_.active_ == preview.object_) {
            PreviewFinish(preview.object_, preview.finish_);
            Invalidate();
        }
    });
    reference_preview_ = events->Subscribe<ReferencePreview>([this](const ReferencePreview& edit) {
        const auto index = static_cast<std::size_t>(edit.object_);
        if (edit.object_ != input_.active_ || index >= entries_.size() ||
            index >= input_.objects_.size() || !input_.objects_[index].reference_) {
            return;
        }
        auto& item = input_.objects_[index];
        item.reference_opacity_ = std::clamp(edit.opacity_, 0, 100);
        entries_[index].root_->SetOpacity(item.reference_opacity_ * .01f);
        Invalidate();
    });
    light_preview_ = events->Subscribe<LightPreview>([this](const LightPreview& preview) {
        if (preview.handle_ >= 0 && preview.handle_ != input_.active_light_) {
            return;
        }
        if (input_.lighting_ != preview.lighting_) {
            auto rig = preview.lighting_;
            rig.enabled_ |= input_.render_;
            SetLighting(rig, input_.active_light_, input_.light_guides_);
            input_.lighting_ = preview.lighting_;
            Invalidate();
        }
    });
    if (sample) {
        entries_.push_back({model_, extents_, {}, world.center_});
    } else {
        scene_->Remove(*model_);
    }
    light_pivot_            = std::make_shared<Nerion::Group>();
    pivot_                  = std::make_shared<Nerion::Group>();
    placement_subscription_ = events->Subscribe<PlaceOnBed>(
        [this](const PlaceOnBed& request) { GroundSelection(request); });
    restore_subscription_ = events->Subscribe<RestoreTransforms>(
        [this](const RestoreTransforms& change) { Restore(change); });
    copy_subscription_ = events->Subscribe<ReadSceneCopy>([this](const ReadSceneCopy& request) {
        const auto index = request.index_;
        if (index < 0 || std::size_t(index) >= entries_.size()) {
            return;
        }
        const auto& entry = entries_[index];
        auto pose = SaveTransform(index);
        ModelImport data;
        data.geometry_ = entry.source_geometry_;
        data.source_ = entry.source_;
        data.extents_ = entry.extents_;
        if (!data.geometry_) {
            // The bundled sample is a nested hierarchy, already baked by CageFor.
            auto cage = CageFor(index);
            auto version = cage ? EvaluateMesh(cage, {}) : nullptr;
            if (!version) {
                return;
            }
            data.geometry_ = version->display_;
            data.extents_ = version->size_;
            pose.child_ = pose.residual_;
        }
        if (data.geometry_) {
            request.accept_(std::move(data), pose);
        }
    });
    removal_subscription_ = events->Subscribe<ChangeRoots>(
        [this](const ChangeRoots& change) { ChangeObjects(change); });
    trim_subscription_    = events->Subscribe<TrimDocument>([this](const TrimDocument& change) {
        picker_.Reset();
        if (!change.count_) {
            ReleaseSelection();
        }
        while (entries_.size() > change.count_) {
            scene_->Remove(*entries_.back().root_);
            entries_.pop_back();
        }
        Invalidate();
    });
    BindKnife(events);
    cut_subscription_     = events->Subscribe<CutPreview>([this](const CutPreview& change) {
        if (input_.handle_tool_ == MeshHandle::LOOP_CUT && !input_.busy_) {
            input_.segments_ = change.count_;
            cut_center_      = change.centered_.value_or(cut_center_);
            RefreshLoop();
        }
    });
    matcap_subscription_  = events->Subscribe<MatcapPreview>([this](const MatcapPreview& preview) {
        if (input_.surface_) {
            ShowSurfaceMatcap(preview.index_ < 0 ? input_.surface_->view_.matcap_ : preview.index_);
            Invalidate();
        } else if (input_.matcap_ >= 0 && !brushing_) {
            ShowMatcap(preview.index_ < 0 ? input_.matcap_ : preview.index_);
        }
    });
    preview_subscription_ = events->Subscribe<PartPreview>([this](const PartPreview& update) {
        if (!input_.edit_ && !input_.brush_radius_) {
            return;
        }
        auto preview = input_;
        if (update.version_) {
            preview.objects_[input_.active_].version_ = update.version_;
            if (input_.handle_tool_ != MeshHandle::NONE) {
                preview.parts_ = update.selection_ ? *update.selection_ : PartIds{};
            }
        }
        UpdateTopology(preview);
        if (haft_ && haft_->Active() == Nerion::ControlHandle::NONE &&
            (!update.version_ || update.width_ > 0)) {
            const auto cage = CageFor(preview.active_);
            if (cage && HandleFrame(*cage, preview.parts_)) {
                handle_width_ = update.version_ ? update.width_ : 0.f;
                OrientHandle();
            }
        }
        Invalidate();
    });
    cage_subscription_    = events->Subscribe<ReadCage>([this](const ReadCage& read) {
        auto cage = read.pose_ && read.object_ >= 0 && size_t(read.object_) < entries_.size() &&
                            entries_[read.object_].version_
                           ? entries_[read.object_].version_->cage_
                           : CageFor(read.object_);
        if (cage && read.pose_) {
            const auto& entry = entries_[read.object_];
            auto saved = SaveTransform(read.object_);
            auto world = Nerion::Detail::LocalTransform(*entry.root_);
            if (read.authored_ && playback_) {
                const auto pose = playback_->Authored(read.object_, *entry.root_);
                std::copy_n(pose.begin(), 3, saved.position_.begin());
                std::copy_n(pose.begin() + 3, 3, saved.rotation_.begin());
                std::copy_n(pose.begin() + 6, 3, saved.scale_.begin());
                Nerion::Group original;
                original.position_.Set(pose[0], pose[1], pose[2]);
                original.rotation_.Set(pose[3], pose[4], pose[5]);
                original.scale_.Set(pose[6], pose[7], pose[8]);
                world = Nerion::Detail::LocalTransform(original);
            }
            read.pose_(saved, world * entry.residual_);
        }
        read.accept_(std::move(cage));
    });
    BindTransformer();
    BindPlayback(events);
    BindShadingEvents(events);
}

/**
 * @brief Keep the document and camera intact when importing another mesh.
 * @param data Successful import with centered display vertices.
 */
void DashboardRenderer::Install(const ModelImport& data) {
    Append(data);
    entries_.back().root_->position_.z_ = data.extents_[2] * .5f;
}

/**
 * @brief Insert centered geometry at the world origin, independent of the camera.
 * @param data Primitive in document units.
 */
void DashboardRenderer::Append(const ModelImport& data) {
    const auto root = NewRoot(data);
    scene_->Add(root);
    entries_.push_back({root, data.extents_, data.source_});
    entries_.back().source_geometry_ = data.geometry_;
    Invalidate();
}

/**
 * @brief Update one retained mesh without invalidating other scene resources.
 * @param index Current primitive index.
 * @param data Validated geometry and matching source.
 */
void DashboardRenderer::Rebuild(int index, const ModelImport& data) {
    if (index < 0 || index >= static_cast<int>(entries_.size()) || !data.geometry_) {
        return;
    }
    auto& entry = entries_[index];
    auto  mesh  = std::dynamic_pointer_cast<Nerion::Mesh>(entry.root_->Children().front());
    if (!mesh) {
        return;
    }
    entry.shading_.reset();
    mesh->SetGeometry(data.geometry_);
    entry.source_geometry_ = data.geometry_;
    entry.cage_.reset();
    entry.picks_.reset();
    entry.source_  = data.source_;
    entry.extents_ = data.extents_;
    picker_.Dirty(index);
    if (std::size_t(index) < input_.objects_.size()) {
        SyncShading(entry, std::size_t(index), input_);
    }
    if (model_ == pivot_) {
        AlignPivot();
    } else if (index == input_.active_) {
        extents_ = entry.extents_;
    }
    Invalidate();
    PublishTransform();
}

/**
 * @brief Composite handles after the outline, which runs after scene depth testing.
 * @param view Free viewport sharing one camera across rendering and input.
 */
void DashboardRenderer::ComposeLayers(UI::NerionView& view) const {
    /*
     * Each SceneView starts with a fresh depth attachment. Composite every
     * guide after the document's effects and outlines, even when no object
     * is selected. Only the Transformer depends on selection.
     */
    if (input_.TraceGuides()) {
        view.SetScene(scene_, camera_);
        guide_layer_->SetScene(helpers_, camera_);
        return;
    }
    guide_layer_->SetContent({});
    auto root = std::make_shared<Nerion::ViewGroup>();
    root->Add(Nerion::SceneView(scene_, camera_));
    root->Add(Nerion::SceneView(helpers_, camera_));
    view.SetContent(std::move(root));
}

/**
 * @brief Install a Z-up camera with independent mesh and floor visibility.
 * @param view GPU view owned by the current native host.
 * @param area Orthographic bounds in the fitted camera plane.
 * @param display Projection, mesh visibility and diagnostic framing for this view.
 * @param pose Free-camera orientation and distance relative to the fitted camera.
 */
void DashboardRenderer::Configure(
    UI::NerionView&         view,
    const SkRect&           area,
    const DashboardDisplay& display,
    const OrbitPose&        pose) {
    /*
     * Diagnostic images have fixed registration. Keep their original pose
     * and omit editor guides without modifying other windows' shared scene.
     */
    CancelPointer();
    const bool draft = Cutting() && camera_ && !knife_points_.empty();
    const auto previous = draft ? ClipTransform(knife_size_) : glm::mat4(1);
    if (!draft || display.framing_ != Framing::OBJECT) {
        ClearLoop();
    }
    std::shared_ptr<const Nerion::Scene> scene      = scene_;
    const bool                           freeView   = display.framing_ == Framing::OBJECT;
    auto                                 cameraPose = freeView ? pose : OrbitPose{};
    if (!freeView) {
        static const auto kRegistration = LoadWorld(true);
        scene                           = kRegistration.scene_;
        cameraPose.target_[2]           = kRegistration.registration_z_;
        camera_.reset();
        view_.reset();
    }
    const float weight = input_.edit_ ? display.perspective_weight_ : 1.f;
    const bool perspective = display.perspective_ && weight > .01f;
    const ViewProjection next{
        area, display.lens_, cameraPose.radius_, fit_, framed_depth_,
        perspective, display.hidden_, input_.TraceGuides(), weight};
    const bool retained = freeView && camera_ && next == projection_ && view_.lock().get() == &view;
    const auto install = [&](const std::shared_ptr<Nerion::Camera>& camera) {
        if (freeView) {
            if (!retained) {
                camera_     = camera;
                projection_ = next;
                view_ = std::static_pointer_cast<UI::NerionView>(view.weak_from_this().lock());
            }
            const auto  bounds = view.GetBounds();
            if (draft && (knife_size_ != SkSize::Make(bounds.width(), bounds.height()) || previous != ClipTransform(knife_size_))) {
                ClearLoop();
            }
            const auto& frame  = bounds.isEmpty() ? area : bounds;
            wire_size_         = SkSize::Make(frame.width(), frame.height());
            if (!bounds.isEmpty()) {
                wire_scale_ = bounds.width() / (area.width() * fit_ * cameraPose.radius_);
                wire_buffers_.SetScale(wire_scale_);
            }
            if (input_.finish_split_) {
                UpdateComparison(input_.finish_split_);
            }
            OrientHandle();
            if (input_.surface_ && input_.surface_->InBoolean()) {
                DrawBooleanAxes();
            }
            /*
             * A pan or orbit updates the UI-owned camera shared by both scene passes.
             * Keep the layers mounted and submit fresh matrices to Nerion. Replacing
             * the viewport or changing the projection still installs a new root.
             */
            if (!retained) {
                ComposeLayers(view);
            }
            if (retained || input_.trace_.output_samples_) {
                Invalidate();
            }
        } else {
            view.SetScene(scene, camera);
        }
    };
    const auto axes = BasisFor(cameraPose);
    if (freeView && grid_) {
        // Look along X at YZ, along Y at XZ, along Z at XY. Keep the world origin fixed.
        const bool align = (input_.edit_ && !perspective) ||
                           (input_.surface_ && !input_.surface_->work_.Locked());
        const bool yz = align && std::abs(axes.eye_[0]) > .999999f;
        const bool xz = align && std::abs(axes.eye_[1]) > .999999f;
        grid_->SetPlanes(!xz && !yz, xz, yz);
    }
    const auto place = [&](Nerion::Camera& camera, float distance) {
        if (freeView && !retained) {
            camera.layers_.Enable(kGridLayer);
            /*
             * Leave more room above the XY plane without moving the orbit
             * pivot. A negative tile origin shifts both projections down.
             */
            const double width  = area.width();
            const double height = area.height();
            camera.SetViewOffset(width, height, 0, -height * kViewDrop, width, height);
        }
        if (display.hidden_) {
            camera.layers_.Disable(kMeshLayer);
        }
        const auto eye = SphericalCamera::Position(cameraPose, distance);
        camera.position_.Set(eye[0], eye[1], eye[2]);
        camera.up_.Set(axes.up_[0], axes.up_[1], axes.up_[2]);
        camera.LookAt(cameraPose.target_[0], cameraPose.target_[1], cameraPose.target_[2]);
    };

    const float scale    = freeView ? fit_ : 1.f;
    const float orbit    = kEyeDistance * scale * cameraPose.radius_;
    const float distance = freeView && perspective
                               ? orbit / weight
                               : std::max({3500.f * scale, 1.05f * framed_depth_, orbit});
    if (retained) {
        place(*camera_, distance);
        install(camera_);
        return;
    }

    /*
     * Keep the full sensor width when the output aspect changes. Nerion stores the long
     * film dimension and takes a vertical field angle. Capture borrows this same camera.
     */
    if (freeView && perspective) {
        const float aspect    = area.width() / area.height();
        const float angle = ProjectionFov(display.lens_.Fov(aspect, true), weight);
        const float far       = std::max(8000.f * fit_, distance * 2.f);
        // Preserve foreground clearance while the eye moves back during a lens blend.
        const float nearPlane = std::max(kNearPlane * fit_ * cameraPose.radius_,
            distance - std::max({orbit, 3500.f * scale, 1.05f * framed_depth_}));
        auto        camera    = std::make_shared<Nerion::PerspectiveCamera>(angle, nearPlane, far);
        camera->SetFilmGauge(display.lens_.sensor_mm_ / std::min(1.f, aspect));
        place(*camera, distance);
        install(camera);
        return;
    }

    /*
     * Keep the floor inside the orthographic depth range as the hand pans.
     * Only the lens bounds determine magnification. Registered overlays keep
     * their original depth interval.
     */
    auto camera = std::make_shared<Nerion::OrthographicCamera>(
        area.left() * cameraPose.radius_ * scale,
        area.right() * cameraPose.radius_ * scale,
        area.bottom() * cameraPose.radius_ * scale,
        area.top() * cameraPose.radius_ * scale,
        kNearPlane * scale,
        freeView ? std::max(8000.f * scale, 2 * distance) : 2000.f);
    place(*camera, freeView ? distance : 800.f);
    install(camera);
}

namespace {
std::shared_ptr<const Nerion::Texture> CaptureTexture(int index) {
    if (index < 0 || index >= kSurfaceMatcaps) return {};
    static thread_local std::array<std::shared_ptr<const Nerion::Texture>, kSurfaceMatcaps> images;
    auto& image = images[index];
    if (!image) {
        try {
            if (index < int(kMatcaps.size())) {
                image = Nerion::Texture::Load(
                    FindAssets() / "matcap" / (std::string(kMatcaps[index]) + ".png"));
            } else {
                image = std::make_shared<Nerion::Texture>(
                    InspectionMap(index, 512), Nerion::TextureColorSpace::SRGB);
            }
        } catch (const std::exception& error) {
            std::cerr << "Cannot load viewport material " << index << ": " << error.what() << '\n';
        }
    }
    return image;
}
}

void DashboardRenderer::ShowMatcap(int index) {
    if (!scene_ || displayed_matcap_ == index) {
        return;
    }
    if (auto image = index < int(kMatcaps.size()) ? CaptureTexture(index) : nullptr) {
        Nerion::MeshMatcapMaterial material;
        material.matcap_ = image;
        material.side_ = Nerion::MaterialSide::DOUBLE;
        scene_->SetOverrideMaterial(Nerion::MeshMaterial(material));
    } else {
        scene_->ClearOverrideMaterial();
    }
    displayed_matcap_ = index;
    Invalidate();
}

// CAD overlays and the translucent Boolean operands must keep their own
// materials. Scope each temporary capture to the editable display mesh alone.
struct SurfaceMaterial {
    std::weak_ptr<Nerion::Mesh> mesh_;
    Nerion::MeshMaterial original_;

    explicit SurfaceMaterial(const std::shared_ptr<Nerion::Mesh>& mesh)
        : mesh_(mesh), original_(mesh->GetMaterial()) {}

    void Apply(const Nerion::MeshMaterial& material) const {
        if (auto mesh = mesh_.lock()) {
            mesh->GetMaterial() = material;
            if (!mesh->materials_.empty()) mesh->materials_.front() = material;
        }
    }

    ~SurfaceMaterial() { Apply(original_); }
};

void DashboardRenderer::ShowSurfaceMatcap(int index) {
    surface_material_.reset();
    if (!input_.surface_ || size_t(input_.active_) >= entries_.size()) return;
    const bool xray = input_.surface_->view_.xray_;
    if (index < 0 && !xray) return;
    const auto& root = entries_[input_.active_].root_;
    if (!root || root->Children().empty()) return;
    auto mesh = std::dynamic_pointer_cast<Nerion::Mesh>(root->Children().front());
    if (!mesh) return;
    auto display = mesh->GetMaterial();
    if (index >= 0) {
        if (auto image = CaptureTexture(index)) {
            Nerion::MeshMatcapMaterial material;
            material.matcap_ = std::move(image);
            material.side_ = Nerion::MaterialSide::DOUBLE;
            display = Nerion::MeshMaterial(material);
        }
    }
    if (xray) {
        display.transparent_ = true;
        display.opacity_ = .27f;
        display.depth_write_override_ = false;
    }
    surface_material_ = std::make_shared<SurfaceMaterial>(mesh);
    surface_material_->Apply(display);
}

}
