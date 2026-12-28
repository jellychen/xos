/**
 * @file c.h
 * @brief Coordinate the Aio document, native window and modal navigation.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_AIO_C_H
#define APP_SR3D_COMPONENTS_ACT_AIO_C_H

#include "m.h"
#include "mirror-draft.h"
#include "../../module/base/preview-peek.h"
#include "app/sr3d/event/surface-ready.h"
#include "app/sr3d/event/surface-pick.h"
#include "app/sr3d/model/rig-editor.h"
#include "app/sr3d/event/scene-request.h"
#include "stroke-queue.h"
#include "app/sr3d/event/tabs.h"
#include "app/sr3d/model/sculpt-cache.h"
#include "app/sr3d/event/geometry-ready.h"
#include "app/sr3d/event/sculpt.h"
#include "app/sr3d/event/topology.h"
#include "app/sr3d/historical/history.h"
#include "app/sr3d/historical/items/workspace.h"
#include "app/sr3d/historical/items/camera.h"
#include "app/sr3d/historical/items/document.h"
#include "app/sr3d/historical/items/transform.h"
#include <variant>
#include <thread>
#include <future>
#include <deque>
#include "common/thread/task-ticket.h"
#include "app/sr3d/model/text-spec.h"
#include "common/thread/task-runner.h"
#include "v.h"
#include "components/ui/ui.h"

namespace XOS::Nerion {
class TraceCache;
}

namespace XOS::Sr3d::Detail {

/**
 * @brief One movable document, including its renderer, pending work and undo stack.
 */
class AioController final {
public:

    ~AioController();

    /** @brief Bind a new document to its first host without starting a nested event loop. */
    void Initialize(
        UI::Application&                        app,
        const UI::WindowOptions&                options,
        const std::shared_ptr<UI::ElementHost>& host,
        bool                                    sample);
    bool Shortcut(const UI::KeyEvent& key);
    void CancelShortcut();
    /**
     * @brief Release a temporary comparison on key up or focus loss.
     * @return Whether the release restored the candidate.
     */
    bool EndPreviewPeek();

    void SetHistoryLimit(std::size_t count) {
        history_.SetLimit(count);
        NotifyHistory();
    }

private:
    void PickSurface(const SurfacePick& hit, bool canvas = true);
    void SurfaceAction(Command command, int value);
    bool SurfaceKey(const UI::KeyEvent& key);
    void EvaluateSurface();
    void FinishSurface(const SurfaceReady& result);
    std::jthread surface_worker_;
    bool surface_running_{};

    /**
     * @brief Deliver a UI event to its window or document model.
     * @param command Intent from a native control.
     * @param value Choice index or numeric delta.
     */
    void Handle(Command command, int value = 0);
    /**
     * @brief Document state independent of host lifetime.
     */
    AioModel model_;
    /** @brief Last confirmed catalog member for this owner, independent of document history. */
    int font_index_ = -1;
    /** @brief Debounce editor input and ignore replies superseded by a newer draft. */
    void TextAction(Command command, int value);
    void GenerateText(TextSpec spec, std::shared_ptr<const MeshVersion> previous);
    void AcceptText(
        const std::shared_ptr<const MeshVersion>& previous,
        std::shared_ptr<const MeshVersion>        result);
    /** @brief A serial draft never mutates the published document or renderer. */
    void RigAction(Command command, int value);
    void SubmitRig(RigRequest request);
    void PumpRig();
    void ExitRig(std::shared_ptr<const RigView> applied = {});
    bool RigShortcut(const UI::KeyEvent& key);
    std::shared_ptr<RigEditor> rig_editor_;
    std::shared_ptr<const Cage> rig_source_;
    ObjectIds rig_selection_;
    int rig_active_ = -1;
    std::shared_ptr<int> rig_lifetime_;
    std::deque<RigRequest> rig_requests_;
    Common::TaskTicket rig_tick_;
    bool rig_pending_=false;
    std::unique_ptr<Common::TaskRunner> text_worker_;
    Common::TaskTicket                  text_delay_;
    std::shared_ptr<int>                text_request_;
    std::weak_ptr<UI::ElementGroup>     text_panel_;
    TextSpec                            text_draft_;
    bool                                adding_text_ = false;
    /** @brief Snapshot the finished mesh if a save or export immediately follows typing. */
    std::optional<Command> after_text_;

