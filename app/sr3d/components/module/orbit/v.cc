/**
 * @file v.cc
 * @brief Implement a two-axis orbit pad and zoom panel with native popup capture.
 */

#include "v.h"
#include "zoom-scale.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../icon/v.h"
#include "components/ui/view/controller/basic/slider.h"
#include "components/ui/view/x/popup.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Popup and plot metrics in logical points.
 */
constexpr float kWidth  = 248;
constexpr float kHeight = 252;
constexpr float kInset  = 10;

/**
 * @brief Own one captured rotation gesture and synchronize its sibling zoom controls.
 */
class OrbitPad final : public UI::Element {
public:

    /**
     * @brief Keep the camera alive while the transient native popup is open.
     * @param orbit Document camera mirror.
     */
    explicit OrbitPad(const std::shared_ptr<Orbit>& orbit) : orbit_(orbit) {
        SetAttribute("id", "orbit-pad");
        SetSize("100%", "100%");
        SetFocusable(true);
        SetCursorStyle("crosshair");
    }

    /**
     * @brief End interrupted capture when the popup loses its owner.
     */
    ~OrbitPad() override {
        orbit_->Send({CameraEdit::Kind::CANCEL});
    }

    /**
     * @brief Bind controls after the declaration has been mounted.
     * @param root Detached panel owning this pad and the zoom row.
     */
    void Connect(UI::ElementGroup& root) {
        heading_ = root.FindViewById("orbit-heading");
        polar_   = root.FindViewById("orbit-polar");
        scale_   = root.FindViewById("orbit-scale");
        slider_  = std::dynamic_pointer_cast<UI::Slider>(root.FindViewById("orbit-zoom"));
        minus_   = root.FindViewById("orbit-minus");
        plus_    = root.FindViewById("orbit-plus");
        Sync();
    }

    /**
     * @brief Reflect a committed change or a live rotation without reentering the slider.
     */
    void Sync() {
        const auto zoom = orbit_->Get().Zoom();
        if (auto slider = slider_.lock()) {
            syncing_ = true;
            slider->SetValue(ZoomThumb(zoom));
            syncing_ = false;
        }
        if (auto minus = minus_.lock()) {
            minus->SetEnabled(zoom > 0);
        }
        if (auto plus = plus_.lock()) {
            plus->SetEnabled(zoom < 1);
        }
        const auto& pose    = orbit_->Get();
        const auto  heading = std::to_string(std::lround(pose.heading_)) + "°";
        const auto  polar   = std::to_string(std::lround(pose.polar_)) + "°";
        if (auto value = heading_.lock()) {
            value->SetTextContent(heading);
        }
        if (auto value = polar_.lock()) {
            value->SetTextContent(polar);
        }
        if (auto value = scale_.lock()) {
            const double percent = 100. / pose.radius_;
            const int    digits  = percent < .1 ? 2 : percent < 1 ? 1 : 0;
            char         text[16];
            std::snprintf(text, sizeof(text), "%.*f%%", digits, percent);
            value->SetTextContent(text);
        }
        SetAttribute(
            "accessibility-label", Translate("@orbitKeys") + "  " + heading + ", " + polar);
        Invalidate();
    }

    /**
     * @brief Apply only user-driven slider updates.
     * @param value Normalized distance selection.
     */
    void Zoom(float value) {
        if (!syncing_) {
            orbit_->Send({CameraEdit::Kind::ZOOM, ZoomFromThumb(value)});
        }
    }

private:

