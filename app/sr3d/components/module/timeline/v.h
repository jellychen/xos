/** @file v.h
 *  @brief Retained transport, ruler and virtualized key editor for one document.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_TIMELINE_V_H
#define APP_SR3D_COMPONENTS_MODULE_TIMELINE_V_H
#include "../base/state.h"
#include "rig-sheet.h"
#include "app/sr3d/event/window.h"
#include "app/sr3d/event/timeline.h"
#include "components/ui/view/base/element.h"
#include <chrono>
#include <optional>

namespace XOS::Sr3d::Detail {
struct TransformItem;

class Timeline final : public UI::Element {
public:

    explicit Timeline(const std::shared_ptr<WindowEvents>& events, std::function<void()> pin = {});
    /** @brief Return the remaining viewport above the timeline. */
    SkRect Arrange(const SkRect& area, const State& state);
    void   Synchronize(const State& state);
    bool   Shortcut(const UI::KeyEvent& key);
    bool   RigShortcut(const UI::KeyEvent& key);
    bool   RigSelection(RigOp op);
    void   Stop();
    void   TogglePreview();
    void   TryDrop();
    void   ToggleBake();
    void   RecordKeys(TransformItem& item, State& next);
    void   ObserveBake(std::function<void(int)> observer);
    void   RestorePreview();
    void   RefreshPreview();
    void   ObservePhysics(std::function<void(PreviewStatus)> observer);
    void   ObserveDrop(std::function<void(const DropTrace&)> observer);