    /**
     * @brief A single document timeline shared by this window's modules.
     */
    using Change = std::variant<DocumentItem, TransformItem, CameraItem, PaneItem, LanguageItem>;
    History<Change> history_;
    bool            replaying_ = false;
    /**
     * @brief Publish current button availability.
     */
    void NotifyHistory();
    /**
     * @brief Record a nonempty gesture and clear its abandoned redo branch.
     * @param change One transaction.
     */
    void Record(Change change, bool content = false);
    /**
     * @brief Normalize transient UI state and remember a document edit.
     * @param before Previous snapshot.
     * @param inserted Optional source retained for repeatable imports.
     * @param removal Detached roots retained for a deletion.
     * @param placement Exact pose of an inserted sibling, if different from the default.
     */
    void Remember(
        State                                 before,
        std::optional<ModelImport>            inserted  = {},
        std::shared_ptr<ObjectRemoval>        removal   = {},
        std::shared_ptr<const SavedTransform> placement = {});
    /** @brief Remove the complete eligible selection as one transaction. */
    void DeleteSelection();
    /** @brief Resolve stable row IDs against the owning document and commit one history item. */
    std::shared_ptr<const struct SceneClipboard> scene_clipboard_;
    void ManageScene(const SceneRequest& request);
    /**
     * @brief Apply one entry while suppressing recursive history posts.
     * @param redo Move forward through an undone operation.
     */
    void Replay(bool redo);
    /**
     * @brief Present a filtered native chooser for this window.
     * @param command Model or reference image action.
     */
    void ChooseImport(Command command);
    /** @brief Snapshot the model buffers and transform through the document bus. */
    [[nodiscard]] Project Snapshot(bool single = false, bool visible = false) const;
    void                  Review(Command command);
    /**
     * @brief Route non-document settings and preview commands from the remesh cell.
     * @param command Requested setting or preview operation.
     * @param value Numeric value encoded by the action publisher.
     */
    void RemeshAction(Command command, int value);
    /**
     * @brief Start one bounded, cancellable reconstruction for this document.
     * @param state Updated snapshot to submit and publish to the view.
     */
    void StartRemesh(State& state);
    /** @brief Start a background solid conversion, or invalidate the running ticket. */
    void ConvertSolid(bool cancel);
    /** @brief Hold only the immutable input while its worker owns a ticket. */
    std::shared_ptr<const MeshVersion> converting_source_;
    void                  ReceiveGeometry(const GeometryReady& change);
    /**
     * @brief Place a verified repair beside its hidden source in one undoable edit.
     */
    void ApplyRepairCopy();
    // A close is armed only once the user has chosen a destination for this save.
    enum class AfterSave {
        KEEP,
        CLOSE_TAB,
        CLOSE_WINDOW
    };
    AfterSave after_save_ = AfterSave::KEEP;
    void      ChooseFinishMap();
    /**
     * @brief Assign the first packaged lighting map to a new document without recording an edit.
     */
    void InitializeEnvironment();

    /**
     * @brief Request a local environment image from the desktop file picker.
     */
    void ChoosePanorama();

