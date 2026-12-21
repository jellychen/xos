/**
 * @file chat-views.cc
 * @brief Builds runtime chat components through the framework's public view APIs.
 */

#include "chat-views.h"

#include "ui/view/attr/attributes.h"
#include "ui/view/attr/theme.h"

#include <stdexcept>

namespace XOS::UI::Sample {

/**
 * @brief Apply sample properties and fail with the attribute name on authoring errors.
 * @param view Target view.
 * @param properties Property list to apply.
 */
void SetProperties(Element& view, Properties properties) {
    for (const auto& [name, value] : properties) {
        if (!view.SetAttribute(name, value)) {
            throw std::logic_error("Invalid chat view attribute: " + std::string(name));
        }
    }
}

/**
 * @brief Configure a Flex view for sample content constructed outside XML.
 * @param properties Element properties.
 * @return New owned group.
 */
std::shared_ptr<ElementGroup> MakeGroup(Properties properties) {
    auto group = std::make_shared<ElementGroup>();
    SetProperties(*group, properties);
    return group;
}

/**
 * @brief Configure styled text with the same attribute path used by the XML builder.
 * @param text UTF-8 caption.
 * @param properties Initial properties.
 * @return New owned label.
 */
std::shared_ptr<Label> MakeLabel(std::string_view text, Properties properties) {
    auto label = std::make_shared<Label>(text);
    SetProperties(*label, properties);
    return label;
}

/**
 * @brief Resolve one of the named palette tokens used by programmatic rows.
 * @param theme Active chat theme.
 * @param resource Complete resource reference.
 * @return Resolved Skia color.
 */
SkColor GetColor(const Theme& theme, std::string_view resource) {
    if (const auto value = theme.Resolve(resource)) {
        if (const auto color = Detail::ParseColor(*value)) {
            return *color;
        }
    }
    throw std::logic_error("Invalid chat theme color: " + std::string(resource));
}

}
