/**
 * @file renderer.h
 * @brief Retain one editable Nerion scene and its input projection per dashboard.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_RENDERER_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_RENDERER_H

#include "m.h"
#include "components/turbo-shape/sculpter/stroke/filter.h"
#include "../surface/gesture.h"
#include "object-picker.h"
#include "components/nerion/renderable/armature-guide.h"
#include "ruler.h"
#include "handle-motion.h"
#include "edit-scroll.h"
#include "light-motion.h"
#include "components/nerion/renderable/editor-control.h"
#include "wire-buffers.h"
#include "view-projection.h"
#include "app/sr3d/event/sculpt.h"
#include "brush-guides.h"
#include "app/sr3d/model/sculpt-dial.h"
#include "app/sr3d/event/object-removal.h"
#include "app/sr3d/event/place-on-bed.h"
#include "components/nerion/scene/geometry.h"
#include "app/sr3d/event/topology.h"
#include "components/turbo-shape/surface/operator/knife/face-plane.h"
#include "app/sr3d/historical/items/transform.h"
#include "app/sr3d/model/loader.h"
#include "app/sr3d/model/sculpt-catalog.h"
#include "app/sr3d/event/action.h"
#include "app/sr3d/event/camera.h"
#include "app/sr3d/event/transform.h"
#include "components/ui/view/controller/ext/nerion-view.h"
#include <array>
#include <glm/mat4x4.hpp>
#include <optional>
#include <chrono>

namespace XOS::Nerion {
class Group;
class Coordinate;
class LightGizmo;
class AmbientLight;
class Object3D;
class Transformer;
class Haft;
}

namespace XOS::Sr3d::Detail {
struct RenderRequest;
class CameraController;
class LoopPreview;
class PickMesh;
class PickView;
class XrayStyle;
class FinishStyle;
class ShadedSurface;
class ShadingQueue;

/**
 * @brief Own the model subtree, viewport camera and editor guides on the window UI thread.
 */
class DashboardRenderer final {
public:

    /**
     * @brief Load a private instance so selections and transforms never cross documents.
     * @param events Owning window's command channel, retained weakly.
     */
    explicit DashboardRenderer(const std::shared_ptr<WindowEvents>& events, bool sample = true);

    /**
     * @brief Install a fitted lens and retain it for ray casting and handle input.
     * @param view Destination on the UI thread.
     * @param area Bounds in the camera plane.
     * @param display Projection and overlay registration.
     * @param pose Current free camera.
     */
    void Configure(
        UI::NerionView&         view,
        const SkRect&           area,
        const DashboardDisplay& display,
        const OrbitPose&        pose);

    /**
     * @brief Synchronize selection without recreating the GPU viewport.
     * @param input Window-local editing state.
     */
    void SetInteraction(const ObjectInteraction& input);

    /** @brief Mount the shared editor pass above the progressive image in this dashboard. */
    [[nodiscard]] std::shared_ptr<UI::NerionView> GuideLayer() const {
        return guide_layer_;
    }

    /**
     * @brief Append imported geometry with its base on the print bed.
     * @param data Validated display geometry.
     */
    void Install(const ModelImport& data);
    /**
     * @brief Center a built-in mesh at the world origin.
     * @param data Built-in polygon buffers.
     */
    void Append(const ModelImport& data);
    /**
     * @brief Swap only the selected primitive buffers and keep its transform.
     * @param index Stable scene index.
     * @param data Newly triangulated polygons.
     */
    void Rebuild(int index, const ModelImport& data);

