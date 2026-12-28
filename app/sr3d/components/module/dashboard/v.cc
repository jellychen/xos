/**
 * @file v.cc
 * @brief Host the persistent renderer underneath the replaceable slots.
 */

#include "v.h"
#include "../surface/contact-dial-paint.h"
#include "app/sr3d/event/lens-edit.h"
#include "../label/v.h"
#include "app/sr3d/event/transform.h"
#include "common/format/format.h"
#include "app/sr3d/event/frame-view.h"
#include "app/sr3d/event/light-frame.h"
#include "app/sr3d/event/light-placement.h"
#include "light-hint/v.h"
#include "finding-marker/v.h"
#include "inspection-frame.h"
#include "../dashboard-trace/v.h"
#include "app/sr3d/event/brush-preview.h"
#include "app/sr3d/event/sculpt.h"
#include "app/sr3d/model/sculpt-tip.h"
#include "app/sr3d/event/viewport-preview.h"
#include "app/sr3d/event/primitive.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"
#include "include/effects/SkDashPathEffect.h"
#include "../layout/v.h"
#include "../scene-layer/v.h"
#include "renderer.h"
#include "framing.h"
#include "../layout/registration.h"
#include <iostream>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Paint selection feedback independently of the GPU scene and pointer routing.
 */
class Marquee final : public UI::Element {
public:

    /**
     * @brief Overlay the canvas without taking layout space.
     */
    Marquee() {
        SetSize("100%", "100%");
        SetAttribute("position", "absolute");
    }

    /**
     * @brief Change only the selection overlay while dragging.
     * @param rect Sorted pointer bounds, empty after cancellation or release.
     */
    void Present(SkRect rect) {
        if (rect_ != rect) {
            rect_ = rect;
            Invalidate();
        }
    }

    void ShowDial(std::optional<ContactDial> dial) {
        if (dial != contact_) {
            contact_ = dial;
            Invalidate();
        }
    }

    /**
     * @brief Invalidate only the passive overlay as the cursor moves.
     * @param start Projected start.
     * @param end Projected endpoint if a surface was hit.
     * @param pending Whether the second point is still being positioned.
     * @param badge Readout exclusion area for very small viewports.
     */
    void
    Anchors(std::optional<SkPoint> start, std::optional<SkPoint> end, bool pending, SkRect badge) {
        if (start != start_ || end != end_ || pending_ != pending || badge_ != badge) {
            badge_   = badge;
            start_   = start;
            end_     = end;
            pending_ = pending;
            Invalidate();
        }
    }

    /** @brief Present the exact through-selection path above the scene. */
    void Shape(const MaskOutline& contour) {
        if (contour.points_.size() < 2) {
            if (!path_.isEmpty()) {
                path_ = {};
                Invalidate();
            }
            return;
        }
        const auto    start = contour.points_.front(), end = contour.points_.back();
        const auto    rect = SkRect::MakeLTRB(start.x, start.y, end.x, end.y).makeSorted();
        SkPathBuilder path;
        if (contour.shape_ == MaskShape::LASSO) {
            path.setFillType(SkPathFillType::kEvenOdd);
            path.moveTo(start.x, start.y);
            for (const auto p : contour.points_) {
                path.lineTo(p.x, p.y);
            }
            path.close();
        } else if (contour.shape_ == MaskShape::ELLIPSE) {
            path.addOval(rect);
        } else {
            path.addRect(rect);
        }
        path_     = path.detach();
        subtract_ = contour.subtract_;
        Invalidate();
    }

    /**
     * @brief Keep a stationary pen visible across an inspector or mesh refresh.
     * @param input Replacement canvas hit area.
     * @param renderer Current tool and symmetry projection.
     * @param size Visible canvas in logical coordinates.
     */
    void Bind(UI::Element& input, DashboardRenderer& renderer, SkSize size) {
        input_ = input.weak_from_this();
        renderer.SetKnifeFeedback([weak = weak_from_this()](const auto& points, auto tip, int snap, auto center) {
            if (auto layer = std::static_pointer_cast<Marquee>(weak.lock())) {
                if (points.empty() && layer->knife_.empty() && !tip && !layer->knife_tip_) return;
                layer->knife_ = points;
                layer->knife_snap_ = snap;
                layer->knife_center_ = center;
                layer->knife_tip_ = tip;
                layer->Invalidate();
            }
        });
        Present({});
        Shape({});
        Hover(renderer, size, dragging_ ? SkPoint{-1, -1} : hover_);
    }

    /**
     * @brief Restore a stationary pointer after closing the dial or changing mask shape.
     * @param renderer Latest brush and camera state.
     * @param size Viewport extent in logical pixels.
     * @param cursor Last contact relative to this canvas, negative outside it.
     */
    void Hover(DashboardRenderer& renderer, SkSize size, SkPoint cursor) {
        if (!renderer.BrushRadius() || !SkRect::MakeSize(size).contains(cursor.x(), cursor.y())) {
            Brush({}, 0, false);
            return;
        }
        if (renderer.Shaping()) {
            Brush({}, 0, false, cursor);
            return;
        }
        Brush(
            cursor,
            renderer.PressureRadius(),
            renderer.Inverted(),
            cursor,
            renderer.Guides(cursor, size),
            false,
            renderer.Smoothing(),
            {},
            renderer.Masking());
    }

    /** @brief Release the hidden native cursor immediately, even without another move. */
    void ReleaseBrush(std::string_view cursor) {
        if (auto input = input_.lock()) {
            input->SetCursorStyle(cursor);
        }
        Shape({});
        Brush({}, 0, false);
    }

    /**
     * @brief Refresh modifiers without moving an active stroke or its reflected copies.
     * @param renderer Latest brush state, including temporary smoothing.
     * @param size Current canvas extent.
     */
    void Feedback(DashboardRenderer& renderer, SkSize size) {
        if (!renderer.Brushing() && (renderer.Shaping() || radius_ <= 0)) {
            Hover(renderer, size, hover_);
            return;
        }
        if (radius_ <= 0) {
            return;
        }
        const auto radius = renderer.PressureRadius();
        for (size_t i = 0; i < guides_.count_; ++i) {
            guides_.circles_[i].z *= radius / radius_;
        }
        radius_  = radius;
        smooth_  = renderer.Smoothing();
        inverse_ = renderer.Inverted();
        mask_    = renderer.Masking();
        Invalidate();
    }

