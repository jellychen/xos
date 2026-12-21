/**
 * @file rich-text-xml.h
 * @brief Reads inline rich text content from layout XML.
 */

#ifndef NXR_UI_BUILDER_RICH_TEXT_XML_H
#define NXR_UI_BUILDER_RICH_TEXT_XML_H

#include "layout-node.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace XOS::UI {
class RichText;

namespace Detail {

/**
 * @brief Convert direct Run, Image and Break nodes to one document.
 * @param view Target RichText view.
 * @param element Parsed RichText element.
 * @param children Inline content after optional paint metadata.
 * @param directory Asset base directory used for relative image paths.
 * @param resolve Callback applying the builder's theme and localized string resolution.
 * @param error Output source diagnostic on failure.
 * @return True after installing the parsed content.
 */
[[nodiscard]] bool ApplyRichTextXml(
    RichText&                                                          view,
    const LayoutNode&                                                  element,
    std::span<const LayoutNode>                                        children,
    const std::filesystem::path&                                       directory,
    const std::function<std::optional<std::string>(std::string_view)>& resolve,
    std::string&                                                       error);

}
}

#endif