    /**
     * @brief Route a primary pointer to a handle or the visible model.
     * @param event Canvas-local sample after navigation has had first refusal.
     * @param size Logical canvas extent.
     * @return Whether the editor consumed the sample.
     */
    [[nodiscard]] bool DrawingProfile() const {
        return input_.surface_ && input_.surface_->Drawing() && input_.tool_ != ViewportTool::HAND;
    }
    [[nodiscard]] bool SurfacePressed() const noexcept {
        return input_.surface_ && surface_gesture_.press_.has_value();
    }
    [[nodiscard]] bool DraggingPole() const {
        return surface_gesture_.pole_index_ && surface_gesture_.press_;
    }
    [[nodiscard]] bool PlacingKnot() const {
        return input_.surface_ && input_.surface_->InsertingKnot() && input_.tool_ == ViewportTool::SELECT;
    }
    [[nodiscard]] bool BridgingCurve() const {
        return input_.surface_ && input_.surface_->op_.bridge_ && input_.tool_ == ViewportTool::SELECT;
    }
    bool ToggleStrokeReference();
    [[nodiscard]] std::optional<glm::dvec3> StrokeCursor(int axis) const { return surface_gesture_.StrokeCursor(axis); }
    [[nodiscard]] std::optional<PlaneFrame> CameraPlane() const;
    [[nodiscard]] std::optional<OrbitPose> WorkplanePose() const;
    [[nodiscard]] std::string SketchReadout() const;
    [[nodiscard]] std::array<std::string, 2> LineReadout() const;
    [[nodiscard]] Ruler::Hit MeasureHit(SkPoint point, SkSize size, bool snap,
                                       glm::dvec3* local = nullptr);
    [[nodiscard]] bool PickingExtrusion() const {
        return input_.surface_ && input_.surface_->PickingExtrusion() && input_.tool_ != ViewportTool::HAND;
    }
    bool SurfacePointer(const UI::PointerEvent& event, SkSize size);
    [[nodiscard]] const char* SurfaceHandleCursor() const;
    [[nodiscard]] std::optional<ContactDial> SurfaceDial(SkSize size) const;
    [[nodiscard]] SkRect SurfaceHandleBounds(SkSize size) const;
    [[nodiscard]] std::optional<SkPoint> SurfaceGrip(SkSize size) const;
    [[nodiscard]] std::optional<std::pair<SkPoint, std::string>>
    SurfaceDimension(SkSize size, SkRect obstacle) const;
    bool RigPointer(const UI::PointerEvent& event, SkSize size);
    bool RigKey(const UI::KeyEvent& key, SkSize size);
    void CancelRigTransform();
    bool Pointer(const UI::PointerEvent& event, SkSize size);

    /**
     * @brief Resolve cursor feedback from the same geometry used for grabbing a light.
     * @param point Logical pointer coordinates.
     * @param size Logical viewport dimensions.
     * @return Captured or hovered light control, if present.
     */
    [[nodiscard]] std::optional<LightFeedback> LightAt(SkPoint point, SkSize size) const;

    /** @brief Abort the active light transaction without changing tool or selection. */
    bool CancelLight();

    /** @brief Cast a world ray against visible document roots, excluding helpers. */
    [[nodiscard]] Ruler::Hit SurfaceHit(SkPoint point, SkSize size) const;
    /** @brief Reproject a world anchor after navigation or a lens change. */
    [[nodiscard]] std::optional<SkPoint> ProjectAnchor(const Ruler::Hit& point, SkSize size) const;
    /** @brief Give edge clicks and modified scroll precedence over camera input. */
    /** @brief Emit one local brush ray per sample to the window sculpt session. */
    bool SculptGesture(const UI::PointerEvent& event, SkSize size);

    [[nodiscard]] SkPoint BrushCenter(SkPoint raw) const {
        if (!brushing_) {
            return raw;
        }
        return twisting_ ? brush_anchor_ : brush_center_;
    }

    /** @brief Only a live twist owns the fixed dial on the canvas. */
    [[nodiscard]] SculptDial BrushDial() const noexcept {
        return brushing_ && twisting_ ? dial_ : SculptDial{};
    }

    [[nodiscard]] float PressureRadius() const {
        return BrushRadius() * (brushing_ && input_.pressure_radius_
                                    ? float(RadiusScale(input_.brush_index_, pressure_))
                                    : 1.f);
    }

    [[nodiscard]] bool Brushing() const noexcept {
        return brushing_;
    }

    /** @brief Contour is owned by the viewport for the duration of capture. */
    const MaskOutline& Contour() const noexcept {
        return contour_;
    }

    bool Shaping() const noexcept {
        return brushing_ ? contour_.shape_ != MaskShape::BRUSH
                         : input_.brush_index_ == 37 && input_.mask_shape_ != 0;
    }