    void Tip(int index,int falloff) {
        if (index < 0 || size_t(index)>=kBrushes.size() ||
            (index==tip_index_ && falloff==tip_falloff_)) return;
        tip_index_=index;
        tip_falloff_=falloff;
        tip_=SculptTip::For(kBrushes[index],falloff);
        angle_=0;
        Invalidate();
    }

    /** @brief Render a one-pixel brush outline independent of mesh evaluation. */
    void Brush(
        SkPoint     point,
        float       radius,
        bool        invert,
        SkPoint     cursor   = {-1, -1},
        BrushGuides guides   = {},
        bool        dragging = false,
        bool        smooth   = false,
        SculptDial  dial     = {},
        bool        mask     = false) {
        hover_ = cursor;
        if (tip_.follows_ && dragging_ && dragging && SkPoint::Distance(point,center_) > .5f) {
            angle_ = std::atan2(point.y()-center_.y(),point.x()-center_.x()) * 180.f /
                     std::numbers::pi_v<float>;
        }
        if (!dragging) angle_=0;
        if (dial_ != dial || smooth != smooth_ || mask != mask_ || radius_ != radius ||
            guides_ != guides || dragging_ != dragging ||
            (radius && (center_ != point || cursor_ != cursor || inverse_ != invert))) {
            dial_     = dial;
            mask_     = mask;
            smooth_   = smooth;
            radius_   = radius;
            center_   = point;
            cursor_   = cursor;
            guides_   = guides;
            inverse_  = invert;
            dragging_ = dragging;
            Invalidate();
        }
    }

private:

    std::vector<glm::vec2> knife_;
    std::optional<glm::vec2> knife_tip_;
    std::optional<glm::vec2> knife_center_;
    int knife_snap_ = 0;

    /** @brief Screen-space stroke independent of mesh depth and scene redraws. */
    void PaintKnife(SkCanvas& canvas) const {
        if (knife_.empty() && !knife_tip_) return;
        SkPaint pen;
        pen.setAntiAlias(true);
        pen.setStrokeCap(SkPaint::kRound_Cap);
        const auto line = [&](glm::vec2 a, glm::vec2 b, bool preview) {
            static constexpr float dash[] = {5, 4};
            static const auto pattern = SkDashPathEffect::Make({dash, 2}, 0);
            pen.setPathEffect(preview ? pattern : nullptr);
            pen.setColor(0x99101114);
            pen.setStrokeWidth(3.5f);
            canvas.drawLine(a.x, a.y, b.x, b.y, pen);
            pen.setColor(0xffffce48);
            pen.setStrokeWidth(1.5f);
            canvas.drawLine(a.x, a.y, b.x, b.y, pen);
            pen.setPathEffect(nullptr);
        };
        const bool closed = knife_.size() > 3 && knife_.front() == knife_.back();
        for (size_t i = 1; i < knife_.size(); ++i) line(knife_[i-1], knife_[i], false);
        if (knife_center_) {
            const auto p = *knife_center_;
            if (knife_tip_) line(p, *knife_tip_, true);
            pen.setColor(0xffffffff);
            pen.setStrokeWidth(1.5f);
            canvas.drawLine(p.x - 4, p.y, p.x + 4, p.y, pen);
            canvas.drawLine(p.x, p.y - 4, p.x, p.y + 4, pen);
        } else if (knife_tip_ && !closed && !knife_.empty()) {
            line(knife_.back(), *knife_tip_, true);
        }
        if (knife_tip_ && knife_snap_) {
            const auto p = *knife_tip_;
            pen.setStyle(SkPaint::kStroke_Style);
            for (bool border : {true, false}) {
                pen.setColor(border ? 0xcc101115 : 0xff65efb5);
                pen.setStrokeWidth(border ? 4 : 2);
                if (knife_snap_ == 1) canvas.drawCircle(p.x, p.y, 6, pen);
                else canvas.drawRect(SkRect::MakeXYWH(p.x - 4, p.y - 4, 8, 8), pen);
            }
            pen.setStyle(SkPaint::kFill_Style);
        }
        if (knife_center_) return;
        for (auto p : knife_) {
            pen.setColor(0xff202126);
            canvas.drawCircle(p.x, p.y, 4, pen);
            pen.setColor(0xffffce48);
            canvas.drawCircle(p.x, p.y, 2.75f, pen);
        }
        if (closed || (knife_.size() >= 3 && knife_tip_ && *knife_tip_ == knife_.front())) {
            pen.setStyle(SkPaint::kStroke_Style);
            pen.setColor(0xff65efb5);
            pen.setStrokeWidth(2);
            canvas.drawCircle(knife_[0].x, knife_[0].y, 7, pen);
        }
    }

    std::optional<ContactDial> contact_;
    std::weak_ptr<UI::Element> input_;
    float                      radius_ = 0;
    SkPoint                    center_{};
    SkPoint                    cursor_{};
    /**
     * @brief A projected mask temporarily hides the outline but keeps the pen location.
     */
    SkPoint                    hover_{-1, -1};
    BrushGuides                guides_;
    SculptTip tip_;
    int tip_index_=-1,tip_falloff_=-1;
    float angle_=0;
    void Outline(SkCanvas& canvas,SkPoint center,float radius,const SkPaint& pen,bool inner=false) const {
        const float scale=inner?tip_.half_:1.f;
        if (inner && (scale*radius<3 || (1.f-scale)*radius<2)) return;
        if (tip_.rim_==1) {
            canvas.drawCircle(center, radius*scale, pen);
            return;
        }
        const float h=radius*scale,w=h*tip_.aspect_;
        const float rim=radius*std::max(0.f,tip_.rim_+scale-1.f);
        canvas.save();
        canvas.translate(center.x(),center.y());
        if (tip_.follows_) canvas.rotate(angle_);
        canvas.drawRoundRect(SkRect::MakeLTRB(-w,-h,w,h),rim*tip_.aspect_,rim,pen);
        canvas.restore();
    }
    SculptDial                 dial_;
    bool                       smooth_   = false;
    bool                       inverse_  = false;
    bool                       mask_     = false;

