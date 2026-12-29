/**
 * @file carousel.cc
 * @brief Retains carousel pages and updates only those intersecting the viewport.
 */

#include "carousel.h"

#include "../../../backend/text-input-event.h"
#include "../basic/button.h"

#include "include/core/SkMatrix.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Number of decoration nodes preceding the logical page wrappers.
 */
constexpr std::size_t kNavigationCount = 3;

/**
 * @brief DOM event names used by the component.
 */
constexpr char kCurrentChanged[] = "current-changed";
constexpr char kFocus[]          = "focus";
constexpr char kBlur[]           = "blur";
constexpr char kKeyCommand[]     = "key-command";
constexpr char kNoSelection[]    = "-1";

/**
 * @brief Default fraction of the viewport occupied by the center card.
 */
constexpr double kCardFraction = .74;

/**
 * @brief Builder alignment that preserves the page's own size and transforms.
 * @param wrapper Wrapper.
 */
void ConfigureWrapper(ElementGroup& wrapper) {
    wrapper.EditLayout([](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, 0);
        YGNodeStyleSetPosition(node, YGEdgeTop, 0);
        YGNodeStyleSetAlignItems(node, YGAlignStretch);
        YGNodeStyleSetJustifyContent(node, YGJustifyCenter);
    });
}

}

/**
 * @brief Create the reusable navigation and keep it above the page wrappers.
 */
Carousel::Carousel()
    : previous_button_(std::make_shared<Button>()),
      next_button_(std::make_shared<Button>()),
      dots_(std::make_shared<ElementGroup>()) {
    EnableSparseChildLayout();
    SetClipToOutline(true);
    static_cast<void>(SetPhysicalBorder(2, SK_ColorTRANSPARENT));
    ElementStateStyle focus;
    focus.border_color_ = 0xFF91B9F1;
    static_cast<void>(SetStateStyle(ElementState::FOCUS, focus));
    ElementGroup::InsertChild(0, previous_button_);
    ElementGroup::InsertChild(1, next_button_);
    ElementGroup::InsertChild(2, dots_);
    SetLayoutChildren(GetChildren());
    for (const auto& control : GetChildren()) {
        control->SetZIndex(4);
        control->SetVisible(false);
    }
    AddEventListener(kKeyCommand, EventPhase::BUBBLE, [this](ViewEvent& event) {
        const auto& target = event.GetTarget();
        if (&target == previous_button_.get() || &target == next_button_.get() ||
            std::ranges::any_of(
                dots_->GetChildren(), [&](const auto& dot) { return dot.get() == &target; })) {
            if (const auto command = std::get_if<TextCommand>(&event.GetValue());
                command && HandleCommand(*command)) {
                event.PreventDefault();
            }
        }
    });
    for (const auto phase : {EventPhase::TARGET, EventPhase::BUBBLE}) {
        AddEventListener(kFocus, phase, [this](ViewEvent& event) {
            focused_ = event.GetTarget().weak_from_this();
            Rearm();
        });
        AddEventListener(kBlur, phase, [this](ViewEvent& event) {
            if (focused_.lock().get() == &event.GetTarget()) {
                focused_.reset();
            }
            Rearm();
        });
    }
}

/**
 * @brief Validate and update the effective configuration.
 * @param options Configuration for this request.
 * @return True if the change to options was accepted.
 */
bool Carousel::SetOptions(const CarouselOptions& options) {
    constexpr auto kDurationLimit = std::chrono::hours(24);
    if (!std::isfinite(options.slides_per_view_) || options.slides_per_view_ < 1 ||
        options.slides_per_view_ > 32 || !std::isfinite(options.space_between_) ||
        options.space_between_ < 0 || options.interval_.count() <= 0 ||
        options.interval_ > kDurationLimit || options.duration_.count() < 0 ||
        options.duration_ > kDurationLimit) {
        return false;
    }
    const bool arrangementChanged =
        options.direction_ != options_.direction_ || options.effect_ != options_.effect_ ||
        options.loop_ != options_.loop_ || options.centered_slides_ != options_.centered_slides_ ||
        options.slides_per_view_ != options_.slides_per_view_ ||
        options.space_between_ != options_.space_between_;
    options_ = options;
    if (arrangementChanged || (!options_.draggable_ && drag_anchor_)) {
        ResetPages(current_);
    } else {
        Rearm();
    }
    RefreshNavigation(true);
    return true;
}