    [[nodiscard]] BrushGuides Guides(SkPoint point, SkSize size);

    int BrushRadius() const {
        return input_.busy_ ? 0 : input_.brush_radius_;
    }

    /** @brief React to temporary input without disturbing capture or the active probe. */
    void SetBrushFeedback(int brush, bool pressure, bool inverse) {
        input_.brush_index_     = brush;
        input_.pressure_radius_ = pressure;
        input_.invert_          = inverse;
    }

    bool Smoothing() const {
        return input_.brush_index_ == 0;
    }

    /**
     * @brief Resolve the effective tool after temporary brush changes.
     * @return True when applying or removing a sculpt mask.
     */
    [[nodiscard]] bool Masking() const noexcept {
        return input_.brush_index_ == 37;
    }

    bool Inverted() const {
        return input_.invert_;
    }

    bool EdgeGesture(const UI::PointerEvent& event, SkSize size, CameraController& camera);

    /**
     * @brief Release an unfinished interaction when the input layer is replaced.
     */
    void Cancel();

    /**
     * @brief Compute the visible selection bounds independently of the current handle.
     * @param all Include every visible root instead of the current selection.
     * @return World minimum and maximum corners, or no value for an empty selection.
     */
    [[nodiscard]] std::optional<std::array<std::array<float, 3>, 2>> FrameBounds(bool all);

    /**
     * @brief Query the live rectangle without allocating or touching the scene.
     * @return Empty rectangle outside a box gesture.
     */
    using KnifeFeedback = std::function<void(const std::vector<glm::vec2>&,
                                           std::optional<glm::vec2>, int, std::optional<glm::vec2>)>;
    void SetKnifeFeedback(KnifeFeedback feedback) { knife_feedback_ = std::move(feedback); }
    [[nodiscard]] bool Cutting() const { return input_.edit_ && input_.handle_tool_ == MeshHandle::KNIFE; }

    [[nodiscard]] SkRect Marquee() const noexcept {
        return marquee_;
    }

    /**
     * @brief Publish the selected transform to the current inspector on the UI thread.
     */
    void PublishTransform() const;

private:

    /** @brief Pin a committed spatial index before the sculpt worker starts. */
    void AcquireProbe();

    /**
     * @brief Repaint the interactive layers, keeping valid path samples for guide-only changes.
     * @param sceneChanged Whether to invalidate the physical image.
     */
    void Invalidate(bool sceneChanged = true);

    /**
     * @brief Paint the controls above the model outline using the identical camera.
     * @param view Mounted free viewport.
     */
    void ComposeLayers(UI::NerionView& view) const;

    /**
     * @brief Bridge Nerion transaction stages to the per-window event bus.
     */
    void BindTransformer();
    /**
     * @brief Apply or finish a single numeric gesture on the selected root.
     * @param edit Scalar intent on the owning window bus.
     */
    void EditTransform(const TransformEdit& edit);

    /** @brief Clear requested channels on editable roots as one history item. */
    void ResetTransform(const TransformReset& request);
    /**
     * @brief Restore the exact original scalar if input is interrupted.
     */
    void CancelTransform();