    /**
     * @brief Match the primary and mirrored guides to the effective stroke.
     * @param reflected Use a lower luminance for a symmetry copy.
     * @return Outline color in ARGB.
     */
    [[nodiscard]] SkColor RingColor(bool reflected = false) const noexcept {
        if (smooth_) {
            return reflected ? 0xff64a997 : 0xffa4e6d3;
        }
        if (inverse_) {
            return reflected ? 0xffb86b3a : 0xffffa26a;
        }
        if (mask_) {
            return reflected ? 0xffb89848 : 0xffffd36e;
        }
        return reflected ? 0xff477eb7 : 0xff91c8ff;
    }

    bool                       dragging_ = false;
    SkRect                     badge_    = SkRect::MakeEmpty();
    std::optional<SkPoint>     start_;
    std::optional<SkPoint>     end_;
    bool                       pending_ = false;

    /**
     * @brief Contrast the measurement against both white clay and a dark grid.
     * @param canvas Native overlay surface.
     * @param bounds Current canvas clip.
     */
    void DrawRuler(SkCanvas& canvas, const SkRect& bounds) const {
        canvas.save();
        canvas.clipRect(bounds);
        SkPaint paint;
        paint.setAntiAlias(true);
        if (!badge_.isEmpty()) {
            canvas.clipRect(badge_, SkClipOp::kDifference);
        }
        if (end_) {
            if (pending_) {
                constexpr float pattern[] = {5, 3};
                paint.setPathEffect(SkDashPathEffect::Make(pattern, 0));
            }
            paint.setColor(0xbd10141b);
            paint.setStrokeWidth(3.5f);
            canvas.drawLine(*start_, *end_, paint);
            paint.setColor(0xfff2f7ff);
            paint.setStrokeWidth(1.5f);
            canvas.drawLine(*start_, *end_, paint);
            paint.setPathEffect(nullptr);
        }
        for (const auto& point : {start_, end_}) {
            if (point) {
                paint.setColor(0x70000000);
                canvas.drawCircle(*point, 5.5f, paint);
                paint.setColor(SK_ColorWHITE);
                canvas.drawCircle(*point, 4.5f, paint);
                paint.setColor(0xff2879e0);
                canvas.drawCircle(*point, 3.f, paint);
            }
        }
        canvas.restore();
    }

    /**
     * @brief Show angular travel on the inner rim without covering the working surface.
     * @param canvas Overlay in logical pixels, independent of mesh publication.
     */
    void DrawDial(SkCanvas& canvas) const {
        if (!dial_.Start() || smooth_ || radius_ < 12.f) {
            return;
        }
        constexpr double degrees = 180. / std::numbers::pi;
        const float radius = radius_ - 4.f;
        const auto rim = SkRect::MakeLTRB(
            center_.x() - radius, center_.y() - radius,
            center_.x() + radius, center_.y() + radius);
        const auto start = *dial_.Start();
        const auto sweep = dial_.Sweep();
        const auto marker = [&](double angle) {
            return center_ + SkPoint::Make(
                                 float(radius * std::cos(angle)), -float(radius * std::sin(angle)));
        };
        SkPaint pen;
        pen.setAntiAlias(true);
        pen.setStrokeCap(SkPaint::kRound_Cap);
        pen.setStyle(SkPaint::kStroke_Style);
        // Keep a slim dark edge visible on bright clay and a bright core on dark MatCaps.
        for (const bool shadow : {true, false}) {
            pen.setColor(shadow ? 0x92101922 : RingColor());
            pen.setStrokeWidth(shadow ? 3.5f : 1.75f);
            canvas.drawArc(rim, float(-start * degrees),
                           float(std::clamp(-sweep * degrees, -360., 360.)), false, pen);
        }
        pen.setStyle(SkPaint::kFill_Style);
        pen.setColor(0xff192030);
        canvas.drawCircle(marker(start), 2.25f, pen);
        canvas.drawCircle(marker(start + sweep), 3.f, pen);
        pen.setColor(SK_ColorWHITE);
        canvas.drawCircle(marker(start), 1.25f, pen);
        canvas.drawCircle(marker(start + sweep), 2.f, pen);
    }

    /**
     * @brief Alternate bright and dark dashes for contrast over any material.
     * @param canvas UI drawing surface.
     * @param bounds Full viewport clip.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        PaintKnife(canvas);
        if (contact_) PaintContactDial(canvas, *contact_);
        if (start_) {
            DrawRuler(canvas, bounds);
            return;
        }
        if (radius_ > 0) {
            const auto input = input_.lock();
            // Pointer capture can outlive hover. A down event from a pen needs no prior move.
            if (!input || (!dragging_ && !input->GetStates().Has(UI::ElementState::HOVER))) {
                return;
            }
            SkPaint pen;
            pen.setAntiAlias(true);
            pen.setStyle(SkPaint::kStroke_Style);
            for (size_t i = 0; i < guides_.count_; ++i) {
                const auto    circle = guides_.circles_[i];
                const SkPoint p{circle.x, circle.y};
                pen.setStyle(SkPaint::kStroke_Style);
                pen.setStrokeWidth(2);
                pen.setColor(0x70091221);
                Outline(canvas, p, circle.z, pen);
                pen.setStrokeWidth(1);
                pen.setColor(SkColorSetA(RingColor(true), 0xe0));
                Outline(canvas, p, circle.z, pen);
                pen.setAlphaf(.36f);
                Outline(canvas, p, circle.z, pen,true);
                pen.setStyle(SkPaint::kFill_Style);
                pen.setColor(RingColor(true));
                canvas.drawCircle(p, 1.6f, pen);
            }
            pen.setStyle(SkPaint::kStroke_Style);
            pen.setStrokeWidth(2);
            pen.setColor(0x88000000);
            Outline(canvas, center_, radius_, pen);
            pen.setStrokeWidth(1);
            pen.setColor(RingColor());
            if (smooth_ && radius_ >= 9) {
                pen.setAlphaf(.52f);
                canvas.drawCircle(center_, radius_ - 3.f, pen);
                pen.setAlphaf(1.f);
            }
            Outline(canvas, center_, radius_, pen);
            if (center_ != cursor_) {
                pen.setAlphaf(.76f);
                canvas.drawLine(center_, cursor_, pen);
                canvas.drawCircle(cursor_, 2.5f, pen);
            }
            pen.setAlphaf(.42f);
            Outline(canvas, center_, radius_, pen,true);
            pen.setStyle(SkPaint::kFill_Style);
            pen.setColor(0xffffffff);
            canvas.drawCircle(center_, 1.6f, pen);
            DrawDial(canvas);
        }
        if (rect_.isEmpty() && path_.isEmpty()) {
            return;
        }
        canvas.save();
        canvas.clipRect(bounds);
        SkPaint    brush;
        const auto draw = [&] {
            if (path_.isEmpty()) {
                canvas.drawRect(rect_, brush);
            } else {
                canvas.drawPath(path_, brush);
            }
        };
        brush.setAntiAlias(true);
        brush.setColor(path_.isEmpty() ? 0x20448bff : subtract_ ? 0x42ff8541 : 0x42448bff);
        draw();
        brush.setStyle(SkPaint::kStroke_Style);
        brush.setStrokeWidth(1);
        brush.setColor(0xaa101115);
        draw();
        constexpr float   kDash[] = {5, 4};
        static const auto kEffect = SkDashPathEffect::Make({kDash, 2}, 0.f);
        brush.setPathEffect(kEffect);
        brush.setColor(0xfff8fbff);
        draw();
        canvas.restore();
    }

    /**
     * @brief Current logical rectangle, relative to the canvas.
     */
    SkRect rect_ = SkRect::MakeEmpty();
    SkPath path_;
    bool   subtract_ = false;
};

