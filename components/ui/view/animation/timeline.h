/**
 * @file timeline.h
 * @brief Exposes typed sequence and overlap for component animations.
 */

#ifndef NXR_UI_VIEW_ANIMATION_TIMELINE_PLAYBACK_H
#define NXR_UI_VIEW_ANIMATION_TIMELINE_PLAYBACK_H

#include "animate.h"
#include "timeline-clip-settings.h"

#include <concepts>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::UI {

/**
 * @brief Builds a sequence of component animations on a single native frame clock.
 * @details Add clips in sequence or place them at explicit positions. Playback captures source
 *          values when compiled and keeps weak references to the target components. Each target
 *          is sampled from its first start through its final endpoint.
 */
class Timeline final {
public:

    /**
     * @brief Use a shared-owned element as the native timing and lifetime owner.
     * @param clock Common ancestor of the components animated by the timeline.
     */
    explicit Timeline(Element& clock) noexcept;

    /**
     * @brief Prevent copying of the timeline instance.
     */
    Timeline(const Timeline&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    Timeline& operator=(const Timeline&) = delete;

    /**
     * @brief Use the default initial state of the timeline.
     */
    Timeline(Timeline&&) noexcept = default;

    /**
     * @brief Replace the state of this instance with the supplied state.
     * @return A reference to this instance.
     */
    Timeline& operator=(Timeline&&) noexcept = default;

    /**
     * @brief Append a clip or place it at an absolute time for parallel playback.
     * @param target Shared-owned element in the timing owner's subtree.
     * @param values Explicit endpoints to sample for this clip.
     * @param options Per-clip duration, delay, easing, finite iterations and direction.
     * @param position Absolute offset from the start. An empty offset appends after the last clip.
     * @return This timeline, allowing successive Add calls in one expression.
     */
    Timeline& Add(
        Element&                                 target,
        const AnimationValues&                   values,
        const AnimationOptions&                  options  = {},
        std::optional<std::chrono::milliseconds> position = std::nullopt);

    /**
     * @brief Place a single clip at a named or relative position.
     * @param target Shared-owned element in the timing owner's subtree.
     * @param values Explicit endpoints to sample for this clip.
     * @param options Per-clip playback settings.
     * @param position Label, "<" for the previous end, or "<<" for the previous start.
     *                 Add a "+=N" or "-=N" suffix in whole milliseconds. A bare suffix
     *                 is relative to the timeline end.
     * @return This timeline. An unresolved or out-of-range position makes it unplayable.
     */
    template <std::convertible_to<std::string_view> Position>
    Timeline& Add(
        Element&                target,
        const AnimationValues&  values,
        const AnimationOptions& options,
        const Position&         position) {
        Element* targets[] = {&target};
        return AddAt(targets, values, options, {}, std::string_view(position));
    }

    /**
     * @brief Place a simultaneous or staggered batch relative to the same timeline position.
     * @param targets Borrowed ordered targets in the timing owner's subtree.
     * @param values Explicit endpoints shared by the whole batch.
     * @param options Per-target duration, delay, easing, finite iterations and direction.
     * @param stagger Offset between successive starts from the chosen origin.
     * @param position Absolute batch offset, or empty to start at the timeline's current end.
     * @return This timeline for fluent configuration. An empty batch leaves it unchanged.
     */
    Timeline& Add(
        std::span<Element* const>                targets,
        const AnimationValues&                   values,
        const AnimationOptions&                  options  = {},
        Stagger                                  stagger  = {},
        std::optional<std::chrono::milliseconds> position = std::nullopt);

    /**
     * @brief Place a staggered batch at a named or relative position.
     * @param targets Borrowed ordered targets in the timing owner's subtree.
     * @param values Explicit endpoints shared by the batch.
     * @param options Per-target playback settings.
     * @param stagger Offset between successive starts from the chosen origin.
     * @param position Label or relative expression, as for a single clip.
     * @return This timeline for fluent configuration.
     */
    template <std::convertible_to<std::string_view> Position>
    Timeline& Add(
        std::span<Element* const> targets,
        const AnimationValues&    values,
        const AnimationOptions&   options,
        Stagger                   stagger,
        const Position&           position) {
        return AddAt(targets, values, options, stagger, std::string_view(position));
    }

    /**
     * @brief Name a position for subsequent Add calls without extending playback.
     * @param name Nonempty label without a leading '<' or embedded '+=' or '-=' operators.
     * @param position Absolute offset from zero, or empty for the current timeline end.
     * @return This timeline. Defining a label again updates it for subsequent calls.
     */
    Timeline& Label(
        std::string_view                         name,
        std::optional<std::chrono::milliseconds> position = std::nullopt);

    /**
     * @brief Read the end of the last clip, including delay and repeated traversals.
     * @return Length of the timeline in milliseconds.
     */
    [[nodiscard]] std::chrono::milliseconds GetDuration() const noexcept;

    /**
     * @brief Compile the clips against current properties and begin playback on the chosen clock.
     * @param complete Optional callback invoked once when the whole timeline completes.
     * @return Group handle, or an empty handle when clips or their timing owner are invalid.
     * @details A successful new Play call replaces previous playback of this timeline.
     */
    [[nodiscard]] AnimationHandle Play(std::function<void(Element&)> complete = {});

    /**
     * @brief Compile the current clips and stage playback until the returned handle is played.
     * @param complete Optional callback invoked once when the whole timeline completes.
     * @return Staged handle, or an empty handle when clips or their timing owner are invalid.
     * @details Captures source values and replaces the previous handle on success.
     */
    [[nodiscard]] AnimationHandle Prepare(std::function<void(Element&)> complete = {});

private:

    /**
     * @brief Resolve a position and stage clips at the resulting absolute time.
     * @param targets Ordered elements to animate.
     * @param values Explicit endpoints shared by the batch.
     * @param options Per-target playback settings.
     * @param stagger Offset between adjacent start groups.
     * @param position Named or relative position before local delays.
     * @return This timeline for fluent configuration.
     */
    Timeline& AddAt(
        std::span<Element* const> targets,
        const AnimationValues&    values,
        const AnimationOptions&   options,
        Stagger                   stagger,
        std::string_view          position);

    /**
     * @brief Compile all clips into a single animation registry entry.
     * @param autoplay True to begin playback immediately.
     * @param complete Optional callback for completion of the whole sequence.
     * @return Handle to the staged or playing sequence.
     */
    [[nodiscard]] AnimationHandle Start(bool autoplay, std::function<void(Element&)> complete);

    /**
     * @brief Resolve a named or relative position against the staged clips.
     * @param position Position expression to resolve.
     * @return Absolute offset in the supported time range, or empty for invalid input.
     */
    [[nodiscard]] std::optional<std::chrono::milliseconds> ResolvePosition(
        std::string_view position) const;

    /**
     * @brief Check that a component can use the timing owner's native frame clock.
     * @param target Proposed child, or null for an expired reference.
     * @param clock Animation's timing subtree root.
     * @return True when the target is the clock or one of its descendants.
     */
    [[nodiscard]] static bool Contains(const Element* target, const Element& clock) noexcept;

    /**
     * @brief One clip staged for compilation when playback begins.
     */
    struct Clip {
        /**
         * @brief Weak target in the timing owner's subtree.
         */
        std::weak_ptr<Element> target_;

        /**
         * @brief Index of the batch supplying this target's values and local timing.
         */
        std::size_t batch_;

        /**
         * @brief Clip's absolute position before applying its own delay.
         */
        std::chrono::milliseconds position_;
    };

    /**
     * @brief Lifetime and native clock owner for the whole sequence.
     */
    std::weak_ptr<Element> clock_;

    /**
     * @brief Staged clips in insertion order.
     */
    std::vector<Clip> clips_;

    /**
     * @brief Immutable clip settings stored once per nonempty Add call.
     */
    std::vector<Detail::TimelineClipSettings> batches_;

    /**
     * @brief End of the last staged clip.
     */
    std::chrono::milliseconds duration_{};

    /**
     * @brief Placement before the individual delay of the most recently added clip or batch.
     */
    std::chrono::milliseconds previous_start_{};

    /**
     * @brief End of the most recently added clip or batch, including delay and iterations.
     */
    std::chrono::milliseconds previous_end_{};

    /**
     * @brief Named positions resolved when later clips are added.
     */
    std::map<std::string, std::chrono::milliseconds, std::less<>> labels_;

    /**
     * @brief Last successfully started playback, retained for replacement.
     */
    AnimationHandle playback_;

    /**
     * @brief False once a staged clip contains an invalid target, value or time range.
     */
    bool valid_ = true;
};

/**
 * @brief Create an empty timeline tied to the component's native frame clock.
 * @param clock Shared-owned ancestor of all animated components.
 * @return Timeline builder ready to accept clips.
 */
[[nodiscard]] Timeline CreateTimeline(Element& clock) noexcept;

}

#endif