    /**
     * @brief Draw a calibrated dot grid with a floating, high-contrast tracking point.
     * @param canvas Local Skia canvas.
     * @param bounds Hit area including the cursor's outer radius.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        const auto  plot = bounds.makeInset(kInset, kInset);
        const auto& pose = orbit_->Get();
        const float x    = plot.centerX() - pose.heading_ * plot.width() / 360;
        const float y    = plot.centerY() - pose.polar_ * plot.height() / 360;
        SkPaint     paint;
        paint.setAntiAlias(true);
        /*
         * Shade the shared blurred backdrop once more under the grid. Keep the
         * reticle and input feedback sharp against both light and dark meshes.
         */
        paint.setColor(PaintTone(0x46000000, 0x210c1b2d));
        canvas.drawRoundRect(bounds, 6, 6, paint);
        const bool focus = HasActiveKeyboardFocus() && !HasPointerFocus();
        const bool hover = GetStates().Has(UI::ElementState::HOVER);
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(1);
        paint.setColor(PaintTone(focus ? 0xb0ffffff : hover ? 0x94ffffff : 0x38ffffff,
                                 focus ? 0xff1b63be : hover ? 0x990f3158 : 0x5027384c));
        canvas.drawRoundRect(bounds.makeInset(.5f, .5f), 6, 6, paint);
        paint.setStyle(SkPaint::kFill_Style);
        for (int i = 0; i <= 16; ++i) {
            for (int j = 0; j <= 8; ++j) {
                const bool major = i == 8 || j == 4;
                paint.setColor(PaintTone(major ? 0x85ffffff : 0x45ffffff, major ? 0x95161d25 : 0x4d161d25));
                canvas.drawCircle(
                    plot.left() + i * plot.width() / 16,
                    plot.top() + j * plot.height() / 8,
                    major ? 1.f : .8f,
                    paint);
            }
        }
        paint.setColor(0x9065aaff);
        canvas.drawLine(plot.left(), y, plot.right(), y, paint);
        canvas.drawLine(x, plot.top(), x, plot.bottom(), paint);
        paint.setColor(0x45428fff);
        canvas.drawCircle(x, y, dragging_ ? 10 : 8, paint);
        paint.setColor(0xff448fff);
        canvas.drawCircle(x, y, 5, paint);
        paint.setColor(SK_ColorWHITE);
        canvas.drawCircle(x, y, 3, paint);
    }

    /**
     * @brief Track the drag relative to the press so picking up the pad never moves the camera.
     * @param event Local pointer sample, including samples outside captured bounds.
     * @return True while the pad owns this input.
     */
    bool OnPointer(const UI::PointerEvent& event) override {
        using Type = UI::PointerEvent::Type;
        if (event.type_ == Type::DOWN) {
            orbit_->Send({CameraEdit::Kind::BEGIN});
            press_    = {event.x_, event.y_};
            dragging_ = true;
            SetCursorStyle("grabbing");
            Invalidate();
            return true;
        }
        if (!dragging_ || event.type_ == Type::SCROLL) {
            return false;
        }
        if (event.type_ != Type::CANCEL) {
            const auto      bounds       = GetBounds();
            const float     width        = std::max(1.f, bounds.width() - 2 * kInset);
            const float     height       = std::max(1.f, bounds.height() - 2 * kInset);
            constexpr float kSensitivity = 1.f / 3.f;
            orbit_->Send(
                {CameraEdit::Kind::DRAG,
                 kSensitivity * (event.x_ - press_.x()) / width,
                 2 * kSensitivity * (event.y_ - press_.y()) / height});
        }
        if (event.type_ == Type::UP || event.type_ == Type::CANCEL) {
            dragging_ = false;
            SetCursorStyle("crosshair");
            Invalidate();
            orbit_->Send(
                {event.type_ == Type::CANCEL ? CameraEdit::Kind::CANCEL
                                             : CameraEdit::Kind::FINISH});
        }
        return true;
    }

    /**
     * @brief Nudge the camera by one degree or five with Shift held.
     * @param event Focused keyboard command.
     * @return Whether the pad consumed the command.
     */
    bool OnTextInput(const UI::TextInputEvent& event) override {
        if (dragging_ || event.type_ != UI::TextInputEvent::Type::COMMAND) {
            return false;
        }
        auto        pose = orbit_->Get();
        const float step = event.extend_ ? 5 : 1;
        switch (event.command_) {
        case UI::TextCommand::LEFT:  pose.heading_ += step; break;
        case UI::TextCommand::RIGHT: pose.heading_ -= step; break;
        case UI::TextCommand::UP:    pose.polar_ += step; break;
        case UI::TextCommand::DOWN:  pose.polar_ -= step; break;
        default:                     return false;
        }
        orbit_->Send({CameraEdit::Kind::ORIENT, pose.heading_, pose.polar_});
        return true;
    }

    /**
     * @brief Only the document camera is shared. Siblings and anchor are borrowed.
     */
    std::shared_ptr<Orbit>     orbit_;
    std::weak_ptr<UI::Slider>  slider_;
    std::weak_ptr<UI::Element> minus_;
    std::weak_ptr<UI::Element> plus_;
    std::weak_ptr<UI::Element> heading_;
    std::weak_ptr<UI::Element> polar_;
    std::weak_ptr<UI::Element> scale_;
    /**
     * @brief Press position for a relative drag from anywhere in the plot.
     */
    SkPoint press_{0, 0};
    /**
     * @brief Pointer capture and programmatic slider synchronization flags.
     */
    bool dragging_ = false;
    bool syncing_  = false;
};

/**
 * @brief Compose a single native panel using existing buttons and the shared slider.
 * @param orbit Document camera mirror.
 * @param pad Two-axis input surface.
 * @return Detached popup content.
 */
