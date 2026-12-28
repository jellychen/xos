/**
 * @file v.cc
 * @brief Edit a single perspective lens from its focal length, sensor width or field angles.
 */

#include "v.h"
#include "../button/v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../section/v.h"
#include "../transform-field/v.h"
#include "../../../event/lens-edit.h"
#include "../../../event/lens-aspect.h"

#include <array>
#include <cmath>
#include <optional>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Pair a measurement with a stable control identifier and localized caption.
 */
struct LensRow {
    /**
     * @brief Optical property, mounted view identifier and translation key.
     */
    LensField field_;
    Key       id_;
    Key       label_;
};

/**
 * @brief Readout and keyboard order. Hundredths are used only at the native field boundary.
 */
constexpr std::array kRows{
    LensRow{     LensField::FOCAL,           "camera-lens",          "@lens"},
    LensRow{LensField::HORIZONTAL, "camera-horizontal-fov", "@horizontalFov"},
    LensRow{  LensField::VERTICAL,   "camera-vertical-fov",   "@verticalFov"},
    LensRow{    LensField::SENSOR,   "camera-sensor-width",   "@sensorWidth"}
};
constexpr int kPrecision = 100;

/**
 * @brief Quantize only the displayed number, leaving the stored lens unrounded.
 * @param value Measurement in millimeters or degrees.
 * @return Integer hundredths accepted by TransformField.
 */
int DisplayValue(float value) {
    return int(std::round(kPrecision * value));
}

/**
 * @brief Keep the angle slider endpoints attainable at the selected sensor width.
 * @param field Optical property being edited.
 * @param lens Active physical lens.
 * @param aspect Positive viewport aspect ratio.
 * @return Inclusive bounds in hundredths.
 */
std::pair<int, int> Bounds(LensField field, CameraLens lens, float aspect) {
    if (field == LensField::FOCAL) {
        return {DisplayValue(CameraLens::min_focal_), DisplayValue(CameraLens::max_focal_)};
    }
    if (field == LensField::SENSOR) {
        return {DisplayValue(CameraLens::min_sensor_), DisplayValue(CameraLens::max_sensor_)};
    }
    const CameraLens longLens{lens.sensor_mm_, CameraLens::max_focal_};
    const CameraLens wideLens{lens.sensor_mm_, CameraLens::min_focal_};
    return {DisplayValue(longLens.Read(field, aspect)), DisplayValue(wideLens.Read(field, aspect))};
}

/**
 * @brief Mount one editable numeric track using the shared scrub and native text behavior.
 * @param row Optical property and localized caption.
 * @return A detached control row.
 */
Node NumericRow(LensRow row) {
    return Row(6).Height(28).Children(
        Label(row.label_, kBodySize, kMuted)
            .Grow(4)
            .Attr("flex-basis", 0)
            .Attr("text-overflow", "ellipsis"),
        Build::Column()
            .Height(26)
            .Grow(5)
            .Attr("flex-basis", 0)
            .OnCreate<UI::ElementGroup>([row](UI::ElementGroup& host) {
                host.AddChild(std::make_shared<TransformField>(row.id_, Translate(row.label_)));
            }));
}

}

/**
 * @brief Present a projection switch in both modes and show optics only in perspective.
 * @param state Document snapshot controlling the current lens and projection.
 * @param send Window-local action publisher.
 * @return A camera inspector section.
 */
Node CameraSettings(const State& state, const Dispatch& send) {
    const bool ready  = state.ViewportReady();
    const auto choice = [&](Key title, Key icon, bool perspective) {
        const bool selected = state.perspective_ == perspective;
        return Button(
                   title,
                   Bind(send, Command::PROJECTION, perspective),
                   icon,
                   selected ? kBlue : "transparent")
            .Id(perspective ? "camera-perspective" : "camera-orthographic")
            .Height(26)
            .FontSize(kCaptionSize)
            .IconSize(14)
            .IconGap(5)
            .PaddingHorizontal(3)
            .Grow(1)
            .Attr("flex-basis", 0)
            .Enabled(ready);
    };
    auto body =
        Build::Column().Gap(6).Children(Row(1).Radius(7).Padding(3).Background(Tone("#161618", "#ffffff")).Children(
            choice("@perspective", "cube", true), choice("@parallel", "box", false)));
    auto actions = Row(3);
    if (state.perspective_) {
        /*
         * Numerical segments are shortcuts in millimeters. A manual edit keeps the current
         * physical gate, while reset resumes the adaptive framing of the original camera.
         */
        auto presets = Row(1).Radius(7).Padding(3).Background(Tone("#161618", "#ffffff"));
        for (const int focal : {24, 35, 50, 85, 135}) {
            presets.Children(
                LevelButton(
                    focal, Bind(send, Command::LENS_PRESET, focal), state.lens_.focal_mm_ == focal)
                    .Id("camera-lens-" + std::to_string(focal))
                    .Attr("accessibility-label", std::to_string(focal) + " mm")
                    .Enabled(ready));
        }
        body.Children(
            NumericRow(kRows[0]),
            std::move(presets),
            SectionRule(),
            Build::Column().Gap(3).Children(
                NumericRow(kRows[1]), NumericRow(kRows[2]), NumericRow(kRows[3])));
        if (state.lens_.focal_mm_ == 0) {
            actions.Children(Label("@autoLens", kCaptionSize, kMuted));
        }
        actions.Children(Glyph("rotate-ccw", "@lensReset", Bind(send, Command::LENS_RESET))
                             .Id("camera-lens-reset")
                             .IconSize(14)
                             .Width(26)
                             .Height(26)
                             .Enabled(ready && state.lens_ != CameraLens{}));
    } else {
        body.Children(Label("@cameraOrtho", kCaptionSize, kMuted).Height(22));
    }
    return Section("@camera", "camera", std::move(body), std::move(actions))
        .Id("camera-settings");
}

