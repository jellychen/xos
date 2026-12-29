/**
 * @file split-pane.h
 * @brief Declares the Yoga content pane used by SplitView.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_SPLIT_PANE_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_SPLIT_PANE_H

#include "../../base/element-group.h"

namespace XOS::UI {

/**
 * @brief Holds application content and allots a share of a split layout's remaining space.
 */
class SplitPane final : public ElementGroup {
public:

    /**
     * @brief Initialize a pane with equal default weight and no preferred minimum.
     */
    SplitPane();

    /**
     * @brief Set the pane's preferred minimum, weight or common view property.
     * @param name XML or theme property.
     * @param value Attribute token.
     * @return True when the property is valid.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Set the space reserved before the remaining split axis is apportioned.
     * @param size Logical pixels between zero and 16384. It may shrink in a smaller viewport.
     * @return True when the size is valid.
     */
    bool SetMinimumSize(float size);

    /**
     * @brief Read the pane's preferred minimum size along the split axis.
     * @return Logical pixels.
     */
    [[nodiscard]] float GetMinimumSize() const noexcept;

    /**
     * @brief Change the proportional share of the remaining space.
     * @param weight Finite value from zero through 1000000. Zero reserves only the minimum.
     * @return True when the weight is valid.
     */
    bool SetWeight(float weight);

    /**
     * @brief Read the current weight, including changes from divider interaction.
     * @return Nonnegative proportional weight.
     */
    [[nodiscard]] float GetWeight() const noexcept;

private:

    friend class SplitView;

    /**
     * @brief Maximum supported layout share for one pane.
     */
    static constexpr float max_weight_ = 1000000;

    /**
     * @brief Preferred initial extent along the split axis, expressed as the Yoga flex basis.
     */
    float minimum_size_ = 0;

    /**
     * @brief Share of the available space beyond the pane's preferred minimum.
     */
    float weight_ = 1;
};

}

#endif