/**
 * @brief Declare relative layer sizes so dragging retains the GPU producers.
 * @param state Camera and overlay configuration.
 * @return A clipped scene containing one or two equal panes.
 */
Node Viewport(const DashboardDisplay& state) {
    const bool local    = state.framing_ == Framing::DETAIL || state.framing_ == Framing::COMPARE;
    const bool overview = state.framing_ == Framing::OVERVIEW;
    const bool paired   = overview || state.framing_ == Framing::COMPARE;
    auto       surface  = Build::Row()
                       .Id("viewport")
                       .Width("100%")
                       .Height("100%")
                       .Radius(kPanelRadius)
                       .Attr("clip-to-outline", true)
                       .Background(Tone("#101010", "#f9fafb"));
    for (int index = 0; index < (paired ? 2 : 1); ++index) {
        const bool repaired = state.framing_ == Framing::DETAIL || index == 1;
        auto layer = Build::Column().Grow(1).Attr("flex-basis", 0).Attr("clip-to-outline", true);
        layer.Children(
            SceneLayer("backdrop", 0, 0, 0, 0)
                .Id(index ? "backdrop-after" : "backdrop-before")
                .Width("100%")
                .Height("100%")
                .Opacity(CurrentPalette().light_ ? .12f : .72f),
            Build::View("NerionView")
                .Id(index ? "comparison" : "scan")
                .Width("100%")
                .Height("100%"));
        if (local) {
            if (state.outline_) {
                layer.Children(
                    SceneLayer("local-wire", 0, 0, 0, 0).Id(index ? "wire-after" : "wire-before"));
            }
            if (!repaired || state.patch_) {
                layer.Children(SceneLayer(repaired ? "patch" : "opening", 0, 0, 0, 0)
                                   .Id(repaired ? "patch-result" : "original-opening"));
            }
        } else if (
            (state.framing_ == Framing::INSPECT && state.outline_) || (overview && index == 0)) {
            layer.Children(SceneLayer("defects", 0, 0, 0, 0).Id("defect-map"));
        }
        if (overview && index == 1) {
            layer.Id("patch-result");
        }
        surface.Children(std::move(layer));
    }
    if (state.framing_ == Framing::OBJECT) {
        surface.Children(Label("", kBodySize, kText, "center")
                             .Id("cad-grip-value")
                             .Attr("position", "absolute")
                             .Attr("left", 0)
                             .Attr("top", 0)
                             .Width(98)
                             .Height(26)
                             .Background(Tone("#f01a1b20", "#f5fafbfc"))
                             .Radius(6)
                             .Attr("box-shadow", "inset 0 1px 0 #24ffffff, 0 1px 3px #40000000")
                             .OnCreate([](UI::Element& node) { node.SetVisible(false); }));
        surface.Children(Label("", kBodySize, kText, "center")
                             .Id("cad-readout")
                             .Attr("position", "absolute")
                             .Attr("left", 0)
                             .Attr("top", 0)
                             .Width(166)
                             .Height(Ruler::kLabelHeight)
                             .Background(Tone("#f016171a", "#eef0f1f4"))
                             .Radius(6)
                             .OnCreate([](UI::Element& node) { node.SetVisible(false); }));
        surface.Children(Label("", kBodySize, kText, "center")
                             .Id("ruler-value")
                             .Attr("position", "absolute")
                             .Attr("left", 0)
                             .Attr("top", 0)
                             .Width(Ruler::kLabelWidth)
                             .Height(Ruler::kLabelHeight)
                             .Background(Tone("#f016171a", "#eef0f1f4"))
                             .Radius(6)
                             .Attr("box-shadow", "inset 0 1px 0 #24ffffff")
                             .OnCreate([](UI::Element& node) { node.SetVisible(false); }));
    }
    return surface;
}

/**
 * @brief Refit the existing cameras and registered artwork in a single layout pass.
 * @param renderer Per-window scene owner.
 * @param root Mounted dashboard subtree.
 * @param state Current dashboard presentation.
 * @param width Available canvas width in points.
 * @param height Available canvas height in points.
 * @param pose Last requested free camera.
 */