Node SurfaceLens(const State& state, const Dispatch& send) {
    if (!state.perspective_) {
        return Row(6).Height(28).Children(Label("@horizontalFov", kBodySize, kMuted),
                                           Space(), Label("0°", kBodySize, kMuted));
    }
    return Row(6).Height(28).Children(
        NumericRow(kRows[1]).Grow(1),
        Glyph("rotate-ccw", "@reset", Bind(send, Command::SURFACE_LENS_RESET))
            .Id("cad-lens-reset").Width(26).Height(26).IconSize(14)
            .Enabled(state.LensReady() && state.surface_.view_.lens_.has_value()));
}

/**
 * @brief Derive linked readouts from the initial lens without replacing the active editor.
 * @param root Mounted workspace for this document.
 * @param state Committed lens and readiness snapshot.
 * @param aspect Width divided by height of the actual composition.
 * @param events Weakly captured document channel.
 * @return Aspect listener tied to this inspector mount.
 */
Subscriber::Subscription BindCameraSettings(
    UI::ElementGroup&                    root,
    const State&                         state,
    float                                aspect,
    const std::shared_ptr<WindowEvents>& events) {
    if (!state.perspective_ || !(aspect > 0 && std::isfinite(aspect))) {
        return {};
    }
    std::array<std::weak_ptr<TransformField>, kRows.size()> fields;
    for (std::size_t i = 0; i < kRows.size(); ++i) {
        if (state.SurfaceEditing() && kRows[i].field_ != LensField::HORIZONTAL) continue;
        fields[i] = std::dynamic_pointer_cast<TransformField>(root.FindViewById(kRows[i].id_));
        if (fields[i].expired()) {
            return {};
        }
    }
    const auto base  = state.ViewLens();
    const auto weak  = std::weak_ptr(events);
    const auto ratio = std::make_shared<float>(aspect);
    for (std::size_t i = 0; i < kRows.size(); ++i) {
        const auto control     = fields[i].lock();
        if (!control) continue;
        const auto field       = kRows[i].field_;
        const auto [low, high] = Bounds(field, base, aspect);
        const bool angle       = field == LensField::HORIZONTAL || field == LensField::VERTICAL;
        control->BindInteger(
            DisplayValue(base.Read(field, aspect)),
            low,
            high,
            angle ? "°" : " mm",
            [weak, base, field, ratio](float value) {
                if (const auto bus = weak.lock()) {
                    bus->Publish(LensEdit{base, base.Edit(field, value / kPrecision, *ratio)});
                }
            },
            kPrecision);
        if (!state.LensReady()) {
            control->SetEnabled(false);
            control->SetCursorStyle("default");
            continue;
        }
        control->SetScalarPreview([weak, base, ratio, field, fields](std::optional<int> value) {
            const auto bus = weak.lock();
            if (!bus) {
                return;
            }

            /*
             * An empty draft follows Escape or a return to the starting value. Restore
             * the exact pre-gesture optics including the automatic fit sentinel.
             */
            const auto next = value ? base.Edit(field, float(*value) / kPrecision, *ratio) : base;
            for (std::size_t j = 0; j < kRows.size(); ++j) {
                const auto peer = fields[j].lock();
                if (peer && kRows[j].field_ != field) {
                    peer->Present(DisplayValue(next.Read(kRows[j].field_, *ratio)), true, false);
                }
            }
            bus->Publish(LensPreview(next));
        });
    }
    return events->Subscribe<LensAspect>([fields, base, ratio](const LensAspect& frame) {
        if (!(frame.aspect_ > 0 && std::isfinite(frame.aspect_)) || frame.aspect_ == *ratio) {
            return;
        }
        *ratio = frame.aspect_;
        for (std::size_t i = 0; i < kRows.size(); ++i) {
            if (const auto field = fields[i].lock()) {
                const auto property    = kRows[i].field_;
                const auto [low, high] = Bounds(property, base, *ratio);
                field->SyncInteger(DisplayValue(base.Read(property, *ratio)), low, high);
            }
        }
    });
}

}