Node Panel(const std::shared_ptr<Orbit>& orbit, const std::shared_ptr<OrbitPad>& pad) {
    /*
     * Use one backdrop pass for the entire panel. Only the glass tint and the
     * inset fields blend with the viewport, never the control foregrounds.
     */
    const Key kReadout = Tone("#40000000", "#120e1b2d");
    const Key kCaption = Tone("#e4e4e4", "#242831");

    /*
     * Keep button zoom in sync with the slider and percentage readout.
     */
    const auto step = [orbit](float factor) { orbit->Send({CameraEdit::Kind::STEP, factor}); };
    return Build::Column()
        .Width(kWidth)
        .Height(kHeight)
        .Radius(10)
        .Padding(12)
        .Gap(8)
        .Attr("backdrop-blur", 7)
        .Background(Tone("#a0000000", "#ecffffff"))
        .Attr("box-shadow", "inset 0 0 0 1px #3affffff, inset 0 1px 0 #23ffffff")
        .Children(
            Row(7).Height(26).Children(
                Icon("orbit", 16),
                Label("@orbit", kHeadingSize),
                Space(),
                Glyph(
                    "rotate-ccw",
                    "@resetCamera",
                    [orbit] { orbit->Send({CameraEdit::Kind::RESET}); })
                    .Id("orbit-reset")
                    .Width(26)
                    .Height(26)
                    .IconSize(15)),
            Build::Column().Height(108).OnCreate<UI::ElementGroup>(
                [pad](UI::ElementGroup& parent) { parent.AddChild(pad); }),
            Row(8).Height(28).Children(
                Row(4)
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Height(28)
                    .Background(kReadout)
                    .Radius(5)
                    .PaddingHorizontal(9)
                    .Children(
                        Label("@azimuth", kCaptionSize, kCaption),
                        Space(),
                        Label("0°").Id("orbit-heading")),
                Row(4)
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Height(28)
                    .Background(kReadout)
                    .Radius(5)
                    .PaddingHorizontal(9)
                    .Children(
                        Label("@polar", kCaptionSize, kCaption),
                        Space(),
                        Label("0°").Id("orbit-polar"))),
            Divider().Background(Tone("#29ffffff", "#20243d5a")),
            Row(5).Height(27).Children(
                Label("100%", kBodySize).Id("orbit-scale").Width(56),
                Glyph("minus", "@zoomOut", [step] { step(1.1f); })
                    .Id("orbit-minus")
                    .Width(25)
                    .Height(25)
                    .IconSize(17),
                Build::View("Slider")
                    .Id("orbit-zoom")
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .Height(24)
                    .Attr("track-height", 3)
                    .Attr("track-color", Tone("#47ffffff", "#45213751"))
                    .Attr("progress-color", kBlue)
                    .Attr("thumb-color", Tone("#ffffff", "#1964c6"))
                    .Attr("focus-ring-color", Tone("#ffffff", "#1964c6"))
                    .Attr("accessibility-label", Translate("@zoom"))
                    .OnCreate<UI::Slider>([orbit, pad](UI::Slider& slider) {
                        slider.SetValue(ZoomThumb(orbit->Get().Zoom()));
                        slider.AddEventListener("drag-started", [orbit](UI::ViewEvent&) {
                            orbit->Send({CameraEdit::Kind::BEGIN});
                        });
                        slider.AddEventListener("drag-ended", [orbit](UI::ViewEvent&) {
                            orbit->Send({CameraEdit::Kind::FINISH});
                        });
                        slider.SetOnValueChanged([pad](float position) { pad->Zoom(position); });
                    }),
                Glyph("plus", "@zoomIn", [step] { step(.9f); })
                    .Id("orbit-plus")
                    .Width(25)
                    .Height(25)
                    .IconSize(16)));
}
}

/**
 * @brief Center the precision panel independently of localized button widths.
 * @param barWidth Width of the navigation slot in logical points.
 * @return A detached popup anchor that follows the bar during transitions.
 */
Node OrbitAnchor(float barWidth) {
    return At((barWidth - kWidth) / 2, 0, kWidth, 1).Id("orbit-anchor");
}

/**
 * @brief Open the transient precision panel independently of the axis widget.
 * @param root Workspace containing the anchor.
 * @param orbit Camera history scoped to this document.
 * @param animate Whether to fade the panel in.
 */
void ShowOrbit(UI::ElementGroup& root, const std::shared_ptr<Orbit>& orbit, bool animate) {
    const auto anchor = root.FindViewById("orbit-anchor");
    if (!anchor) {
        return;
    }
    if (UI::Popup::IsOpen(*anchor)) {
        UI::Popup::Close(*anchor);
        return;
    }
    const auto  pad = std::make_shared<OrbitPad>(orbit);
    std::string error;
    auto        panel =
        std::dynamic_pointer_cast<UI::ElementGroup>(UI::BuildLayout(Panel(orbit, pad), {}, error));
    if (!panel) {
        std::cerr << "Sr3D orbit: " << error << '\n';
        return;
    }
    panel->AddEventListener("key-command", UI::EventPhase::CAPTURE, [orbit](UI::ViewEvent& event) {
        const auto key = std::get_if<UI::TextCommand>(&event.GetValue());
        if (key && (*key == UI::TextCommand::UNDO || *key == UI::TextCommand::REDO)) {
            orbit->Send({CameraEdit::Kind::HISTORY, *key == UI::TextCommand::REDO ? 1.f : 0.f});
            event.PreventDefault();
        }
    });
    if (UI::Popup::Open(*anchor, panel, SkSize::Make(kWidth, kHeight), kPanelGap)) {
        orbit->SetRefresh([weak = std::weak_ptr<OrbitPad>(pad)] {
            if (const auto active = weak.lock()) {
                active->Sync();
            }
        });
        pad->Connect(*panel);
        pad->RequestFocus();
        if (animate) {
            UI::Popup::AnimateContent(*panel);
        }
    }
}
}