    /**
     * @brief Filter a panorama on the document worker before replacing the current map.
     * @param path Local image path, empty for a bundled map.
     * @param preset Catalog index or -1 for a local file.
     */
    void LoadPanorama(const std::filesystem::path& path, int preset);
    void      ChooseProject(Command command, AfterSave after = AfterSave::KEEP);
    void
    ProjectFile(Command command, std::filesystem::path path, AfterSave after = AfterSave::KEEP);
    /**
     * @brief Replace the active document after validating all loaded rows.
     * @param project Document rows with their saved transforms.
     * @param lighting Scene lights and environment.
     * @param tree Validated scene hierarchy.
     * @param simulation Saved world settings.
     * @param camera Saved lens and projection.
     * @return True after installing the complete scene and clearing prior history.
     */
    bool InstallProject(
        const Project&      project,
        const Lighting&     lighting,
        const SceneOutline& tree,
        const Simulation&   simulation,
        ProjectCamera       camera);
    void                  MarkChanged();
    std::filesystem::path project_path_;
    std::filesystem::path recovery_path_;
    Common::TaskTicket    backup_ticket_;
    Common::TaskTicket    status_ticket_;
    std::atomic_bool      backup_busy_{false};
    std::jthread          backup_worker_;
    void                  ScheduleBackup();
    /**
     * @brief Decode a file without blocking the render loop.
     * @param path Confirmed local file.
     * @param image Decode the source as a reference image.
     */
    void LoadFile(std::filesystem::path path, bool image);
    /**
     * @brief Deliver imports only to the originating document.
     */
    std::weak_ptr<WindowEvents> events_;

    /**
     * @brief Retain acceleration across stills of this document only.
     */
    std::shared_ptr<Nerion::TraceCache> trace_cache_;
    /**
     * @brief At most one decoder per document.
     */
    std::jthread loader_;
    /** @brief A single captured stroke owns the worker until release or cancellation. */
    std::shared_ptr<StrokeQueue> stroke_;
    /** @brief Keep later pen-down events distinct while a previous stroke is publishing. */
    std::deque<std::shared_ptr<StrokeQueue>> waiting_strokes_;
    void                                     StartStroke(std::shared_ptr<StrokeQueue> samples);
    void                                     AdvanceStroke();

    /**
     * @brief Display deferred settings without changing the active worker's document version.
     */
    void PresentBrush();

    /**
     * @brief Resolve shortcuts against the settings currently visible in this window.
     * @return Borrowed settings, valid until the next command or stroke completion.
     */
    [[nodiscard]] const State& BrushState() const noexcept {
        return brush_draft_ ? brush_draft_->Get() : model_.Get();
    }

    /**
     * @brief Allocated only for parameter edits made while the last pen-up is committing.
     */
    std::unique_ptr<AioModel> brush_draft_;

    void                                     SculptPointer(const SculptInput& input);
    void                                     ReceiveSculpt(const SculptFrame& frame);
    /** @brief Precompute dense surface queries without blocking input or touching the UI. */
    void                         PrepareSculpt();
    std::shared_ptr<SculptCache> sculpt_cache_ = std::make_shared<SculptCache>();
    /**
     * @brief Gate access by probes and subsequent workers during preparation or rollback.
     */
    std::shared_future<void> prepared_;
    /**
     * @brief Completion of the active stroke, transferred to prepared_ only on cancellation.
     */
    std::future<void>            stroke_done_;
    std::jthread                 preparation_worker_;
    /**
     * @brief Invalidate an object reconstruction without waiting for the solver.
     */
    std::stop_source             remesh_stop_;
    std::jthread                 mesh_worker_;
    std::shared_ptr<const Cage>  edit_source_;
    std::uint64_t                mesh_ticket_{};
    /** @brief One running job and one replaceable request bound mirror work during scrubbing. */
    std::optional<MirrorDraft> mirror_;
    std::optional<MirrorFrame> mirror_next_;
    std::jthread               mirror_worker_;
    std::uint64_t              mirror_sequence_{};
    bool                       mirror_running_ = false;
    [[nodiscard]] bool HandleMirror(Command command, int value);
    void RequestMirror(std::optional<PartDrag> drag = {});
    void StartMirror();
    void ReceiveMirror(const MirrorFrame& frame);
    void FinishMirror(bool apply);
    /**
     * @brief Last domain requested while a mesh operation still owns the component ids.
     */
    std::optional<Command> pending_domain_;
    /**
     * @brief Switch selection tools and remap the current selection as one history entry.
     * @param command Component domain or handle activation.
     * @param value Handle kind, or zero for a domain change.
     * @param cage Newly committed topology, or null to query the displayed object.
     */
    bool ApplyEditTool(Command command, int value, std::shared_ptr<const Cage> cage = {});