/**
 * @brief Read the complete configuration for copying and updating it atomically.
 * @return The current options.
 */
const CarouselOptions& Carousel::GetOptions() const noexcept {
    return options_;
}

/**
 * @brief Install the typed observer while allowing a delivery to replace it safely.
 * @param callback Handler for subsequent notifications.
 */
void Carousel::SetOnCurrentChanged(SelectionChanged callback) {
    on_changed_ = callback ? std::make_shared<SelectionChanged>(std::move(callback)) : nullptr;
}

/**
 * @brief Report the number of pages without allocating or visiting children.
 * @return The current slide count.
 */
std::size_t Carousel::GetSlideCount() const noexcept {
    return GetChildren().size() - kNavigationCount;
}

/**
 * @brief Expose the original page view held by the layout wrapper.
 * @param index Zero-based position in the collection.
 * @return Shared element, or null if unavailable.
 */
std::shared_ptr<Element> Carousel::GetSlide(std::size_t index) const noexcept {
    if (index >= GetSlideCount()) {
        return {};
    }
    const auto content =
        static_cast<const ElementGroup&>(*GetChildren()[index + kNavigationCount]).GetChildren();
    return content.empty() ? nullptr : content.front();
}

/**
 * @brief Read the committed destination even while it is moving into view.
 * @return The matching position, or no value if unavailable.
 */
std::optional<std::size_t> Carousel::GetCurrentIndex() const noexcept {
    return current_;
}

/**
 * @brief Attach a detached child inside an independently transformed page wrapper.
 * @param index Zero-based position in the collection.
 * @param child Child.
 * @return True if the operation succeeds.
 */
bool Carousel::InsertChild(std::size_t index, std::shared_ptr<Element> child) {
    if (index == GetChildren().size()) {
        index = GetSlideCount();
    }
    if (index > GetSlideCount() || !child) {
        return false;
    }
    auto wrapper = std::make_shared<ElementGroup>();
    ConfigureWrapper(*wrapper);
    const auto previous = current_;
    if (!ElementGroup::InsertChild(index + kNavigationCount, wrapper)) {
        return false;
    }
    if (!wrapper->AddChild(std::move(child))) {
        static_cast<void>(ElementGroup::RemoveChild(*wrapper));
        return false;
    }
    SetChildPresented(*wrapper, false);
    current_ = previous ? *previous + (index <= *previous ? 1 : 0) : index;
    ResetPages(previous);
    return true;
}

/**
 * @brief Keep the selected child and the current visible wrappers through a reorder.
 * @param from From.
 * @param to To.
 * @return True if the operation succeeds.
 */
bool Carousel::MoveChild(std::size_t from, std::size_t to) {
    if (from >= GetSlideCount() || to >= GetSlideCount()) {
        return false;
    }
    if (from == to) {
        return true;
    }
    const auto remap = [from, to](std::size_t index) {
        if (index == from) {
            return to;
        }
        if (from < index && index <= to) {
            return index - 1;
        }
        if (to <= index && index < from) {
            return index + 1;
        }
        return index;
    };
    const auto previous = current_;
    if (!ElementGroup::MoveChild(from + kNavigationCount, to + kNavigationCount)) {
        return false;
    }
    current_ = remap(*current_);
    ResetPages(previous);
    return true;
}

/**
 * @brief Detach the original view so it can be used immediately in another container.
 * @param child Child.
 * @return Shared element, or null if unavailable.
 */
std::shared_ptr<Element> Carousel::RemoveChild(const Element& child) {
    const auto pages = GetChildren().subspan(kNavigationCount);
    const auto found = std::ranges::find_if(pages, [&](const auto& wrapper) {
        const auto contents = static_cast<const ElementGroup&>(*wrapper).GetChildren();
        return wrapper.get() == &child || (!contents.empty() && contents.front().get() == &child);
    });
    if (found == pages.end()) {
        return {};
    }
    const auto index     = static_cast<std::size_t>(found - pages.begin());
    const auto previous  = current_;
    const auto nextCount = GetSlideCount() - 1;
    if (nextCount == 0) {
        current_.reset();
    } else if (previous) {
        current_ = std::min(*previous - (*previous > index ? 1 : 0), nextCount - 1);
    }

    /*
     * The base can deliver pointer cancellation once the old wrapper is detached.
     */
    auto detached = std::static_pointer_cast<ElementGroup>(ElementGroup::RemoveChild(**found));
    const auto contents = detached->GetChildren();
    auto       content  = contents.empty() ? nullptr : detached->RemoveChild(*contents.front());
    ResetPages(previous, previous == index);
    return content;
}

