/**
 * @file view-filter.h
 * @brief Color filter applied to the completed image of a view or view group.
 */

#ifndef NXR_RENDER_VIEW_VIEW_FILTER_H
#define NXR_RENDER_VIEW_VIEW_FILTER_H

namespace XOS::Nerion {

/**
 * @brief Color filter applied to the completed image of a view or view group.
 */
class ViewFilter final {
public:

    /**
     * @brief Supported shader operations. Each operation uses a normalized amount.
     */
    enum class Kind {
        /**
         * @brief Converts the layer toward its luminance.
         */
        GRAYSCALE,

        /**
         * @brief Scales the color and alpha of the completed layer.
         */
        OPACITY,
    };

    /**
     * @brief Blend toward luminance. Zero preserves the original color and one is fully grayscale.
     * @param amount Grayscale mix in [0, 1].
     * @return Color filter for a completed view.
     */
    [[nodiscard]] static ViewFilter Grayscale(float amount = 1.0f);

    /**
     * @brief Scale the entire group's premultiplied color and alpha by an amount in [0, 1].
     * @param amount Group opacity in [0, 1].
     * @return Alpha filter for a completed view.
     */
    [[nodiscard]] static ViewFilter Opacity(float amount);

    /**
     * @brief Identify the shader operation.
     */
    [[nodiscard]] Kind GetKind() const noexcept {
        return kind_;
    }

    /**
     * @brief Return the normalized operation amount.
     */
    [[nodiscard]] float Amount() const noexcept {
        return amount_;
    }

private:

    /**
     * @brief Validate the normalized amount before constructing the immutable filter.
     * @param kind Operation applied by the compositor.
     * @param amount Normalized amount validated during construction.
     */
    ViewFilter(Kind kind, float amount);

    /**
     * @brief Operation to apply when the layer is composited.
     */
    Kind kind_;

    /**
     * @brief Operation strength in [0, 1].
     */
    float amount_;
};

}  // namespace XOS::Nerion
#endif