void FitViewport(
    DashboardRenderer&      renderer,
    UI::ElementGroup&       root,
    const DashboardDisplay& state,
    float                   width,
    float                   height,
    const OrbitPose&        pose) {
    /*
     * The free camera and its plane drag must use the same fitted lens.
     */
    if (state.framing_ == Framing::OBJECT) {
        const auto area =
            FreeCameraFrame(SkSize::Make(width, height), state.FrameSpan(width / height));
        if (const auto view =
                std::dynamic_pointer_cast<UI::NerionView>(root.FindViewById("scan"))) {
            renderer.Configure(*view, area, state, pose);
        }
        return;
    }

    /*
     * The display mesh uses the same authored projection as the patch and opening artwork.
     */
    const bool  local    = state.framing_ == Framing::DETAIL || state.framing_ == Framing::COMPARE;
    const bool  overview = state.framing_ == Framing::OVERVIEW;
    const bool  paired   = overview || state.framing_ == Framing::COMPARE;
    const float extent   = paired ? width / 2 : width;
    const auto  map      = InspectionMap(extent, height);
    const float scale =
        local ? height / (state.framing_ == Framing::COMPARE ? 201.f : 281.f) : map.width() / 770;
    const float left = local ? extent * .5f - 444 * scale : map.left();
    const float top  = local ? height * .468f - 208 * scale : map.top();
    const float x    = -left / scale - 385;
    const float y    = 1910.f / 7 + top / scale;
    const auto  area = SkRect::MakeXYWH(x, y - height / scale, extent / scale, height / scale);
    for (const auto id : {"scan", "comparison"}) {
        if (const auto view = std::dynamic_pointer_cast<UI::NerionView>(root.FindViewById(id))) {
            renderer.Configure(*view, area, state, pose);
        }
    }

    /*
     * Fit both sides in the same camera space. The overview result is a full pane,
     * whereas the close-up result is a small repair patch.
     */
    const auto fit = [&root](Key id, const SkRect& rect) {
        if (const auto layer = root.FindViewById(id)) {
            layer->EditLayout([rect](YGNodeRef node) {
                YGNodeStyleSetPosition(node, YGEdgeLeft, rect.left());
                YGNodeStyleSetPosition(node, YGEdgeTop, rect.top());
                YGNodeStyleSetWidth(node, rect.width());
                YGNodeStyleSetHeight(node, rect.height());
            });
        }
    };
    if (local) {
        const auto wire =
            SkRect::MakeXYWH(left + 200 * scale, top + 45 * scale, 480 * scale, 320 * scale);
        const auto patch =
            SkRect::MakeXYWH(left + 410 * scale, top + 180 * scale, 70 * scale, 60 * scale);
        fit("wire-before", wire);
        fit("wire-after", wire);
        fit("original-opening", patch);
        fit("patch-result", patch);
    } else {
        fit("defect-map", map);
    }
}

}

/**
 * @brief Keep the live camera with the retained dashboard across workspace rebuilds.
 * @param events Synchronous per-window channel.
 */
DashboardView::DashboardView(const std::shared_ptr<WindowEvents>& events, bool sample)
    : controller_(events, *this), renderer_(events, sample) {
    trace_ = std::make_shared<TraceView>(events);
    light_hint_   = std::make_shared<LightHint>();
    finding_      = std::make_shared<FindingMarker>();
    finding_subscription_ =
        events->Subscribe<InspectionFocus>([this](const InspectionFocus& focus) {
            if (focus.row_ >= 3 || focus.site_.count_ != focus.site_.Points().size() ||
                focus.site_.first_ > focus.site_.count_) {
                return;
            }
            finding_->Select(focus);
            const auto size = SkSize::Make(bounds_.width(), bounds_.height());
            if (const auto* site = finding_->Site()) {
                const auto box = InspectionFrame(site->Bounds(), renderer_.FrameBounds(false));
                controller_.ReviewSite(box, size, display_.perspective_, false);
                ShowFinding();
            } else {
                controller_.ReviewSite({}, size, display_.perspective_, focus.animate_return_);
            }
        });
    light_names_ = events->Subscribe<SceneChanged>(
        [this](const SceneChanged& scene) { light_hint_->SetNames(scene); });
    light_cancel_ = events->Subscribe<CancelLightGesture>([this](const CancelLightGesture& event) {
        if (renderer_.CancelLight()) {
            event.handled_ = true;
            light_hint_->Clear();
        }
    });
    viewport_hidden_    = events->Subscribe<ViewportHidden>([this, weak = std::weak_ptr(events)](
                                                             const ViewportHidden&) {
        const auto bus = weak.lock();
        if (!bus || !content_) {
            return;
        }
        const auto pane = [this](Key id) {
            return std::dynamic_pointer_cast<UI::NerionView>(FindViewById(id));
        };
        const auto main  = pane("scan");
        const auto other = pane("comparison");
        if (main) {
            const auto box = SkISize::Make(other ? 248 : 496, 320);
            bus->Publish(ViewportPreview{
                main->SuspendWithPreview(box), other ? other->SuspendWithPreview(box) : nullptr});
        }
    });
    brush_preview_      = events->Subscribe<BrushPreview>([this](const BrushPreview& preview) {
        const bool showCursor = !preview.active_;
        if (marquee_ && marquee_->IsVisible() != showCursor) {
            marquee_->SetVisible(showCursor);
            if (showCursor) {
                const auto size = SkSize::Make(bounds_.width(), bounds_.height());
                std::static_pointer_cast<Marquee>(marquee_)->Hover(
                    renderer_, size, {preview.x_, preview.y_});
            }
        }
    });
    brush_feedback_     = events->Subscribe<BrushFeedback>([this](const BrushFeedback& info) {
        if (!marquee_) {
            return;
        }
        const auto ring = std::static_pointer_cast<Marquee>(marquee_);
        if (info.cancel_) {
            renderer_.Cancel();
            ring->ReleaseBrush(controller_.Cursor());
            return;
        }
        renderer_.SetBrushFeedback(info.brush_, info.pressure_radius_, info.invert_);
        ring->Tip(info.brush_,info.falloff_);
        ring->Feedback(renderer_, SkSize::Make(bounds_.width(), bounds_.height()));
    });
    model_subscription_ = events->Subscribe<ModelOpened>(
        [this](const ModelOpened& event) { renderer_.Install(event.model_); });
    primitive_subscription_ = events->Subscribe<PrimitiveAdded>(
        [this](const PrimitiveAdded& event) { renderer_.Append(event.model_); });
    rebuild_subscription_ = events->Subscribe<PrimitiveRebuilt>(
        [this](const PrimitiveRebuilt& event) { renderer_.Rebuild(event.object_, event.mesh_); });
    light_frame_subscription_ = events->Subscribe<LightFrame>([this](const LightFrame& request) {
        if (const auto bounds = renderer_.FrameBounds(request.all_)) {
            const auto& [lo, hi] = *bounds;
            std::array<float,3> center{};
            float span = 0;
            for (int i=0; i<3; ++i) {
                center[i] = lo[i]*.5f + hi[i]*.5f;
                span = std::max(span, hi[i]-lo[i]);
            }
            request.receive_(center, std::clamp(1.1f*span, .01f, 1.e8f));
        }
    });
    frame_subscription_ = events->Subscribe<FrameView>([this](const FrameView& request) {
        if (content_ && display_.framing_ == Framing::OBJECT) {
            if (auto box = renderer_.FrameBounds(request.all_)) {
                if (request.margin_ > 1.f) {
                    auto& [lo, hi] = *box;
                    for (int i = 0; i < 3; ++i) {
                        const float pad = (hi[i] - lo[i]) * (request.margin_ - 1.f) * .5f;
                        lo[i] -= pad;
                        hi[i] += pad;
                    }
                }
                controller_.Frame(
                    *box,
                    SkSize::Make(bounds_.width(), bounds_.height()),
                    display_.perspective_ && !pose_.axis_view_,
                    request.initial_text_,
                    request.face_normal_ ? renderer_.WorkplanePose() : std::nullopt,
                    request.first_mesh_);
            }
        }
    });
    ruler_transform_ =
        events->Subscribe<TransformChanged>([this](const TransformChanged&) { ClearRuler(); });
    lens_subscription_ = events->Subscribe<LensPreview>([this](const LensPreview& preview) {
        if (content_ && display_.framing_ == Framing::OBJECT && display_.perspective_ &&
            preview.lens_.Valid() && display_.lens_ != preview.lens_) {
            display_.lens_ = preview.lens_;
            RefreshCamera();
        }
    });
    camera_subscription_ = events->Subscribe<CameraChanged>([this](const CameraChanged& event) {
        light_hint_->Clear();
        const bool wasStandard = pose_.axis_view_ != 0;
        pose_ = event.Read();
        if (wasStandard != (pose_.axis_view_ != 0)) {
            TransitionProjection();
        }
        if (marquee_) {
            std::static_pointer_cast<Marquee>(marquee_)->Present({});
        }
        if (content_ && display_.framing_ == Framing::OBJECT) {
            RefreshCamera();
        }
    });
}