private:

    friend class TimelineTest;
    std::optional<RigSheet> sheet_;
    bool over_rig_ = false;
    void OnPointerEnter() noexcept override {over_rig_=true;}
    using Clock = UI::Window::Clock;
    using KeyId = std::pair<int, int>;
    enum class View {
        SUMMARY,
        TRACKS,
        CURVES
    };
    enum class Target {
        NONE,
        RESIZE,
        VIEW,
        FRAME,
        INSERT,
        PHYSICS,
        AUTO_KEY,
        EASING,
        SCALE_LEFT,
        SCALE_RIGHT,
        FIRST,
        PREVIOUS,
        BACK,
        PLAY,
        NEXT,
        LAST,
        START,
        END,
        FOLD,
        MODE,
        FPS,
        LOOP,
        PROPERTY,
        AXIS_X,
        AXIS_Y,
        AXIS_Z,
        ERASE,
        RULER,
        KEY,
        PAN,
        NAV_LEFT,
        NAV_RIGHT,
        NAV_PAN,
        BEZIER,
        LINK,
        LOCK,
        MUTE,
        VALUE,
        TANGENT_LEFT,
        TANGENT_RIGHT,
        BOX
    };
    // One full key lane fits between the ruler and the view navigator.
    static constexpr float kBar = 26, kRows = 48, kRow = 22, kNavigator = 14;
    static constexpr float kCompact = kRows + kRow + kNavigator;
    static constexpr float kMinSpan = 8;

    bool             OnPointer(const UI::PointerEvent& event) override;
    bool             OnFrame(Clock::time_point now) override;
    void             OnDraw(SkCanvas& canvas, const SkRect& bounds) override;
    bool             OnKeyInput(const UI::KeyEvent& key) override;
    bool             OnTextInput(const UI::TextInputEvent& event) override;
    void             OnPointerLeave() noexcept override;
    std::string_view Hint() const;
    void             Feedback(Target hover, bool press = false);
    void             SetHeight(float height, bool animate);
    void             Resize(float height);
    void             ChangeView(View view);
    void             Seek(int frame, float subframe = 0);
    void             SampleFrame();
    void             NotifyPreview();
    void             AdvanceBake();
    void             CommitRange();
    void             ResizeDomain();
    bool             NumberInput(const UI::KeyEvent& key);
    void             OnFocusChanged(bool focused) override;
    void             CycleEasing();
    void             Duplicate();
    Easing           TrackEasing() const;
    std::string_view EasingLabel() const;
    void             DragKeys(float x, float y, bool snap);
    bool             EdgeScroll(Clock::time_point now);
    bool             SelectionBounds(int& low, int& high) const;
    int              Moved(int f) const;
    bool             MovableKey(int i) const;

    bool IsKeyDrag(Target t) const {
        return t == Target::KEY || t == Target::SCALE_LEFT || t == Target::SCALE_RIGHT;
    }

    void                   AdvanceDrop(Clock::time_point now);
    void                   SampleDrop(int tick, float fraction = 0, float weight = 1);
    void                   ClearDrop();
    void                   FinishDrop();
    void                   ResetSample();
    void                   Play(int direction);
    void                   Insert();
    void                   Commit(bool erase, int copyStep = 0);
    void                   RefreshGraph();
    void                   FocusAxis(int j);
    int                    Channel() const;
    int                    PointFrame() const;
    float                  UnitScale() const;
    bool                   AxisLocked() const;
    bool                   AxisMuted(int axis) const;
    float                  OpenHeight() const;
    void                   RevealChannel(int frame = -1);
    const ScalarCurve&     Curve(int axis) const;
    KeyId                  CurveHit(float x, float y, float radius) const;
    Easing                 SegmentMode() const;
    void                   SetInterpolation(Easing mode, bool both);
    void                   ToggleAxis(bool lock);
    void                   SetValue(float value);
    void                   ApplyGraph(std::shared_ptr<MotionCurves> graph);
    std::optional<SkPoint> HandlePos(bool incoming) const;
    void                   DragHandle(bool incoming, float x, float y, bool shift);
    void                   CommitHandle();

    bool IsHandle(Target t) const {
        return t == Target::TANGENT_LEFT || t == Target::TANGENT_RIGHT;
    }

    void   Click(Target target);
    Target Hit(float x, float y) const;

    float PhysicsLeft() const {
        return Summary() || folded_ ? 108.f : 172.f;
    }

    bool ShowPhysics(float width) const {
#ifdef NXR_HAS_JOLT
        return PhysicsLeft() + 64 <= width / 2 - 64;
#else
        return false;
#endif
    }

    float PhysicsWidth(float w) const {
        // Collapse the label before hiding the automatic recording indicator.
        return PhysicsLeft() + 64 + 24 <= w / 2 - 60 ? 60.f : 24.f;
    }

    float AutoLeft(float w) const {
        return PhysicsLeft() + (ShowPhysics(w) ? PhysicsWidth(w) + 4 : 0);
    }

    bool ShowAuto(float w) const {
        return AutoLeft(w) + 24 <= w / 2 - 60;
    }

    float Left() const;
    float X(float frame) const;
    float TimeWidth() const;
    float OverviewX(float frame) const;
    float LaneBottom() const;
    float SummaryY() const;
    int   NearestKey(float x, float y, float radius, bool all) const;
    int   ScrubFrame(float x, bool snap) const;
    bool  CanMoveKeys(int shift) const;
    void  CancelGesture();
    void  NavigatorDrag(float dx);
    void  SetWindow(float left, float span, bool smooth);
    void  Fit(bool selection);
    void  AdvanceZoom(Clock::time_point now);

    static bool Navigator(Target target) {
        return target == Target::NAV_LEFT || target == Target::NAV_RIGHT ||
               target == Target::NAV_PAN;
    }

    float Y(int row) const;
    int   Frame(float x) const;
    int   Row(float y) const;

    bool Summary() const {
        return view_ == View::SUMMARY;
    }

    const MotionKeys&                     Keys(int index) const;
    void                                  Zoom(float x, float amount, bool smooth = false);
    void                                  Range();
    float                                 CurveY(float value) const;
    int                                   CurveAxis(float x, float y) const;
    std::weak_ptr<WindowEvents>           events_;
    Subscriber::Subscription              transform_;
    std::function<void()>                 pin_;
    bool                                  pinned_ = false, has_motion_ = false;
    Simulation                            simulation_;
    std::function<void(PreviewStatus)>    observer_;
    std::function<void(const DropTrace&)> drop_observer_;
    DropTrace                             trace_;
    int                                   baking_ = -1;
    MotionKeys                            capture_;
    std::function<void(int)>              bake_observer_;
    int                                   extent_ = kDefaultEnd, last_key_ = 0;
    bool                                  auto_key_ = false;
    Target                                editing_  = Target::NONE;
    std::string                           digits_;
    int                                   anchor_ = -1, stretch_ = -1, snapped_ = -1;
    bool                                  free_drag_ = false;
    float                                 drift_ = 0, pan_speed_ = 0;
    Clock::time_point                     drag_time_{}, pan_time_{};
    DropCurve                             older_;
    PreviewStatus                         status_  = PreviewStatus::IDLE;
    bool                                  sampled_ = false, refresh_ = false, failed_ = false;
    int                                   trial_ = -1, drop_tick_ = 0;
    Clock::time_point                     drop_start_{};
    ScenePages<SceneObject>               objects_;
    std::vector<int>                      rows_;
    ObjectIds                             selected_;
    std::set<KeyId>                       chosen_;
    std::array<bool, kLastFrame + 1>      marks_{}, selected_marks_{};
    bool                                  insertable_ = false;
    int                                   active_     = -1;
    int                                   start_ = 0, end_ = kDefaultEnd, frame_ = 0, fps_ = 24;
    int                                   direction_ = 0, origin_ = 0, property_ = 0, axis_ = -1;
    std::shared_ptr<const MotionCurves>   graph_;
    std::optional<ScalarCurve>            draft_;
    enum class Constraint {
        FREE,
        TIME,
        VALUE
    };
    Constraint        constraint_ = Constraint::FREE;
    Clock::time_point key_click_{};
    KeyId             last_click_{-1, -1};
    int               focus_axis_ = -1;
    bool              linked_     = false;
    int               solo_       = -1;
    float             subframe_   = 0;
    float             prepared_   = 1;
    int               presented_  = 0;
    bool              blocked_    = false;
    bool              zooming_    = false;
    float             zoom_left_ = 0, zoom_span_ = kDefaultEnd;
    float             goal_left_ = 0, goal_span_ = kDefaultEnd;
    Clock::time_point zoom_start_{}, nav_click_{};
    float             nav_click_x_ = 0, nav_grab_left_ = 0;
    float             initial_span_ = kDefaultEnd, initial_expanded_ = 150;
    View              initial_view_   = View::SUMMARY;
    bool              initial_folded_ = false;
    bool              loop_ = true, ready_ = false, animate_ = true;
    bool              folded_ = false, transitioning_ = false, space_down_ = false;
    // Keep the user's fold/track height separate from the workspace slide.
    bool                                       mounted_ = false, shown_ = false, sliding_ = false;
    float                                      reveal_ = 1, reveal_from_ = 1;
    Clock::time_point                          slide_start_{};
    float                                      height_ = kCompact, expanded_ = 150, limit_ = 300;
    float                                      from_ = 0, to_ = 0;
    float                                      span_ = kDefaultEnd, left_ = 0, scroll_ = 0;
    float                                      low_ = 0, high_ = 1, dy_ = 0;
    int                                        delta_ = 0, initial_ = 0;
    float                                      initial_left_ = 0;
    std::array<float, size_t(Target::BOX) + 1> heat_{};
    Clock::time_point                          highlight_{}, pulse_{}, hover_since_{};
    float                                      hint_alpha_   = 0;
    Target                                     pulse_target_ = Target::NONE;
    float                                      progress_     = 1.f;
    Target                                     pressed_ = Target::NONE, hover_ = Target::NONE;
    SkPoint                                    down_{}, cursor_{};
    Clock::time_point                          start_time_{}, transition_{};
    View                                       view_ = View::SUMMARY;
};
}
#endif
