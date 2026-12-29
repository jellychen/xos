/**
 * @file carousel-options.h
 * @brief Configures the layout, input and playback of a carousel.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_CAROUSEL_OPTIONS_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_CAROUSEL_OPTIONS_H

#include "../../animation/easing.h"

#include "include/core/SkColor.h"

#include <chrono>

namespace XOS::UI {

/**
 * @brief Axis along which the slides advance.
 */
enum class CarouselDirection {
    /**
     * @brief Horizontal carousel direction for the carousel options.
     */
    HORIZONTAL,

    /**
     * @brief Vertical carousel direction for the carousel options.
     */
    VERTICAL
};

/**
 * @brief Presentation used to move between pages.
 */
enum class CarouselEffect {
    /**
     * @brief Slide carousel effect for the carousel options.
     */
    SLIDE,

    /**
     * @brief Fade carousel effect for the carousel options.
     */
    FADE,

    /**
     * @brief Card carousel effect for the carousel options.
     */
    CARD
};

/**
 * @brief Edge on which to place the page indicators.
 */
enum class CarouselDotPlacement {
    /**
     * @brief Top carousel dot placement for the carousel options.
     */
    TOP,

    /**
     * @brief Bottom carousel dot placement for the carousel options.
     */
    BOTTOM,

    /**
     * @brief Left carousel dot placement for the carousel options.
     */
    LEFT,

    /**
     * @brief Right carousel dot placement for the carousel options.
     */
    RIGHT
};

/**
 * @brief Layout, playback, input and overlay colors shared by XML and native callers.
 */
struct CarouselOptions {
    /**
     * @brief Direction of navigation and dragging.
     */
    CarouselDirection direction_ = CarouselDirection::HORIZONTAL;

    /**
     * @brief Transition applied when the current page changes.
     */
    CarouselEffect effect_ = CarouselEffect::SLIDE;

    /**
     * @brief Position of the page indicators independently of the navigation axis.
     */
    CarouselDotPlacement dot_placement_ = CarouselDotPlacement::BOTTOM;

    /**
     * @brief Continue from the last selectable page to the first and vice versa.
     */
    bool loop_ = true;

    /**
     * @brief Advance when the active carousel is idle.
     */
    bool autoplay_ = false;

    /**
     * @brief Accept a primary-button drag from passive page content.
     */
    bool draggable_ = false;

    /**
     * @brief Accept directional keys while the carousel or its navigation has focus.
     */
    bool keyboard_ = true;

    /**
     * @brief Accept scrolling on the main axis to change page.
     */
    bool mousewheel_ = false;

    /**
     * @brief Show the previous and next buttons when there are multiple pages.
     */
    bool show_arrows_ = false;

    /**
     * @brief Show selectable page indicators when there are multiple pages.
     */
    bool show_dots_ = true;

    /**
     * @brief Use short bars for page indicators in place of round dots.
     */
    bool line_dots_ = false;

    /**
     * @brief Select a page when its indicator is hovered.
     */
    bool hover_dots_ = false;

    /**
     * @brief Position the selected slide at the center of the viewport.
     */
    bool centered_slides_ = false;

    /**
     * @brief Number of slides across the viewport in slide mode, from 1 to 32.
     */
    float slides_per_view_ = 1;

    /**
     * @brief Gap between adjacent slides in logical pixels.
     */
    float space_between_ = 0;

    /**
     * @brief Idle time between automatic advances, from 1 ms through 24 hours.
     */
    std::chrono::milliseconds interval_{5000};

    /**
     * @brief Duration of a page change, from 0 ms through 24 hours.
     */
    std::chrono::milliseconds duration_{300};

    /**
     * @brief Interpolation applied to a page change.
     */
    Easing easing_ = Easing::EaseOut();

    /**
     * @brief Solid overlay button and indicator-rail color, including alpha.
     */
    SkColor navigation_background_ = 0xB51B2028;

    /**
     * @brief Arrow glyph and selected indicator color.
     */
    SkColor navigation_color_ = SK_ColorWHITE;

    /**
     * @brief Unselected indicator color.
     */
    SkColor indicator_color_ = 0x80FFFFFF;
};

}

#endif