    /**
     * @brief Separate the document pass from the editor overlay and its pick targets.
     */
    std::shared_ptr<Nerion::Scene>       scene_;
    std::shared_ptr<Nerion::Coordinate>  grid_;
    std::shared_ptr<Nerion::Object3D>    model_;
    std::shared_ptr<Nerion::Scene>       helpers_;
    /** @brief Shared logical extent for translation arrows and light handle avoidance. */
    static constexpr float kTransformRadius = 120.f;
    std::vector<std::shared_ptr<Nerion::LightGizmo>> light_guides_;
    std::shared_ptr<Nerion::AmbientLight> ambient_;
    /** @brief Synchronize only modified emitters and their editor representations. */
    void SetLighting(const Lighting& rig,int selected,bool guides);
    Subscriber::Subscription reference_preview_;
    Subscriber::Subscription light_preview_;
    Subscriber::Subscription finish_preview_;
    Subscriber::Subscription split_preview_;
    Subscriber::Subscription render_request_;
    /** @brief Temporarily suppress all editor annotations for one synchronous capture. */
    void Capture(const RenderRequest& request);
    /** @brief Project a comparison divider through the active camera. */
    void UpdateComparison(int position);
    /** @brief Replace only one surface while scrubbing, without re-uploading geometry. */
    void PreviewFinish(int object, const Finish& finish);
    /**
     * @brief Pick the frontmost symbol independently of its helper lines.
     * @param point Cursor in logical pixels.
     * @param size Viewport in logical pixels.
     * @return Hit metadata, or no value for an unoccupied pixel.
     */
    [[nodiscard]] std::optional<LightFeedback> PickLight(SkPoint point, SkSize size) const;
    /**
     * @brief Capture a visible lamp or an active grip before marquee and mesh picking.
     * @param event Pointer sample after navigation.
     * @param size Logical viewport dimensions.
     * @return Whether a lamp owns this gesture.
     */
    bool DragLight(const UI::PointerEvent& event, SkSize size);
    /**
     * @brief Present only for a single captured helper in this dashboard.
     */
    std::optional<LightMotion> light_motion_;

    /** @brief Retain Transformer capture while a preview replaces the physical light. */
    std::shared_ptr<Nerion::Group> light_pivot_;
    /** @brief Original document pose throughout a single translation. */
    std::optional<Lamp> light_start_;
    /**
     * @brief Project native translation onto the lamp's fixed target.
     * @param stage Current native transaction boundary.
     */
    void TransformLight(Nerion::EditorControl::Stage stage);
    /**
     * @brief Synchronize the inspector, renderer and one optional history edit.
     * @param index Captured light index.
     * @param original Press-time lamp.
     * @param lamp Current result.
     * @param commit True only on pointer release.
     */
    void PublishLight(int index, const Lamp& original, const Lamp& lamp, bool commit);
    std::shared_ptr<Nerion::Transformer> transformer_;
    /**
     * @brief Actual free-view lens including the off-center projection.
     */
    ViewProjection                  projection_;
    std::shared_ptr<Nerion::Camera> camera_;
    std::weak_ptr<UI::NerionView>   view_;
    std::shared_ptr<UI::NerionView> guide_layer_;
    /**
     * @brief Press origin survives captured motion but never a tool or lens change.
     */
    std::optional<SkPoint> press_;
    ObjectInteraction      input_;
    void SyncRig(const ObjectInteraction& input);
    std::shared_ptr<Nerion::ArmatureGuide> armature_;
    Nerion::BoneControl::Hit rig_hit_;
    glm::vec2 rig_start_{}, rig_last_{};
    glm::vec3 rig_anchor_{};
    bool rig_drag_=false,rig_moved_=false;
    // Keep the input basis fixed while the worker publishes updated bones.
    Nerion::BoneControl rig_original_;
    Nerion::BoneControl::Tool rig_tool_ = Nerion::BoneControl::Tool::MOVE;
    bool rig_modal_ = false, rig_local_ = false;
    std::optional<glm::vec2> rig_cursor_;
    std::string rig_number_;
    int rig_tween_ = 0;
    glm::vec2 rig_pointer_{}, rig_delta_{};
    bool rig_trackball_ = false;
    bool rig_box_ = false, rig_add_ = false, rig_box_ready_ = false;
    void TransformRig(const Nerion::Detail::CameraViewport& view, glm::vec2 p, bool precise, bool snap);
    /**
     * @brief Selection gesture in logical canvas units, captured at pointer down.
     */
    SkRect      marquee_  = SkRect::MakeEmpty();
    bool        box_      = false;
    bool        brushing_ = false;
    MaskOutline contour_;
    MaskCamera  mask_camera_;
    /**
     * @brief Window-local pen filter. Each contact starts a fresh path.
     */
    TS::Sculpter::StrokeFilter brush_filter_;
    SkPoint     brush_center_{};
    SkPoint     brush_anchor_{};
    SculptDial  dial_;
    bool        twisting_     = false;
    bool        dial_inverse_ = false;
    SculptProbe probe_;
    float       pressure_ = 1.f;
    bool        toggle_   = false;

