/**
 * @file split-pane.cc
 * @brief Applies split pane weights and preferred minimums through Yoga flex sizing.
 */

#include "split-pane.h"

#include "../../attr/attributes.h"

#include <cmath>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kMinimumSizeAttribute[] = "minimum-size";
constexpr char kWeightAttribute[]      = "weight";

/**
 * @brief Keeps typical fractional weights above Yoga's unit floor for fractional flex growth.
 */
constexpr float kGrowScale = 1024;

}

/**
 * @brief Let Yoga compress preferred minimums proportionally when the viewport is too small.
 */
SplitPane::SplitPane() {
    EditLayout([](YGNodeRef node) {
        YGNodeStyleSetFlexBasis(node, 0);
        YGNodeStyleSetFlexGrow(node, kGrowScale);
        YGNodeStyleSetFlexShrink(node, 1);
    });
}

/**
 * @brief Parse the pane's split-axis sizing or delegate other attributes.
 * @param name XML or theme attribute.
 * @param value Attribute token.
 * @return True when the property was accepted.
 */
bool SplitPane::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kMinimumSizeAttribute || name == kWeightAttribute) {
        const auto size = Detail::ParseNumber(value);
        return size && (name == kMinimumSizeAttribute ? SetMinimumSize(*size) : SetWeight(*size));
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Store a preferred minimum that can compress when the window is constrained.
 * @param size Logical pixels along the split axis.
 * @return True for a representable supported size.
 */
bool SplitPane::SetMinimumSize(float size) {
    if (!std::isfinite(size) || size < 0 || size > 16384) {
        return false;
    }
    minimum_size_ = size;
    EditLayout([size](YGNodeRef node) { YGNodeStyleSetFlexBasis(node, size); });
    return true;
}

/**
 * @brief Return the preferred amount of always-visible content along the split axis.
 * @return Logical pixels before growth or compression.
 */
float SplitPane::GetMinimumSize() const noexcept {
    return minimum_size_;
}

/**
 * @brief Share extra space through the same Yoga weight used for drawing and hit testing.
 * @param weight Nonnegative relative weight.
 * @return True when the weight is within the supported range.
 */
bool SplitPane::SetWeight(float weight) {
    if (!std::isfinite(weight) || weight < 0 || weight > max_weight_) {
        return false;
    }
    weight_ = weight;
    EditLayout([weight](YGNodeRef node) { YGNodeStyleSetFlexGrow(node, weight * kGrowScale); });
    return true;
}

/**
 * @brief Expose the current weight so applications can persist the split layout.
 * @return Nonnegative relative weight.
 */
float SplitPane::GetWeight() const noexcept {
    return weight_;
}

}
