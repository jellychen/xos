/**
 * @file v.h
 * @brief Keep the hierarchy independent of scrolling properties.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCENE_TREE_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCENE_TREE_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "app/sr3d/event/action.h"
#include "app/sr3d/event/scene-request.h"
#include "app/sr3d/event/scene-changed.h"
#include "app/sr3d/event/scene-focus.h"
#include "components/ui/view/controller/container/list-view.h"
#include "components/ui/view/controller/basic/text-field.h"

#include <optional>

namespace XOS::Sr3d::Detail {

/** @brief The restored sample retains a read-only original beside its repaired copy. */
[[nodiscard]] inline bool ShowRepairSource(const State& state) {
    return state.mode_ == Mode::OBJECT && state.filter_ != 2 && state.repaired_ &&
           state.filename_.empty() && state.SampleRoot();
}

/** @brief Natural height of the tree before a user resize. */
[[nodiscard]] float SceneHeight(const State& state);

/**
 * @brief Keep the hierarchy independent of scrolling properties.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node SceneTree(const State& state, const Dispatch& send);

/** @brief Make a value snapshot for the document bus, with no renderer resources. */
[[nodiscard]] SceneChanged DescribeScene(const State& state);

/** @brief Retained virtual outline. Owns gestures and focus, never document geometry. */
class SceneTreeView final : public UI::ElementGroup {
public:

    explicit SceneTreeView(const std::shared_ptr<WindowEvents>& events);
    /** @brief Move the persistent viewport into a refreshed inspector. */
    void Mount(UI::ElementGroup& workspace);

    /**
     * @brief Rebind only realized rows, preserving selection and scroll position.
     */
    void RefreshAppearance() {
        list_->RefreshItems(0, visible_.size());
    }

    /** @brief Publish changed metadata or answer an explicit read request. */
    void Synchronize(const State& state, bool force = false, const State* before = nullptr);

    /**
     * @brief Advance active tree gestures and disclosure on the native frame clock.
     * @param now Monotonic time of this presentation frame.
     * @return True while the tree needs another frame.
     */
    bool OnFrame(UI::Window::Clock::time_point now) override;

private:

    using Clock = UI::Window::Clock;
    using Kind  = SceneRequest::Kind;
    std::shared_ptr<WindowEvents> events_;
    Dispatch                      send_;
    Subscriber::Subscription      changed_, focus_;
    std::shared_ptr<UI::ListView> list_;
    std::weak_ptr<UI::Element>    collection_;
    /** @brief Retain only the outgoing root SVG across inspector replacement. */
    std::shared_ptr<UI::Element>   root_arrow_;
    std::shared_ptr<UI::TextField> editor_;
    std::shared_ptr<UI::Element>   marker_, ghost_;
    SceneChanged                   model_;
    std::vector<int>               visible_, object_rows_;
    /** @brief Per-visible-row continuation bits, refreshed only for hierarchy changes. */
    std::vector<std::uint64_t> rails_;

    /**
     * @brief One expandable interval. The live list keeps the remaining rows virtual.
     */
    struct Fold {
        /**
         * @brief Stable parent identity, first child slot and number of logical children.
         * A zero identity denotes the entire collection.
         */
        SceneId id_{};
        int     first_{}, count_{};

        /**
         * @brief Displayed and starting fractions, gap in points, direction and clock origin.
         */
        float             fraction_{}, from_{}, gap_{};
        bool              opening_{};
        Clock::time_point start_{};

        /**
         * @brief At most one viewport of full-size children inside the animated clip.
         */
        std::shared_ptr<UI::ElementGroup> strip_;

        /**
         * @brief Body and optional chevron of each staged row, excluding its vertical rails.
         */
        std::vector<std::pair<std::shared_ptr<UI::Element>, std::shared_ptr<UI::Element>>> ink_;
    };

    /**
     * @brief Empty between gestures, with no retained preview or frame work.
     */
    std::optional<Fold> fold_;

    /**
     * @brief Recognize a single disclosure and resume a reversal at its painted position.
     * @param scene Incoming immutable document projection.
     */
    void PrepareFold(const SceneChanged& scene);

    /**
     * @brief Stage only descendants that can enter the viewport.
     */
    void StageChildren();

    /**
     * @brief Synchronize the clip, following siblings and automatic inspector size.
     */
    void DisplayFold();

    /**
     * @brief Restore ordinary virtualization immediately after a gesture or interruption.
     */
    void FinishFold();

    /**
     * @brief Map a recycled slot around the temporarily detached child interval.
     * @param index Slot in the compact list.
     * @return Index in the current logical projection.
     */
    [[nodiscard]] int LogicalRow(int index) const;

    /**
     * @brief Install or update the compact list without replacing its scroll state.
     */
    void RefreshList();

    std::string                             locale_;
    bool                                    metadata_update_{};
    std::vector<std::weak_ptr<UI::Element>> displaced_;
    float                                   chip_width_{};
    int                                     subtree_depth_{};
    SceneId                                 landing_{};
    float                                   landing_offset_{};
    void                                    ShiftNeighbors(int gap);
    void                                    Land();
    std::set<SceneId>                       selection_, moving_;
    std::vector<bool>                       blocked_;
    bool                                    chip_above_{};
    SceneId   anchor_{}, cursor_{}, pressed_{}, previous_{}, editing_{}, target_{}, hovered_{};
    SceneId   pending_{};
    int       drop_ = -1;
    SceneDrop placement_{};
    bool      dragging_{}, valid_{}, refocus_{}, edit_next_{}, extend_{}, toggle_{};
    Clock::time_point click_{}, start_{}, tick_{}, dwell_{};
    SkPoint           down_{}, point_{};
    double            from_{}, destination_{};
    bool              scrolling_{};
    float             width_{};
    std::set<SceneId> opened_;
    void              Action(int row, Kind kind);
    void              Present(const SceneChanged& scene);
    void              Rebuild();
    void              BindRow(UI::Element& view, std::size_t index);
    int               Locate(SceneId id) const;
    int               Hit(float y) const;
    const SceneRow&   RowAt(int i) const;
    void              Select(int index, bool extend, bool toggle);
    void              Reveal(SceneId id, bool edit = false);
    void              ScrollPending();
    void              Edit(int index);
    void              Commit(bool accept, bool refocus = false);
    void              BeginDrag();
    void              Track();
    void              StopDrag(bool commit);
    void              ShowDrop();
    void              OnLayout() override;
    bool OnContextMenu(SkPoint point) override;
    void OpenMenu(int index, SkPoint point);
    bool              OnPointer(const UI::PointerEvent& event) override;
    /** @brief Handle physical shortcuts and native editing commands on the focused row. */
    bool OnKeyInput(const UI::KeyEvent& key) override;
    bool OnTextInput(const UI::TextInputEvent& event) override;
};
}
#endif
