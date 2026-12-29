/**
 * @file lottie.cc
 * @brief Binds Lottie animation properties to the view attribute interface.
 */

#include "lottie.h"

#include "../../attr/attributes.h"

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kSrcAttribute[]      = "src";
constexpr char kJsonAttribute[]     = "json";
constexpr char kLoopAttribute[]     = "loop";
constexpr char kAutoplayAttribute[] = "autoplay";
constexpr char kSpeedAttribute[]    = "speed";
constexpr char kProgressAttribute[] = "progress";

}

/**
 * @brief Apply properties for this view.
 * @param name Declarative property.
 * @param value Value to parse.
 * @return True if recognized and valid.
 */
bool LottieView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kSrcAttribute) {
        return LoadFile(value);
    }
    if (name == kJsonAttribute) {
        return SetAnimation(value);
    }
    if (name == kLoopAttribute || name == kAutoplayAttribute) {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            if (name == kLoopAttribute) {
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
    if (name == kSpeedAttribute || name == kProgressAttribute) {
        const auto number = Detail::ParseNumber(value);
        if (!number) {
            return false;
        }
        if (name == kSpeedAttribute && *number > 0) {
            speed_ = *number;
            return true;
        }
        if (name == kProgressAttribute && *number >= 0 && *number <= 1 && animation_) {
            Seek(*number);
            return true;
        }
        return false;
    }
    return Element::SetAttribute(name, value);
}

}
