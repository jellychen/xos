/**
 * @file control-access.cc
 * @brief Adapts shared method names across different native component families.
 */

#include "dom-node.h"
#include "../view/views.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI::Scripter::Detail {

/**
 * @brief Read committed text while excluding password contents.
 * @return Current value copied from the live control.
 * @throws std::exception On a retired or incompatible component.
 */
std::string DomNode::GetText() const {
    auto view = Require();
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    if (auto label = std::dynamic_pointer_cast<Label>(view)) {
        return std::string(label->GetText());
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TEXT_FIELD)
    if (auto field = std::dynamic_pointer_cast<TextField>(view);
        field && field->GetInputType() != TextField::InputType::PASSWORD) {
        return field->GetText();
    }
#endif
    throw std::invalid_argument("GetText unsupported on this control");
}

/**
 * @brief Read a numeric control value.
 * @return Current value copied from the live control.
 * @throws std::exception On a retired or incompatible component.
 */
double DomNode::GetValue() const {
    auto view = Require();
#if !defined(XOS_UI_DISABLE_VIEW_PROGRESS_BAR)
    if (auto bar = std::dynamic_pointer_cast<ProgressBar>(view)) {
        return bar->GetValue();
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SPIN_BOX)
    if (auto spin = std::dynamic_pointer_cast<SpinBox>(view)) {
        return spin->GetValue();
    }
#endif
    throw std::invalid_argument("GetValue unsupported on this control");
}

/**
 * @brief Update a numeric control through its native range validator.
 * @param value Native value argument.
 * @return Native validation result.
 * @throws std::exception On a retired or incompatible component.
 */
bool DomNode::SetValue(double value) const {
    auto view = Require();
#if !defined(XOS_UI_DISABLE_VIEW_PROGRESS_BAR)
    if (auto bar = std::dynamic_pointer_cast<ProgressBar>(view)) {
        if (!std::isfinite(value)) {
            return false;
        }
        bar->SetValue(static_cast<float>(std::clamp(value, 0., 1.)));
        return true;
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SPIN_BOX)
    if (auto spin = std::dynamic_pointer_cast<SpinBox>(view)) {
        return spin->SetValue(value);
    }
#endif
    throw std::invalid_argument("SetValue unsupported on this control");
}

/**
 * @brief Read the current zero-based selection if any.
 * @return Current value copied from the live control.
 * @throws std::exception On a retired or incompatible component.
 */
std::optional<std::size_t> DomNode::GetSelectedIndex() const {
    auto view = Require();
#if !defined(XOS_UI_DISABLE_VIEW_COMBO_BOX)
    if (auto box = std::dynamic_pointer_cast<ComboBox>(view)) {
        return box->GetSelectedIndex();
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TAB_VIEW)
    if (auto tabs = std::dynamic_pointer_cast<TabView>(view)) {
        return tabs->GetSelectedIndex();
    }
#endif
    throw std::invalid_argument("GetSelectedIndex unsupported on this control");
}

/**
 * @brief Update logical font size on labels and text inputs.
 * @param size Native size argument.
 * @return Native validation result.
 * @throws std::exception On a retired or incompatible component.
 */
bool DomNode::SetFontSize(float size) const {
    auto view = Require();
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    if (auto label = std::dynamic_pointer_cast<Label>(view)) {
        return label->SetFontSize(size);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TEXT_FIELD)
    if (auto field = std::dynamic_pointer_cast<TextField>(view)) {
        return field->SetFontSize(size);
    }
#endif
    throw std::invalid_argument("SetFontSize unsupported on this control");
}

/**
 * @brief Enable or disable native scroll easing.
 * @param enabled Native enabled argument.
 * @throws std::exception On a retired or incompatible component.
 */
void DomNode::SetSmoothScrolling(bool enabled) const {
    auto view = Require();
#if !defined(XOS_UI_DISABLE_VIEW_SCROLL_VIEW)
    if (auto scroll = std::dynamic_pointer_cast<ScrollView>(view)) {
        return scroll->SetSmoothScrolling(enabled);
    }
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TEXT_FIELD)
    if (auto field = std::dynamic_pointer_cast<TextField>(view)) {
        return field->SetSmoothScrolling(enabled);
    }
#endif
    throw std::invalid_argument("SetSmoothScrolling unsupported on this control");
}

/**
 * @brief Start the native FadeIn animation.
 * @param duration Optional duration in milliseconds.
 * @return Playback handle with a weak target.
 * @throws std::exception On a retired or incompatible component.
 */
std::shared_ptr<AnimationHandle> DomNode::FadeIn(std::optional<int> duration) const {
    auto view = Require();
    return std::make_shared<AnimationHandle>(view->FadeIn(duration.value_or(200)));
}

/**
 * @brief Start the native FadeOut animation.
 * @param duration Optional duration in milliseconds.
 * @return Playback handle with a weak target.
 * @throws std::exception On a retired or incompatible component.
 */
std::shared_ptr<AnimationHandle> DomNode::FadeOut(std::optional<int> duration) const {
    auto view = Require();
    return std::make_shared<AnimationHandle>(view->FadeOut(duration.value_or(200)));
}

/**
 * @brief Start the native MoveTo animation.
 * @param x Native x argument.
 * @param y Native y argument.
 * @param duration Optional duration in milliseconds.
 * @return Playback handle with a weak target.
 * @throws std::exception On a retired or incompatible component.
 */
std::shared_ptr<AnimationHandle> DomNode::MoveTo(float x, float y, std::optional<int> duration)
    const {
    auto view = Require();
    return std::make_shared<AnimationHandle>(view->MoveTo(x, y, duration.value_or(200)));
}

/**
 * @brief Start the native ScaleTo animation.
 * @param factor Native factor argument.
 * @param duration Optional duration in milliseconds.
 * @return Playback handle with a weak target.
 * @throws std::exception On a retired or incompatible component.
 */
std::shared_ptr<AnimationHandle> DomNode::ScaleTo(float factor, std::optional<int> duration) const {
    auto view = Require();
    return std::make_shared<AnimationHandle>(view->ScaleTo(factor, duration.value_or(200)));
}
}
