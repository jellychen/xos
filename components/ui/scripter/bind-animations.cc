/**
 * @file bind-animations.cc
 * @brief Exposes the native animation scheduler without a JavaScript frame loop.
 */

#include "dom-node.h"

namespace XOS::Interpreter {

/**
 * @brief Convert integer script time offsets for the existing native animation clock.
 */
template <>
struct ValueConverter<std::chrono::milliseconds> {
    /**
     * @brief Reject non-integral and out-of-range offsets before sampling the track.
     * @param value Time in milliseconds from the first traversal.
     * @return Typed offset consumed by AnimationHandle::Seek.
     * @throws std::exception If the argument is not an integral millisecond count.
     */
    static std::chrono::milliseconds FromValue(const Value& value) {
        return std::chrono::milliseconds(
            XOS::Interpreter::FromValue<std::chrono::milliseconds::rep>(value));
    }
};

}

namespace XOS::UI::Scripter::Detail {

/**
 * @brief Schedule an animation using the native declaration parser.
 * @param declaration Property and timing expressions.
 * @return Shared controls with a weak animation target.
 * @throws std::invalid_argument If the declaration cannot be scheduled.
 */
std::shared_ptr<AnimationHandle> DomNode::Animate(std::string declaration) {
    /*
     * Only install a per-sample hook when a listener is already present. The
     * track retains no script references. Normal event teardown also covers a
     * removed target or a session that ends before native playback stops.
     */
    auto target = Require();
    auto group  = target->Animate();
    if (target->HasEventSubscriber("animation-update")) {
        group.OnUpdate(
            [](Element& view, double progress) { view.EmitEvent("animation-update", progress); });
    }
    auto animation = group.Play(declaration);
    if (!animation) {
        throw std::invalid_argument("Invalid animation: " + declaration);
    }
    return std::make_shared<AnimationHandle>(animation);
}

/**
 * @brief Register controls for native animations.
 * @param js Borrowed destination interpreter.
 * @param api Unpublished namespace for the animation prototype.
 */
void BindAnimations(Engine& js, Interpreter::Object& api) {
    /*
     * Use the native weak handle as the registered receiver.
     */
    using A = AnimationHandle;
    js.BindClass(
        "Animation",
        []() -> std::shared_ptr<A> {
            throw std::invalid_argument("Use element.Animate");
    },
        {{"Pause", &A::Pause},
         {"Play", &A::Play},
         {"Reset", &A::Reset},
         {"Cancel", &A::Cancel},
         {"SeekProgress", &A::SeekProgress},
         {"Resume", &A::Resume},
         {"Seek", &A::SeekProgress},
         {"SeekMs", &A::Seek},
         {"Restart", &A::Restart},
         {"Stop", &A::Stop},
         {"Complete", &A::Complete},
         {"IsPaused", &A::IsPaused}},
        &api);
}
}