    /**
     * @brief Test projected bounds once on release.
     * @param size Canvas size in logical pixels.
     * @return Eligible indices whose projected box center falls inside the marquee.
     */
    [[nodiscard]] std::vector<int> BoxHits(SkSize size) const;
    /**
     * @brief Refresh modified world bounds immediately before a synchronous gesture query.
     * @return The cache owned by this dashboard.
     */
    [[nodiscard]] ObjectPicker& Picker() const;
    mutable ObjectPicker picker_;
    /**
     * @brief Keep dimensions in the original import frame and publish no scene pointers.
     */
    std::array<float, 3> extents_{};

    /**
     * @brief Original unmodified polygons and fitted camera scale.
     */
    struct Entry {
        std::shared_ptr<Nerion::Object3D> root_;
        std::array<float, 3>              extents_;
        std::shared_ptr<const TS::Soup>   source_;
        /**
         * @brief Local box center and affine remainder after nonuniform world scaling.
         */
        glm::vec3 center_{};
        glm::mat4 residual_{1};
        /** @brief Keep the original hierarchy intact for undo and the latest evaluated version. */
        std::shared_ptr<const Cage>        cage_;
        std::shared_ptr<const MeshVersion> version_;
        std::shared_ptr<Nerion::Object3D>  original_;
        std::shared_ptr<const Cage>        resolved_;
        glm::vec3                          initial_center_{};
        std::array<float, 3>               initial_size_{};
        /** @brief Local indices are discarded with the edited geometry revision. */
        std::shared_ptr<PickMesh>  picks_;
        std::shared_ptr<XrayStyle> xray_;
        std::shared_ptr<FinishStyle> finish_;
        /** @brief Temporary normal buffers contain no document topology. */
        std::shared_ptr<ShadedSurface> shading_;
        /** @brief Retain the unshaded import buffer for independent scene instances. */
        std::shared_ptr<const Nerion::Geometry> source_geometry_;
        /**
         * @brief Compute world bounds from cached local extents without decoding vertices.
         * @return Minimum and maximum corners.
         */
        [[nodiscard]] std::array<glm::vec3, 2> Bounds() const;
        /**
         * @brief Resolve the center and projected half extent in a single transform.
         * @return The outer root and its world-space bounds.
         */
        [[nodiscard]] PickBox WorldBox() const;
    };

    /** @brief Publish only complete evaluation batches on the dashboard's UI sequence. */
    void BindShadingEvents(const std::shared_ptr<WindowEvents>& events);
    void SyncShading(Entry& entry, std::size_t index, const ObjectInteraction& input);
    bool Shade(Entry& entry, int angle, bool selected, bool dragging = false);
    std::shared_ptr<ShadingQueue> shading_queue_;
    Subscriber::Subscription shading_preview_;
    Subscriber::Subscription shading_ready_;