/**
 * @brief Clear measurements without changing the selection or creating history entries.
 */
void DashboardView::ClearRuler() {
    ruler_press_.reset();
    if (ruler_.Start()) {
        ruler_ = {};
        ShowRuler();
    }
}

/**
 * @brief Project the readout from fixed world anchors without picking again.
 */
void DashboardView::ShowRuler() {
    if (!marquee_) {
        return;
    }
    const auto size  = SkSize::Make(bounds_.width(), bounds_.height());
    const auto a     = renderer_.ProjectAnchor(ruler_.Start(), size);
    const auto b     = renderer_.ProjectAnchor(ruler_.End(), size);
    const auto label = FindViewById("ruler-value");
    const auto origin =
        a && b
            ? Ruler::LabelOrigin({a->x(), a->y()}, {b->x(), b->y()}, {size.width(), size.height()})
            : std::nullopt;
    const auto badge =
        origin
            ? SkRect::MakeXYWH((*origin)[0], (*origin)[1], Ruler::kLabelWidth, Ruler::kLabelHeight)
            : SkRect::MakeEmpty();
    std::static_pointer_cast<Marquee>(marquee_)->Anchors(a, b, ruler_.Pending(), badge);
    if (!label) {
        return;
    }
    if (!origin) {
        label->SetVisible(false);
        return;
    }
    label->SetTextContent(Common::Format("{:.2f} mm", ruler_.Distance()));
    label->SetTransform(SkMatrix::Translate(badge.left(), badge.top()));
    label->SetVisible(true);
}

/**
 * @brief Preview at a bounded frequency, always resolving the exact release position.
 * @param event Local input sample after navigation.
 * @param size Current viewport dimensions.
 * @return Whether the measurement tool consumed this event.
 */
bool DashboardView::Measure(const UI::PointerEvent& event, SkSize size) {
    using Type = UI::PointerEvent::Type;
    if (event.type_ == Type::CANCEL) {
        ClearRuler();
        return true;
    }
    const SkPoint point{event.x_, event.y_};
    auto hit = [&] { return renderer_.MeasureHit(point, size, event.control_); };
    if (event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::PRIMARY) {
        ruler_.Press(hit());
        last_sample_ = {};
        ruler_press_ = point;
    } else if (event.type_ == Type::MOVE && ruler_.Pending()) {
        const auto now = std::chrono::steady_clock::now();
        if ((ruler_press_ && SkPoint::Distance(*ruler_press_, point) < 3.f) ||
            now - last_sample_ < std::chrono::milliseconds(24)) {
            return true;
        }
        ruler_.Track(hit(), false);
        last_sample_ = std::chrono::steady_clock::now();
    } else if (event.type_ == Type::UP && ruler_press_) {
        if (ruler_.Pending()) {
            const bool drag = SkPoint::Distance(*ruler_press_, point) >= 3.f;
            ruler_.Track(drag ? hit() : Ruler::Hit{}, drag);
        }
        ruler_press_.reset();
    } else {
        return false;
    }
    ShowRuler();
    return true;
}

/**
 * @brief Route only uncovered canvas input to this viewport's camera controller.
 * @param input The current hit layer, without ownership of the renderer.
 * @param controls Mounted sibling controls, including the optional line dimensions.
 */
