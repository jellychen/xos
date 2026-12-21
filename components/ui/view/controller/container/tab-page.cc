/**
 * @file tab-page.cc
 * @brief Implements a titled tab page.
 */

#include "tab-page.h"

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kTitleAttribute[] = "title";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kTitleChangedEvent[] = "title-changed";

}

/**
 * @brief Set the externally displayed page title.
 * @param name Declarative property.
 * @param value UTF-8 title or inherited value.
 * @return True if recognized and applied.
 */
bool TabPage::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kTitleAttribute) {
        if (title_ != value) {
            title_ = value;
            Invalidate();
            static_cast<void>(EmitEvent(kTitleChangedEvent));
        }
        return true;
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Return the current caption.
 * @return Borrowed UTF-8 title.
 */
std::string_view TabPage::GetTitle() const noexcept {
    return title_;
}

}