/**
 * @brief Choose the highest index allowed by the visible page count and terminal alignment.
 * @return Final page index for the current item count.
 */
std::size_t Carousel::LastIndex() const noexcept {
    const auto count = GetSlideCount();
    if (count == 0) {
        return 0;
    }
    if (options_.effect_ != CarouselEffect::SLIDE || options_.centered_slides_ ||
        (options_.loop_ && options_.slides_per_view_ < count)) {
        return count - 1;
    }
    return count - std::min(count, static_cast<std::size_t>(options_.slides_per_view_));
}

/**
 * @brief Return a legal neighboring index in the configured boundary mode.
 * @param direction Direction of traversal.
 * @return The matching position, or no value if unavailable.
 */
std::optional<std::size_t> Carousel::Adjacent(int direction) const noexcept {
    if (!current_ || LastIndex() == 0 ||
        (!options_.loop_ && (direction < 0 ? *current_ == 0 : *current_ == LastIndex()))) {
        return {};
    }
    return Wrap(static_cast<std::int64_t>(*current_) + direction);
}

/**
 * @brief Wrap track coordinates including positions on the negative side of page zero.
 * @param index Zero-based position in the collection.
 * @return Index adjusted for circular navigation.
 */
std::size_t Carousel::Wrap(std::int64_t index) const noexcept {
    const auto count     = static_cast<std::int64_t>(GetSlideCount());
    const auto remainder = index % count;
    return static_cast<std::size_t>(remainder < 0 ? remainder + count : remainder);
}

/**
 * @brief Select a valid anchor and use the shortest direction when looping.
 * @param index Zero-based position in the collection.
 * @param animate Animate.
 * @return True if the operation succeeds.
 */
bool Carousel::To(std::size_t index, bool animate) {
    if (!current_ || index > LastIndex()) {
        return false;
    }
    double destination = static_cast<double>(index);
    if (options_.loop_ && LastIndex() != 0) {
        const auto count = static_cast<double>(GetSlideCount());
        destination += std::round((position_ - destination) / count) * count;
    }
    Select(index, destination, animate);
    return true;
}

/**
 * @brief Select the previous page, retaining the requested direction across the seam.
 * @return True if the operation succeeds.
 */
bool Carousel::Prev() {
    return Step(-1);
}

/**
 * @brief Select the next page, retaining the requested direction across the seam.
 * @return True if the operation succeeds.
 */
bool Carousel::Next() {
    return Step(1);
}

/**
 * @brief Coalesce rapid page advances while keeping single-step wrap direction.
 * @param direction Direction of traversal.
 * @return True if the operation succeeds.
 */
bool Carousel::Step(int direction) {
    const auto index = Adjacent(direction);
    if (!index) {
        return false;
    }
    const auto destination = destination_ + direction;
    if (options_.loop_ && std::abs(destination - position_) > 1.001) {
        return To(*index);
    }
    Select(*index, destination, true);
    return true;
}

/**
 * @brief Dispatch one logical selection change independently of animation frames.
 * @param previous State before the update.
 */
void Carousel::NotifySelection(std::optional<std::size_t> previous) {
    const auto retained = weak_from_this().lock();
    const auto selected = current_;
    const auto callback = on_changed_;
    if (HasEventSubscriber(kCurrentChanged)) {
        static_cast<void>(
            EmitEvent(kCurrentChanged, selected ? std::to_string(*selected) : kNoSelection));
    }
    if (callback) {
        (*callback)(selected, previous);
    }
}

/**
 * @brief Retarget from the currently presented position without sampling a new clock.
 * @param index Zero-based position in the collection.
 * @param destination Destination.
 * @param animate Animate.
 */