    friend struct DetachedRoots;
    /** @brief Release live selection references before any root indices are shifted. */
    void                     ReleaseSelection();
    void                     ChangeObjects(const ChangeRoots& change);
    Subscriber::Subscription removal_subscription_, copy_subscription_;
    std::vector<Entry>       entries_;
    Subscriber::Subscription cage_subscription_;
    void BindPlayback(const std::shared_ptr<WindowEvents>& bus);
    void BindRigPlayback(const std::shared_ptr<WindowEvents>& bus);
    void SeekRigs(double seconds);
    void ResetRigs();
    std::shared_ptr<class RigPlayback> rig_playback_;
    std::shared_ptr<int> rig_epoch_;
    Subscriber::Subscription rig_sample_;
    Subscriber::Subscription read_motion_, seek_motion_, preview_visibility_;
    std::shared_ptr<class Playback> playback_;
    /** @brief Apply a view-only material without modifying mesh resources. */
    void                     ShowMatcap(int index);
    void ShowSurfaceMatcap(int index);
    std::shared_ptr<struct SurfaceMaterial> surface_material_;
    int                      displayed_matcap_ = -1;
    Subscriber::Subscription matcap_subscription_;
    Subscriber::Subscription preview_subscription_;
    /**
     * @brief Refresh the existing rail from inspector, wheel or modifier changes.
     */
    Subscriber::Subscription       cut_subscription_;
    std::shared_ptr<Nerion::Group> part_pivot_;
    /** @brief Active extrude or inset handle in the final helper pass. */
    // Shared only with this viewport's handle callback, which may outlive its owner.
    std::shared_ptr<bool>         face_individual_ = std::make_shared<bool>(false);
    std::shared_ptr<Nerion::Haft> haft_;
    std::shared_ptr<Nerion::Haft> reverse_haft_;
    glm::vec3 reverse_origin_{};
    glm::vec3 LeverAxis(glm::vec3 origin) const;
    /** @brief Place one draggable handle on the selected polygon region. */
    bool PrepareHandle();
    SurfaceGesture surface_gesture_;
    SurfacePick HitSurfacePart(glm::vec2 cursor, SkSize size);
    void DrawSurface();
    void DrawBooleanAxes();
    std::weak_ptr<Nerion::Object3D> boolean_axes_;
    void DrawProfile();
    std::weak_ptr<Nerion::Object3D> profile_overlay_;
    void SurfaceHandle();
    /** @brief Resolve the origin and axis against the latest successful selection. */
    bool  HandleFrame(const Cage& cage, const PartIds& parts);
    float handle_width_ = 0;
    float vertex_limit_ = 0;
    /** @brief Reproject the one-dimensional control for head-on camera poses. */
    void      OrientHandle();
    bool      SurfaceHandleHover(SkSize size);
    glm::vec3 handle_origin_{};
    glm::vec3 handle_axis_{};
    /**
     * @brief Attach a selection-local proxy to the transform handles.
     * @return Whether the vertex set is transformable.
     */
    bool                              PrepareParts();
    std::shared_ptr<Nerion::Object3D> wire_;

    /**
     * @brief Active edit cage and current logical points per world unit.
     */
    WireBuffers wire_buffers_;
    float       wire_scale_ = 1.f;
    SkSize      wire_size_{};

    /**
     * @brief Attach camera-independent marker batches to the current edit cage.
     * @param input Active cage domain and current selection, including live previews.
     */
    void RefreshMarkers(const ObjectInteraction& input);
    /**
     * @brief Return the original or edited polygons for one object.
     * @param index Document index.
     * @return Object-local control points and polygon rings.
     */
    std::shared_ptr<const Cage> CageFor(int index);
    /**
     * @brief Synchronize evaluated display meshes and their editable overlays.
     * @param input Desired document state.
     * @return True if a display mesh was swapped.
     */
    bool UpdateTopology(const ObjectInteraction& input);

    /**
     * @brief Attach a repair tint only to its verified candidate mesh.
     * @param input Snapshot after the effective display geometry has been installed.
     */
    void UpdateRepairOverlay(const ObjectInteraction& input);

    /**
     * @brief Release the preview layer before dropping its report or document root.
     */
    void ClearRepairOverlay();

    /**
     * @brief Preview-only graphics shared across original and result comparisons.
     */
    std::shared_ptr<Nerion::Group> repair_overlay_;

    /**
     * @brief Own temporary geometry only while the current document reviews a reconstruction.
     */
    std::shared_ptr<class RemeshLayer> remesh_layer_;
    /** @brief Which side of the comparison owns the attached materials. */
    bool repair_original_ = false;

    /**
     * @brief Test polygon components in the actual displayed camera.
     * @param size Viewport size in points.
     * @return Ordered unique component ids.
     */
    PartIds HitParts(SkSize size);
    /** @brief Get the index belonging to this immutable scene entry. */
    std::shared_ptr<PickMesh> IndexFor(int index);
    /** @brief Shared off-axis camera for projected masks and edit picking. */
    glm::mat4 ClipTransform(SkSize size) const;
    /** @brief Capture the active lens and visible scene instances for a component query. */
    std::shared_ptr<PickView> Picking(SkSize size, const ObjectInteraction& input);
    /** @brief Hold Ctrl presses only up to the rotation threshold. */
    std::optional<UI::PointerEvent> control_press_;

