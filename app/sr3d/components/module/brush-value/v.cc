/**
 * @file v.cc
 * @brief Bind an editable brush value with one commit per drag or typed entry.
 */
#include "v.h"
#include "app/sr3d/event/brush-preview.h"
#include "../transform-field/v.h"
#include "../label/v.h"

namespace XOS::Sr3d::Detail {
Subscriber::Subscription BindBrushPreview(
    UI::ElementGroup&                    root,
    const std::shared_ptr<WindowEvents>& events) {
    const auto field = [&root](Command command) -> std::weak_ptr<TransformField> {
        return std::dynamic_pointer_cast<TransformField>(
            root.FindViewById("brush-value-" + std::to_string(int(command))));
    };
    const auto radius   = field(Command::BRUSH_RADIUS);
    const auto strength = field(Command::BRUSH_STRENGTH);
    if (radius.expired() && strength.expired()) {
        return {};
    }
    return events->Subscribe<BrushPreview>([radius, strength](const BrushPreview& preview) {
        if (auto target = (preview.command_ == Command::BRUSH_RADIUS ? radius : strength).lock()) {
            target->Present(preview.value_, true, false);
        }
    });
}

Node BrushValue(
    Key             name,
    int             value,
    int             minimum,
    int             maximum,
    Key             unit,
    Command         command,
    const Dispatch& send) {
    return Build::Column().Height(27).Width("58%").OnCreate<UI::ElementGroup>(
        [command, send, label = Translate(name), value, minimum, maximum, unit = std::string(unit)](
            UI::ElementGroup& host) {
            auto control = std::make_shared<TransformField>(
                "brush-value-" + std::to_string(int(command)), label);
            host.AddChild(control);
            control->BindInteger(value, minimum, maximum, unit, [send, command](float next) {
                send(command, int(next));
            });
        });
}
}