void Carousel::Select(std::size_t index, double destination, bool animate) {
    const auto previous = current_;
    const auto next     = static_cast<double>(index);
    if (!options_.loop_) {
        destination = next;
    }
    if (current_ == index && destination_ == destination && transition_start_ && animate) {
        return;
    }
    current_            = index;
    const auto distance = std::abs(destination - position_);
    if (animate && viewport_.width() > 0 && viewport_.height() > 0 &&
        options_.duration_.count() > 0 && !GetWindowAppearance().reduced_motion_ &&
        distance > .001) {
        /*
         * A late press can restart the easing, but starts at the exact pose currently visible.
         */
        start_position_   = position_;
        destination_      = destination;
        transition_start_ = Window::Clock::now();
        if (options_.effect_ == CarouselEffect::FADE && distance > 1.001) {
            fade_source_   = Wrap(static_cast<std::int64_t>(std::llround(position_)));
            fade_progress_ = 0;
        } else {
            fade_source_.reset();
        }
    } else {
        position_ = destination_ = next;
        transition_start_.reset();
        fade_source_.reset();
    }
    Rearm();
    RefreshSlides();
    RefreshNavigation(false);
    InvalidateAppearance();
    if (previous != current_) {
        NotifySelection(previous);
    }
}

/**
 * @brief Settle an in-flight pose after its collection or layout options change.
 * @param previous State before the update.
 * @param selectedRemoved Selected removed.
 */
void Carousel::ResetPages(std::optional<std::size_t> previous, bool selectedRemoved) {
    current_ =
        GetSlideCount() ? std::optional(std::min(current_.value_or(0), LastIndex())) : std::nullopt;
    position_ = destination_ = static_cast<double>(current_.value_or(0));
    transition_start_.reset();
    fade_source_.reset();
    dragging_ = false;
    drag_anchor_.reset();
    Rearm();
    RefreshSlides();
    RefreshNavigation(false);
    if (selectedRemoved || previous != current_) {
        NotifySelection(previous);
    }
}

/**
 * @brief Read the viewport in logical pixels, independently of the backing scale.
 */
void Carousel::OnLayout() {
    const auto bounds = GetContentBounds();
    if (viewport_ != bounds) {
        viewport_ = bounds;
        RefreshSlides();
        RefreshNavigation(false);
        LayoutNavigation();
    }
}

/**
 * @brief Return the main-axis width or height of the current content box.
 * @return Length of the content along the layout axis.
 */
double Carousel::Extent() const noexcept {
    return options_.direction_ == CarouselDirection::HORIZONTAL ? viewport_.width()
                                                                : viewport_.height();
}

/**
 * @brief Resolve the page width while respecting both the gap and visible page count.
 * @return Length of one page along the scrolling axis.
 */
double Carousel::SlideExtent() const noexcept {
    if (options_.effect_ == CarouselEffect::FADE) {
        return Extent();
    }
    if (options_.effect_ == CarouselEffect::CARD) {
        return Extent() * kCardFraction;
    }
    const auto visible = std::clamp(
        static_cast<double>(GetSlideCount()), 1., static_cast<double>(options_.slides_per_view_));
    const auto gap = std::min(static_cast<double>(options_.space_between_), Extent() / visible / 2);
    return (Extent() - (visible - 1) * gap) / visible;
}

/**
 * @brief Derive the track step from the slide size and usable gap.
 * @return Distance between successive item origins.
 */
double Carousel::Pitch() const noexcept {
    if (options_.effect_ == CarouselEffect::FADE) {
        return Extent();
    }
    if (options_.effect_ == CarouselEffect::CARD) {
        return SlideExtent() * .73 +
               std::min(static_cast<double>(options_.space_between_), Extent() * .08);
    }
    return SlideExtent() +
           std::min(
               static_cast<double>(options_.space_between_),
               Extent() / std::min<double>(options_.slides_per_view_, GetSlideCount()) / 2);
}

/**
 * @brief Apply logical poses to intersecting wrappers and keep hidden pages out of Yoga.
 */