    /**
     * @brief Precision drag state, valid only during an accepted helper capture.
     */
    HandleMotion                          handle_motion_;
    std::chrono::steady_clock::time_point edge_click_;
    std::uint64_t                         edge_id_ = 0;
    SkPoint                               edge_position_{};
    /** @brief Cache projected ring candidates only while the cut tool is active. */
    /** @brief Fixed screen-space points belong to this view only. */
    std::vector<glm::vec2> knife_points_;
    KnifeFeedback knife_feedback_;
    std::optional<glm::vec2> knife_cursor_;
    int knife_snap_ = 0;
    bool knife_drag_ = false;
    glm::vec2 knife_press_{};
    std::optional<TS::Surface::KnifeOps::FacePlane> knife_plane_;
    SkSize knife_size_{};
    Subscriber::Subscription knife_subscription_;
    void BindKnife(const std::shared_ptr<WindowEvents>& events);
    void KnifePointer(SkPoint cursor, SkSize size, bool place, bool release);
    void DrawKnife(std::optional<glm::vec2> cursor);
    std::shared_ptr<LoopPreview>      loop_;
    std::shared_ptr<Nerion::Object3D> preview_lines_;
    std::optional<SkPoint>            cut_cursor_;
    bool                              cut_pressed_      = false;
    bool                              cut_center_       = false;
    EditScroll                        edit_scroll_;
    int                               visible_cuts_ = 0;
    void                              ClearLoop();
    void PreviewLoop(SkPoint cursor, SkSize size, bool centered, bool commit);
    void RefreshLoop();
    void DrawLoop(std::vector<Nerion::LineSegment> segments);
    /**
     * @brief Unparented world-space handle, never inserted into the pickable scene.
     */
    std::shared_ptr<Nerion::Object3D> pivot_;

    /**
     * @brief Capture immutable member transforms for one shared-pivot gesture.
     */
    struct Member {
        int                                  index_;
        TransformSnapshot                    before_;
        glm::mat4                            local_;
        glm::mat4                            residual_;
        std::optional<std::array<float, 16>> child_;
    };

    std::vector<Member> members_;
    glm::vec3           origin_{};

    /**
     * @brief Recalculate a world-aligned proxy using the current selection union.
     */
    void AlignPivot();
    /**
     * @brief Save selected transforms once at the start of a gesture.
     */
    void BeginGroup();
    /**
     * @brief Apply the same pivot-relative delta to the captured selection.
     * @param phase Preview, commit or exact rollback.
     */
    void ApplyGroup(TransformChanged::Phase phase);
    /**
     * @brief End canvas capture without rolling back unrelated numeric input.
     */
    void  CancelPointer();
    float fit_ = 1;
    /** @brief Preserve the full depth of an end-on selection at any orthographic zoom. */
    float                       framed_depth_ = 0;
    std::weak_ptr<WindowEvents> events_;

    /**
     * @brief Preserve the original scalar in renderer units for lossless rollback.
     */
    struct NumericGesture {
        TransformEdit::Property property_;
        int                     axis_;
        float                   original_;
        TransformSnapshot       before_;
    };

    std::optional<NumericGesture> numeric_;
    Subscriber::Subscription      edit_subscription_;
    Subscriber::Subscription      reset_subscription_;
    Subscriber::Subscription      restore_subscription_;
    Subscriber::Subscription      placement_subscription_;
    Subscriber::Subscription      trim_subscription_;
    /**
     * @brief Retain only the selected participants of a committed gesture.
     */
    std::vector<SavedTransform> initial_;
    /**
     * @brief Save exact local data without retaining renderer pointers.
     * @return Current selected transforms in document order.
     */
    [[nodiscard]] SavedTransform              SaveTransform(int index) const;
    [[nodiscard]] std::vector<SavedTransform> SaveTransforms() const;
    /**
     * @brief Append at most one history item when a gesture ends.
     * @param phase Preview, commit or cancellation.
     */
    void EndHistory(TransformChanged::Phase phase);
    /**
     * @brief Restore one atomic object or group edit.
     * @param change Window-local saved transforms.
     */
    void Restore(const RestoreTransforms& change);
    /**
     * @brief Place the selection and record one history item.
     * @param request Group or per-part placement policy.
     */
    void GroundSelection(const PlaceOnBed& request);
};

}

#endif
