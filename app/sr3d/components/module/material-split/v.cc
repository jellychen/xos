/**
 * @file v.cc
 * @brief Move the captured divider without relaying out the inspector or camera.
 */
#include "v.h"
#include "../layout/v.h"
#include "../icon/v.h"
#include "components/ui/backend/pointer-event.h"
#include <chrono>
#include <cmath>

namespace XOS::Sr3d::Detail {
/**
 * @brief Move only the captured handle and publish transient clip-plane values.
 * @param canvas Viewport bounds.
 * @param position Committed divider fraction in thousandths.
 * @param send Event sink for this window.
 * @param action Comparison owner command.
 * @return Draggable overlay, independent of the inspector's scroll position.
 */
Node MaterialSplit(const SkRect& canvas, int position, const Dispatch& send, Command action) {
    const bool remesh = action == Command::REMESH_SPLIT;
    const float width = std::max(1.f, canvas.width());
    const float mid   = canvas.height() / 2;
    return At(canvas.left() + position * .001f * width - 14, canvas.top(), 28, canvas.height())
        .Id(remesh ? "remesh-divider" : "material-split")
        .Attr("accessibility-label", Translate(remesh ? "@rmSplit" : "@pbrCompare"))
        .Children(
            At(13.5f, 0, 1, canvas.height()).Background(Tone("#b0ffffff", "#77909e")),
            At(0, mid - 14, 28, 28)
                .Center()
                .Background(remesh ? "#f6f7fa" : "#25262a")
                .Radius(14)
                .Attr("border-width", 1)
                .Attr("border-color", "#9effffff")
                .Attr("hover-background", remesh ? "#e0ecff" : kRowHover)
                .Children(remesh ? Icon("remesh-drag", 18, 0xff292933) : Icon("pbr-drag", 17)))
        .OnCreate<UI::Element>([width, position, send, action](UI::Element& bar) {
            bar.SetCursorStyle("col-resize");
            bar.SetPointerHandler([weak = bar.weak_from_this(),
                                   action,
                                   width,
                                   position,
                                   send,
                                   start = std::optional<float>{},
                                   click = std::chrono::steady_clock::time_point{},
                                   moved = false,
                                   value = position](const UI::PointerEvent& event) mutable {
                using Type = UI::PointerEvent::Type;
                if (event.type_ == Type::DOWN &&
                    event.button_ == UI::PointerEvent::Button::PRIMARY) {
                    const bool reset = action == Command::REMESH_SPLIT &&
                        std::chrono::steady_clock::now() - click < std::chrono::milliseconds(400);
                    click = {};
                    if (reset) {
                        send(action, 500);
                        return true;
                    }
                    moved = false;
                    start = event.x_;
                    return true;
                }
                if (!start) {
                    return false;
                }
                if (event.type_ == Type::CANCEL || event.type_ == Type::UP) {
                    start.reset();
                    if (event.type_ == Type::CANCEL) {
                        if (auto strip = weak.lock()) {
                            strip->SetTransform(SkMatrix::I());
                        }
                        value = position;
                        send(action, -position);
                    } else if (value != position) {
                        send(action, value);
                    } else if (!moved) {
                        click = std::chrono::steady_clock::now();
                    }
                    return true;
                }
                if (event.type_ != Type::MOVE) {
                    return false;
                }
                const int next = std::clamp(
                    value + int(std::round((event.x_ - *start) * 1000.f / width)), 50, 950);
                if (next != value) {
                    moved = true;
                    value = next;
                    if (auto strip = weak.lock()) {
                        strip->SetTransform(
                            SkMatrix::Translate((value - position) * .001f * width, 0));
                    }
                    send(action, -value);
                }
                return true;
            });
        });
}
}