    /** @brief Coalesce pointer changes while evaluating the previous display surface. */
    bool                    part_active_{};
    bool                    part_running_{};
    bool                    part_commit_{};
    std::optional<PartDrag> pending_drag_;
    std::optional<PartDrag> face_preview_;
    /** @brief Preserve a released edge width until confirmation or cancellation. */
    std::optional<PartDrag> profile_;
    /** @brief Latest released candidate. Reuse its exact geometry and selection on Apply. */
    std::optional<MeshReady> profile_result_;
    int                      profile_segments_ = 1;
    /** @brief Separate frame updates from tool-specific commit policy. */
    void OnHandle(PartDrag drag);
    /** @brief Finalize the last accepted edge width at the currently shown resolution. */
    void AcceptProfile();
    /**
     * @brief Start, coalesce or cancel an absolute selection deformation.
     * @param drag Immutable control source, matrix and transaction phase.
     */
    void DragParts(const PartDrag& drag);
    /**
     * @brief Discard stale previews and recover the unmodified object.
     */
    void CancelParts();
    /**
     * @brief Evaluate one independent candidate on the window's worker.
     * @param source Immutable input topology.
     * @param request Operation context.
     * @param drag Optional transformation of the selected components.
     */
    void RunMesh(
        std::shared_ptr<const Cage> source,
        MeshRequest                 request,
        std::optional<PartDrag>     drag = {});
    /**
     * @brief Start a geometry transaction on immutable source polygons.
     * @param command Action or absolute preview level.
     * @param value Operator index or level.
     */
    void EditMesh(Command command, int value);
    /** @brief Dispatch a channel edit or a resolution change to the mesh worker. */
    void UpdateSculptSurface(Command command, int value);
    /**
     * @brief Apply the result of an isolated operation.
     * @param result Completed mesh or rejected operation.
     * @param refresh Refresh chrome immediately unless the stroke has ordered follow-up edits.
     */
    void FinishMesh(const MeshReady& result, bool refresh = true);
    /**
     * @brief Insert the copied face patch at the source pose in one history step.
     * @param result Evaluated local patch and generation of this request.
     */
    void FinishExtraction(const MeshReady& result);
    /** @brief Evaluate the active view's complete knife path in one transaction. */
    void CommitKnife();
    /**
     * @brief Change the current component selection.
     * @param pick Sorted component ids and modifier.
     */
    void PickParts(const PartPick& pick);

    /**
     * @brief Only the currently active simulation may advance to the next pass.
     */
    Common::TaskTicket mesh_busy_ticket_;
    Common::TaskTicket scan_ticket_;

    /**
     * @brief Replace the cancellable task for the current inspection stage.
     */
    void SchedulePass();
    /**
     * @brief Retained root for one application loop.
     */
    std::shared_ptr<AioView> view_;
    /**
     * @brief Attached GPU window and event dispatch.
     */
    std::shared_ptr<UI::ElementHost> host_;
    /**
     * @brief Borrowed during Run, null outside the event loop.
     */
    UI::Application* app_ = nullptr;
    /**
     * @brief Backend preferences for child dialogs.
     */
    UI::WindowOptions options_;
    /**
     * @brief Retry a different backend only after startup failure.
     */
    friend class AioWindows;

    /** @brief Read the same localized title for the tab, window and export proposal. */
    [[nodiscard]] std::string DocumentTitle() const;
    std::vector<Subscriber::Subscription> subscriptions_;
    TabId                                 id_{};
    std::string                           alias_;
    /** @brief Only restore comparisons temporarily initiated by this window. */
    PreviewPeek     preview_peek_;
    /** @brief Ignore autorepeat until release or loss of keyboard focus. */
    bool            remove_down_ = false;
    bool            xray_down_   = false;
    bool            previous_brush_down_ = false;
    bool            mask_down_   = false;
    bool            solo_down_   = false;
    bool            invert_down_ = false;
    ViewportPreview tab_preview_;
    int             blank_number_{};
};

}

#endif
