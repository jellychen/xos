/**
 * @file blend-operator.h
 * @brief Premultiplied Porter-Duff compositing for raster targets.
 */

#ifndef XOS_PICASSO_CORE_BLEND_OPERATOR_H
#define XOS_PICASSO_CORE_BLEND_OPERATOR_H

namespace XOS::Picasso {

/**
 * @brief Determines which source and destination contributions survive under coverage.
 */
enum class BlendOperator {
    /**
     * @brief Clears covered destination.
     */
    CLEAR,

    /**
     * @brief Replaces covered destination with the source.
     */
    SOURCE,

    /**
     * @brief Draws source in front of the destination.
     */
    SOURCE_OVER,

    /**
     * @brief Draws source where the destination is present.
     */
    SOURCE_IN,

    /**
     * @brief Draws source where the destination is absent.
     */
    SOURCE_OUT,

    /**
     * @brief Replaces the destination's covered area while preserving destination opacity.
     */
    SOURCE_ATOP,

    /**
     * @brief Keeps the destination.
     */
    DESTINATION,

    /**
     * @brief Draws source behind the destination.
     */
    DESTINATION_OVER,

    /**
     * @brief Keeps destination where source is present.
     */
    DESTINATION_IN,

    /**
     * @brief Keeps destination where source is absent.
     */
    DESTINATION_OUT,

    /**
     * @brief Preserves source opacity and draws destination in front.
     */
    DESTINATION_ATOP,

    /**
     * @brief Keeps the portions of source and destination outside their overlap.
     */
    XOR,

    /**
     * @brief Adds source and destination channels with saturation.
     */
    ADD,

    /**
     * @brief Adds source while restricting source coverage to the remaining destination alpha.
     */
    SATURATE,

    /**
     * @brief Multiplies the two straight color components.
     */
    MULTIPLY,

    /**
     * @brief Multiplies the complements of the two colors and inverts the result.
     */
    SCREEN,

    /**
     * @brief Uses multiply or screen according to backdrop brightness.
     */
    OVERLAY,

    /**
     * @brief Selects the darker component in each channel.
     */
    DARKEN,

    /**
     * @brief Selects the lighter component in each channel.
     */
    LIGHTEN,

    /**
     * @brief Lightens the backdrop according to the source.
     */
    COLOR_DODGE,

    /**
     * @brief Darkens the backdrop according to the source.
     */
    COLOR_BURN,

    /**
     * @brief Uses multiply or screen according to source brightness.
     */
    HARD_LIGHT,

    /**
     * @brief Modulates backdrop contrast according to source brightness.
     */
    SOFT_LIGHT,

    /**
     * @brief Uses the absolute difference between the two components.
     */
    DIFFERENCE,

    /**
     * @brief Combines components with lower contrast than difference.
     */
    EXCLUSION,

    /**
     * @brief Uses source hue with backdrop saturation and luminosity.
     */
    HSL_HUE,

    /**
     * @brief Uses source saturation with backdrop hue and luminosity.
     */
    HSL_SATURATION,

    /**
     * @brief Uses source hue and saturation with backdrop luminosity.
     */
    HSL_COLOR,

    /**
     * @brief Uses source luminosity with backdrop hue and saturation.
     */
    HSL_LUMINOSITY,
};

}

#endif
