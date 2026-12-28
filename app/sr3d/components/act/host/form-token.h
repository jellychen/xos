/**
 * @file form-token.h
 * @brief Normalize single tokens pasted into desktop forms.
 */

#ifndef APP_SR3D_COMPONENTS_ACT_HOST_FORM_TOKEN_H
#define APP_SR3D_COMPONENTS_ACT_HOST_FORM_TOKEN_H

#include <string>

namespace XOS::Sr3d::Detail {

/**
 * @brief Remove clipboard padding while preserving the value inside the field.
 * @param input Address, port or code as entered by the user.
 * @return The trimmed token, or an empty value for whitespace alone.
 */
[[nodiscard]] inline std::string FormToken(std::string input) {
    constexpr auto kPadding = " \t\r\n\v\f";
    const auto first = input.find_first_not_of(kPadding);
    if (first == std::string::npos) {
        return {};
    }
    input.erase(input.find_last_not_of(kPadding) + 1);
    input.erase(0, first);
    return input;
}

}

#endif