void DashboardView::BindInput(UI::Element& input, UI::ElementGroup& controls) {
    const std::weak_ptr<DashboardView> view =
        std::static_pointer_cast<DashboardView>(shared_from_this());
    renderer_.Cancel();
    light_hint_->Clear();
    if (marquee_) {
        std::static_pointer_cast<Marquee>(marquee_)->Bind(
            input, renderer_, SkSize::Make(bounds_.width(), bounds_.height()));
    }
    renderer_.PublishTransform();
    input.SetAuxiliaryDragEnabled(true);
    const auto handleCursor = renderer_.SurfaceHandleCursor();
    input.SetCursorStyle(
        renderer_.Brushing() ? "none"
        : (renderer_.Cutting() || measuring_ || renderer_.PickingExtrusion() || renderer_.DrawingProfile() || renderer_.BridgingCurve() || renderer_.PlacingKnot()) ? "crosshair"
        : handleCursor ? handleCursor : controller_.Cursor());
    // The card is a sibling of the canvas. Update only the passive labels on
    // pointer motion. Rebuilding the card here would drop the current capture.
    const std::array<std::weak_ptr<UI::Element>, 2> fields{
        controls.FindViewById("cad-line-length"), controls.FindViewById("cad-line-angle")};
    auto showLine = [fields](const DashboardRenderer& renderer) {
        if (fields[0].expired() && fields[1].expired()) return;
        const auto text = renderer.LineReadout();
        for (std::size_t i = 0; i < fields.size(); ++i) {
            if (auto field = fields[i].lock(); field && !text[i].empty())
                field->SetTextContent(text[i]);
        }
    };
    showLine(renderer_);
    input.SetPointerHandler([view, showLine, target = input.weak_from_this()](const UI::PointerEvent& event) {
        if (const auto owner = view.lock()) {
            const auto size = SkSize::Make(owner->bounds_.width(), owner->bounds_.height());
            using Type      = UI::PointerEvent::Type;
            const bool drawing = owner->renderer_.PickingExtrusion() || owner->renderer_.DraggingPole() || owner->renderer_.DrawingProfile() || owner->renderer_.BridgingCurve() ||
                                 owner->renderer_.PlacingKnot();
            const bool handledSurface = owner->renderer_.SurfacePointer(event, size);
            if (owner->marquee_) {
                std::static_pointer_cast<Marquee>(owner->marquee_)
                    ->ShowDial(owner->renderer_.SurfaceDial(size));
            }
            if (drawing) {
                showLine(owner->renderer_);
                if (auto label = owner->FindViewById("cad-readout")) {
                    auto text = owner->renderer_.SketchReadout();
                    label->SetVisible(!text.empty());
                    if (!text.empty()) {
                        label->SetTextContent(text);
                        constexpr float margin = kGizmoSize + kCanvasInset + 8.f;
                        const float y = event.y_ > 50.f ? event.y_ - 38.f : event.y_ + 20.f;
                        const float right = size.width() - 166.f - (y < margin ? margin : 8.f);
                        const float x = event.x_ + 16.f <= right ? event.x_ + 16.f : event.x_ - 182.f;
                        label->SetTransform(SkMatrix::Translate(std::max(0.f, std::min(x, right)), y));
                    }
                }
            }
            if (handledSurface) {
                if (auto layer = target.lock(); layer && !drawing) {
                    const auto cursor = owner->renderer_.SurfaceHandleCursor();
                    layer->SetCursorStyle(cursor ? cursor : owner->controller_.Cursor());
                }
                if (event.type_ == Type::DOWN) owner->controller_.Finish();
                return true;
            }
            if (owner->renderer_.RigPointer(event, size)) {
                if (event.type_ == Type::DOWN) owner->controller_.Finish();
                return true;
            }
            if (owner->renderer_.BrushRadius()) {
                const auto overlay = std::static_pointer_cast<Marquee>(owner->marquee_);
                /*
                 * Native motion can precede layout of the dial on its first frame.
                 */
                if (!overlay->IsVisible()) {
                    return true;
                }
                const bool show    = event.type_ != Type::CANCEL &&
                                  event.button_ == UI::PointerEvent::Button::PRIMARY;
                if (event.type_ == Type::DOWN && show) {
                    owner->controller_.Finish();
                }
                const bool    sculpted = owner->renderer_.SculptGesture(event, size);
                const SkPoint cursor{event.x_, event.y_};
                const auto    center = owner->renderer_.BrushCenter(cursor);
                overlay->Shape(owner->renderer_.Contour());
                const bool inside = show && !owner->renderer_.Shaping() && event.x_ >= 0 &&
                                    event.y_ >= 0 && event.y_ < size.height() &&
                                    event.x_ < size.width();
                if (sculpted) {
                    if (const auto layer = target.lock()) {
                        layer->SetCursorStyle(
                            owner->renderer_.Shaping()              ? "crosshair"
                            : inside && owner->renderer_.Brushing() ? "none"
                                                                    : owner->controller_.Cursor());
                    }
                }
                overlay->Brush(
                    center,
                    inside ? owner->renderer_.PressureRadius() : 0,
                    owner->renderer_.Inverted() != (event.control_ || event.toggle_selection_),
                    show ? cursor : SkPoint{-1, -1},
                    inside ? owner->renderer_.Guides(center, size) : BrushGuides{},
                    owner->renderer_.Brushing(),
                    owner->renderer_.Smoothing(),
                    owner->renderer_.BrushDial(),
                    owner->renderer_.Masking());
                if (sculpted) {
                    return true;
                }
            }
            if (owner->renderer_.EdgeGesture(event, size, owner->controller_)) {
                return true;
            }
            const bool handled = owner->controller_.Pointer(event, size);
            if (!handled) {
                if (event.type_ == UI::PointerEvent::Type::DOWN) {
                    owner->controller_.Finish();
                }
                if (owner->measuring_) {
                    return owner->Measure(event, size);
                }
                const bool result = owner->renderer_.Pointer(event, size);
                if (const auto layer = target.lock()) {
                    const auto point  = SkPoint::Make(event.x_, event.y_);
                    const auto hit    = event.type_ == Type::CANCEL
                                            ? std::optional<LightFeedback>{}
                                            : owner->renderer_.LightAt(point, size);
                    const auto cursor = owner->light_hint_->Present(*layer, hit, point);
                    const auto grip = owner->renderer_.SurfaceHandleCursor();
                    layer->SetCursorStyle((owner->renderer_.Cutting() || drawing) ? "crosshair" : grip ? grip : cursor ? cursor : owner->controller_.Cursor());
                }
                std::static_pointer_cast<Marquee>(owner->marquee_)
                    ->Present(owner->renderer_.Marquee());
                return result;
            }
            owner->light_hint_->Clear();
            if (event.type_ != UI::PointerEvent::Type::MOVE) {
                if (const auto layer = target.lock()) {
                    const auto cursor = owner->controller_.Cursor();
                    layer->SetCursorStyle(
                        owner->measuring_ && cursor == "auto" ? "crosshair" : cursor);
                }
            }
            return handled;
        }
        return false;
    });
}

/**
 * @brief Switch the editor ground without changing the camera, lights or output image.
 */
void DashboardView::RefreshAppearance() {
    if (!content_) {
        return;
    }
    content_->SetBackground(PaintTone(0xff101010, 0xfff9fafb));
    for (const auto* id : {"backdrop-before", "backdrop-after"}) {
        if (const auto layer = FindViewById(id)) {
            layer->SetOpacity(CurrentPalette().light_ ? .12f : .72f);
        }
    }
}

