/**
 * @file v.cc
 * @brief Keep lighting drags live without remounting the captured slider.
 */
#include "v.h"
#include "../label/v.h"
#include "../layout/v.h"
#include "../transform-field/v.h"
#include "app/sr3d/event/light-preview.h"
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {
/**
 * @brief Return the unique per-property key for this inspector.
 */
std::string SliderId(Command command) {
    return "light-slider-" + std::to_string(int(command));
}
}

/**
 * @brief Use the same track, typed entry and fine-scrub behavior as the brush controls.
 * @param key Caption.
 * @param value Starting value.
 * @param minimum Lower bound.
 * @param maximum Upper bound.
 * @param unit Display unit.
 * @param command Target property.
 * @param send Per-window publisher.
 * @param enabled Allow pointer and keyboard input.
 * @return Labeled scalar row.
 */
Node LightSlider(
    Key             key,
    int             value,
    int             minimum,
    int             maximum,
    Key             unit,
    Command         command,
    const Dispatch& send,
    bool            enabled) {
    return Row(7).Height(31).Children(
        Label(key, kBodySize, enabled ? Tone("#c9c9cf", "#3e4754") : Tone("#999aa3", "#6b737e"))
            .Width("36%")
            .Attr("text-overflow", "ellipsis"),
        Build::Column()
            .Height(27)
            .Grow(1)
            .Attr("flex-basis", 0)
            .OnCreate<UI::ElementGroup>([label = Translate(key),
                                         value,
                                         minimum,
                                         maximum,
                                         unit = std::string(unit),
                                         command,
                                         enabled,
                                         send](UI::ElementGroup& host) {
                auto field = std::make_shared<TransformField>(SliderId(command), label);
                host.AddChild(field);
                field->BindInteger(value, minimum, maximum, unit, [command, send](float next) {
                    send(command, int(next));
                });
                if (!enabled) {
                    field->SetEnabled(false);
                    field->SetCursorStyle("default");
                }
            }));
}

/**
 * @brief Share a single immutable baseline across all sliders for Escape and focus loss.
 * @param root Current controls.
 * @param state Committed lighting.
 * @param events Weakly retained event bus.
 * @return Live dashboard-to-inspector connection for the current mount.
 */
Subscriber::Subscription BindLightSliders(
    UI::ElementGroup&                    root,
    const State&                         state,
    const std::shared_ptr<WindowEvents>& events) {
    std::vector<std::pair<Command, std::weak_ptr<TransformField>>> rows;
    const auto base = std::make_shared<const Lighting>(state.lighting_);
    for (const auto command :
         {Command::LIGHT_ENERGY,
          Command::LIGHT_HEADING,
          Command::LIGHT_ELEVATION,
          Command::LIGHT_DISTANCE,
          Command::LIGHT_CONE,
          Command::LIGHT_WIDTH,
          Command::LIGHT_HEIGHT,
          Command::IBL_ROTATION,
          Command::IBL_ENERGY,
          Command::POWER}) {
        const auto field =
            std::dynamic_pointer_cast<TransformField>(root.FindViewById(SliderId(command)));
        if (field) {
            rows.emplace_back(command, field);
            field->SetScalarPreview(
                [baseline = std::weak_ptr(base), selected = state.active_light_, command,
                 weak = std::weak_ptr(events)](std::optional<int> value) {
                    // A detached text editor can lose focus after a different lamp was mounted.
                    const auto current = baseline.lock();
                    if (const auto bus = weak.lock(); bus && current) {
                        LightPreview preview{*current};
                        if (value) {
                            SetLightValue(preview.lighting_, selected, command, *value);
                        }
                        bus->Publish(preview);
                    }
                });
        }
    }
    if (rows.empty()) {
        return {};
    }
    return events->Subscribe<LightPreview>(
        [base, selected = state.active_light_, rows = std::move(rows)](const LightPreview& preview) {
            if (preview.lighting_.lamps_.size() != base->lamps_.size()) {
                return;
            }
            if (preview.from_panorama_) {
                for (const auto& [command, field] : rows) {
                    if (command == Command::IBL_ROTATION) {
                        if (const auto slider = field.lock()) {
                            slider->SyncInteger(preview.lighting_.rotation_);
                        }
                    }
                }
                return;
            }
            if (preview.handle_ != selected ||
                std::size_t(selected) >= preview.lighting_.lamps_.size()) {
                return;
            }
            const auto& lamp = preview.lighting_.lamps_[selected];
            for (const auto& [command, weak] : rows) {
                if (const auto field = weak.lock()) {
                    switch (command) {
                    case Command::LIGHT_ENERGY: field->SyncInteger(lamp.energy_); break;
                    case Command::LIGHT_HEADING:
                        field->SyncInteger(int(std::round(lamp.azimuth_)));
                        break;
                    case Command::LIGHT_ELEVATION:
                        field->SyncInteger(int(std::round(lamp.elevation_)));
                        break;
                    case Command::LIGHT_CONE: field->SyncInteger(lamp.angle_); break;
                    case Command::LIGHT_DISTANCE:
                        field->SyncInteger(int(std::round(lamp.distance_)));
                        break;
                    case Command::LIGHT_WIDTH:  field->SyncInteger(lamp.width_); break;
                    case Command::LIGHT_HEIGHT: field->SyncInteger(lamp.height_); break;
                    default:                    break;
                    }
                }
            }
        });
}
}
