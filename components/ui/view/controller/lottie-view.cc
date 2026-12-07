/**
 * @file lottie-view.cc
 * @brief Binds Lottie animation properties to the view attribute interface.
 */

#include "lottie-view.h"

#include "../../attr/attributes.h"

namespace XOS::UI {

/**
 * @brief Apply properties for this view.
 * @param name Declarative property.
 * @param value Value to parse.
 * @return True if recognized and valid.
 */
bool LottieView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "src") {
        return LoadFile(value);
    }
    if (name == "json") {
        return SetAnimation(value);
    }
    if (name == "loop" || name == "autoplay") {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            if (name == "loop") {
                SetLoop(*enabled);
            } else if (*enabled) {
                Play();
            } else {
                Pause();
            }
            return true;
        }
        return false;
    }
    if (name == "speed" || name == "progress") {
        const auto number = Detail::ParseNumber(value);
        if (!number) {
            return false;
        }
        if (name == "speed" && *number > 0) {
            speed_ = *number;
            return true;
        }
        if (name == "progress" && *number >= 0 && *number <= 1 && animation_) {
            Seek(*number);
            return true;
        }
        return false;
    }
    return Element::SetAttribute(name, value);
}

}