/**
 * @brief Replace a complete presentation only after validating its declaration.
 * @param bounds Position and extent in logical client coordinates.
 * @param display Camera and overlay inputs.
 * @param input Current editing policy for this dashboard.
 */
void DashboardView::Present(
    const SkRect&            bounds,
    const DashboardDisplay&  display,
    const ObjectInteraction& input) {
    measuring_ = input.Measuring();
    if (!measuring_) {
        ClearRuler();
    }
    // Hide the source contour over the candidate without changing the camera or
    // discarding the guide needed when the user cancels the comparison.
    finding_->SetVisible(input.inspecting_);
    if (renderer_.PickingExtrusion() || renderer_.DraggingPole() || (renderer_.DrawingProfile() && (!input.surface_ || !input.surface_->Drawing() ||
         input.tool_ == ViewportTool::HAND)) ||
        (renderer_.PlacingKnot() && (!input.surface_ || !input.surface_->InsertingKnot() ||
         input.tool_ != ViewportTool::SELECT)) ||
        (renderer_.BridgingCurve() && (!input.surface_ || !input.surface_->op_.bridge_ ||
         !input.surface_->dragging_ || input.tool_ != ViewportTool::SELECT))) {
        if (auto label = FindViewById("cad-readout")) label->SetVisible(false);
    }
    renderer_.SetInteraction(input);
    ShowSurfaceDimension();
    if (input.surface_ && input.surface_->PointStroke()) {
        if (auto label = FindViewById("cad-readout")) {
            auto text = renderer_.SketchReadout();
            if (text.empty()) label->SetVisible(false);
            else label->SetTextContent(text);
        }
    }
    if (bounds.width() <= 132 || bounds.height() <= 130 ||
        (bounds == bounds_ && display == display_)) {
        return;
    }

    /*
     * Keep the existing viewport when a replacement cannot be built.
     */
    if (!content_ || display.framing_ != display_.framing_ ||
        display.outline_ != display_.outline_ || display.patch_ != display_.patch_) {
        std::string error;
        auto        next = UI::BuildLayout(Viewport(display), {}, error);
        if (!next) {
            std::cerr << "Sr3D viewport: " << error << '\n';
            return;
        }
        if (content_) {
            static_cast<void>(RemoveChild(*content_));
        }
        content_ = std::move(next);
        InsertChild(0, content_);
        if (!marquee_) {
            marquee_ = std::make_shared<Marquee>();
            AddChild(trace_->ImageLayer());
            AddChild(renderer_.GuideLayer());
            AddChild(trace_);
            AddChild(finding_);
            AddChild(marquee_);
            AddChild(light_hint_);
        }
    }
    EditLayout([bounds](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, bounds.left());
        YGNodeStyleSetPosition(node, YGEdgeTop, bounds.top());
        YGNodeStyleSetWidth(node, bounds.width());
        YGNodeStyleSetHeight(node, bounds.height());
    });
    bounds_  = bounds;
    const bool resetLens = display_.perspective_ != display.perspective_ ||
                           display_.framing_ != display.framing_ || !input.edit_;
    display_ = display;
    if (resetLens) {
        if (projection_motion_) CancelAnimation(projection_motion_);
        projection_motion_ = 0;
        perspective_weight_ = input.edit_ && pose_.axis_view_ ? 0.f : 1.f;
    }
    RefreshCamera();
}

/** @brief Reverse in place when orbit starts before the axis snap has settled. */
void DashboardView::TransitionProjection() {
    if (projection_motion_) CancelAnimation(projection_motion_);
    projection_motion_ = 0;
    const float from = perspective_weight_;
    const float to = pose_.axis_view_ ? 0.f : 1.f;
    if (controller_.AnimateProjection() && display_.perspective_ && from != to &&
        content_ && display_.framing_ == Framing::OBJECT) {
        projection_motion_ = Animate(
            std::chrono::milliseconds(150), UI::Easing::EaseInOut(),
            [from, to](UI::Element& element, double t) {
                auto& view = static_cast<DashboardView&>(element);
                view.perspective_weight_ = std::lerp(from, to, float(t));
                view.RefreshCamera();
            });
    }
    if (!projection_motion_) perspective_weight_ = to;
}

void DashboardView::ShowSurfaceDimension() {
    if (marquee_) {
        std::static_pointer_cast<Marquee>(marquee_)->ShowDial(
            renderer_.SurfaceDial(SkSize::Make(bounds_.width(), bounds_.height())));
    }
    auto label = FindViewById("cad-grip-value");
    if (!label) return;
    const auto info = renderer_.SurfaceDimension(
        SkSize::Make(bounds_.width(), bounds_.height()), surface_card_);
    label->SetVisible(bool(info));
    if (!info) return;
    label->SetTextContent(info->second);
    label->SetTransform(SkMatrix::Translate(info->first.x(), info->first.y()));
}

/**
 * @brief Keep optical edits local to the mounted view, including linked input and ruler geometry.
 */
void DashboardView::RefreshCamera() {
    controller_.SetFrameSpan(display_.FrameSpan(bounds_.width() / bounds_.height()));
    auto optics = display_;
    optics.perspective_weight_ = perspective_weight_;
    FitViewport(renderer_, *this, optics, bounds_.width(), bounds_.height(), pose_);
    ShowSurfaceDimension();
    if (ruler_.Start()) {
        ShowRuler();
    }
    ShowFinding();
}

/**
 * @brief Reproject only the active bounded guide without querying the mesh.
 */
void DashboardView::ShowFinding() {
    if (const auto* site = finding_->Site()) {
        const auto size = SkSize::Make(bounds_.width(), bounds_.height());
        finding_->Project(site->Points(), [&](const auto& point) {
            return renderer_.ProjectAnchor(point, size);
        });
    }
}

/**
 * @brief Validate the primary renderer without exposing a backend handle to the shell.
 * @param error Last diagnostic or a missing-view message.
 * @return True once the dashboard is ready.
 */
bool DashboardView::CheckFrame(std::string& error) {
    const auto view = std::dynamic_pointer_cast<UI::NerionView>(FindViewById("scan"));
    if (!view) {
        error = "Dashboard view has not mounted";
        return false;
    }
    error = view->GetLastError();
    if (!view->GetRenderer() || !error.empty()) {
        view->Invalidate();
        return false;
    }
    return true;
}

}