void Carousel::RefreshSlides() {
    const auto           pages = GetChildren().subspan(kNavigationCount);
    decltype(presented_) visible;
    std::array<std::size_t, std::tuple_size_v<decltype(visible)>> indices{};
    std::size_t                                                   count = 0;
    if (!pages.empty() && Extent() > 0) {
        const auto bounds     = GetContentBounds();
        const auto fade       = options_.effect_ == CarouselEffect::FADE;
        const auto card       = options_.effect_ == CarouselEffect::CARD;
        const auto horizontal = options_.direction_ == CarouselDirection::HORIZONTAL;
        const auto size       = SlideExtent();
        const auto pitch      = Pitch();
        const auto origin =
            !fade && (card || options_.centered_slides_) ? (Extent() - size) / 2 : 0.;
        const auto apply =
            [&](std::size_t index, double offset, float opacity, double distance, int z) {
                const auto& wrapper = pages[index];
                if (opacity <= .001f || count == visible.size() ||
                    std::find(visible.begin(), visible.begin() + count, wrapper) !=
                        visible.begin() + count) {
                    return;
                }
                indices[count]   = index;
                visible[count++] = wrapper;
                auto&      page  = *wrapper;
                const auto dims  = horizontal ? SkSize::Make(size, viewport_.height())
                                              : SkSize::Make(viewport_.width(), size);
                const auto frame = page.GetBounds();
                if (frame.width() != dims.width() || frame.height() != dims.height()) {
                    static_cast<void>(page.SetSize(dims));
                }
                const auto scale  = card ? 1.f - .16f * std::min(1., std::abs(distance)) : 1.f;
                auto       matrix = SkMatrix::Scale(scale, scale);
                matrix.postTranslate(
                    bounds.x() + (horizontal ? offset : 0), bounds.y() + (horizontal ? 0 : offset));
                static_cast<void>(page.SetTransform(matrix));
                static_cast<void>(page.SetOpacity(opacity));
                page.SetZIndex(z);
                SetChildPresented(page, true);
            };
        if (fade_source_ && fade) {
            apply(*fade_source_, 0, 1, 0, 0);
            apply(*current_, 0, static_cast<float>(fade_progress_), 0, 1);
        } else if (fade) {
            const auto begin  = static_cast<std::int64_t>(std::floor(position_));
            const auto amount = std::clamp(position_ - begin, 0., 1.);
            const auto left   = Wrap(begin);
            const auto right  = Wrap(begin + 1);
            if (amount > 0 && *current_ == left) {
                apply(right, 0, 1, 0, 0);
                apply(left, 0, static_cast<float>(1 - amount), 0, 1);
            } else {
                apply(left, 0, 1, 0, 0);
                apply(right, 0, static_cast<float>(amount), 0, 1);
            }
        } else {
            auto track = position_;
            if (!options_.loop_ && !card && !options_.centered_slides_ && LastIndex() > 0) {
                const auto last     = static_cast<double>(LastIndex());
                const auto previous = last - 1;
                if (track > previous) {
                    /*
                     * Keep the final partial step moving until the easing reaches its endpoint.
                     */
                    const auto end = static_cast<double>(pages.size()) - options_.slides_per_view_;
                    track          = previous + (track - previous) * (end - previous);
                }
            }
            const auto first =
                static_cast<std::int64_t>(std::floor(track - (size + origin) / pitch)) + 1;
            const auto last =
                static_cast<std::int64_t>(std::ceil(track + (Extent() - origin) / pitch));
            const bool wrap = options_.loop_ && LastIndex() != 0;
            for (auto i = first; i < last; ++i) {
                if (!wrap && (i < 0 || i >= static_cast<std::int64_t>(pages.size()))) {
                    continue;
                }
                const auto   index    = Wrap(i);
                const double distance = i - track;
                const auto   period   = static_cast<std::int64_t>(pages.size());
                const auto   overlap  = [&](std::int64_t ordinal) {
                    const auto edge = origin + (ordinal - track) * pitch;
                    return std::min(Extent(), edge + size) - std::max(0., edge);
                };
                if (wrap && ((i + period < last && overlap(i + period) > overlap(i)) ||
                             (i - period >= first && overlap(i - period) >= overlap(i)))) {
                    continue;
                }
                const auto alpha = card ? 1.f - .23f * std::min(1., std::abs(distance)) : 1.f;
                apply(
                    index,
                    origin + distance * pitch,
                    alpha,
                    distance,
                    card && std::abs(distance) < .5 ? 2 : 0);
            }
        }
    }
    std::sort(indices.begin(), indices.begin() + count);
    std::array<std::shared_ptr<Element>, kNavigationCount + std::tuple_size_v<decltype(visible)>>
        layout{previous_button_, next_button_, dots_};
    for (std::size_t i = 0; i < count; ++i) {
        layout[kNavigationCount + i] = pages[indices[i]];
    }
    SetLayoutChildren(std::span(layout).first(kNavigationCount + count));
    auto       retiring     = std::exchange(presented_, std::move(visible));
    const auto retiredCount = std::exchange(presented_count_, count);
    for (std::size_t i = 0; i < retiredCount; ++i) {
        const auto end = presented_.begin() + presented_count_;
        if (std::find(presented_.begin(), end, retiring[i]) == end) {
            SetChildPresented(*retiring[i], false);
        }
    }
}

}
