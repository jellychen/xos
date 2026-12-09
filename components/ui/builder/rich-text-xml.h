/**
 * @file rich-text-xml.h
 * @brief Reads inline rich text content from layout XML.
 */

#ifndef NXR_UI_BUILDER_RICH_TEXT_XML_H
#define NXR_UI_BUILDER_RICH_TEXT_XML_H

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::UI {
class RichText;

namespace Detail {
struct XmlElement;

/**
 * @brief Convert direct Run, Image and Break nodes to one document.
 * @param view Target RichText view.
 * @param element Parsed RichText XML.
 * @param directory Asset base directory used for relative image paths.
 * @param resolve Callback applying the builder's theme and localized string resolution.
 * @param error Output source diagnostic on failure.
 * @return True after installing the parsed content.
 */
[[nodiscard]] bool ApplyRichTextXml(
    RichText&                                                          view,
    const XmlElement&                                                  element,
    const std::filesystem::path&                                       directory,
    const std::function<std::optional<std::string>(std::string_view)>& resolve,
    std::string&                                                       error);

}
}

#endif
