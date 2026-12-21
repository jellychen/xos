/**
 * @file xml-element.h
 * @brief Represents a parsed UI resource element.
 */

#ifndef NXR_UI_XML_XML_ELEMENT_H
#define NXR_UI_XML_XML_ELEMENT_H

#include "../layout-node.h"

namespace XOS::UI::Detail {

using XmlElement = LayoutNode;

/**
 * @brief Parse one XML document with no DTD or external entities.
 * @param xml UTF-8 document bytes.
 * @param root Output element assigned on success.
 * @param error Output diagnostic including source line.
 * @return True if the entire document parsed.
 */
[[nodiscard]] bool ParseXml(std::string_view xml, XmlElement& root, std::string& error);

}

#endif
