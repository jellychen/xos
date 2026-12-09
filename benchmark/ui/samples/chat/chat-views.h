/**
 * @file chat-views.h
 * @brief Shares construction helpers for the chat sample's dynamic views.
 */

#ifndef NXR_UI_SAMPLES_CHAT_CHAT_VIEWS_H
#define NXR_UI_SAMPLES_CHAT_CHAT_VIEWS_H

#include "ui/view/controller/basic/label.h"
#include "ui/view/base/element-group.h"

#include <initializer_list>

namespace XOS::UI {

class Theme;

namespace Sample {

/**
 * @brief Leaf property literals used by the chat sample's runtime rows.
 */
using Properties = std::initializer_list<std::pair<std::string_view, std::string_view>>;

/**
 * @brief Apply the properties of a runtime component and report invalid sample declarations.
 * @param view Target component.
 * @param properties Property names and resolved values.
 * @throws std::logic_error If a property is not supported by the component.
 */
void SetProperties(Element& view, Properties properties);

/**
 * @brief Create a Yoga-backed group for runtime content.
 * @param properties Initial layout or appearance properties.
 * @return Owned detached group.
 */
[[nodiscard]] std::shared_ptr<ElementGroup> MakeGroup(Properties properties = {});

/**
 * @brief Create a Skia label with runtime content and optional styles.
 * @param text Initial UTF-8 caption.
 * @param properties Initial layout or appearance properties.
 * @return Owned detached label.
 */
[[nodiscard]] std::shared_ptr<Label> MakeLabel(std::string_view text, Properties properties = {});

/**
 * @brief Retrieve a verified sRGB color from the chat theme.
 * @param theme Loaded theme.
 * @param resource Complete theme reference, including the leading at-sign.
 * @return Resolved color.
 * @throws std::logic_error If the resource is missing or invalid.
 */
[[nodiscard]] SkColor GetColor(const Theme& theme, std::string_view resource);

}
}

#endif
