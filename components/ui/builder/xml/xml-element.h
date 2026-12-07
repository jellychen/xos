/**
 * @file xml-element.h
 * @brief Represents a parsed UI resource element.
 */

#ifndef NXR_UI_XML_XML_ELEMENT_H
#define NXR_UI_XML_XML_ELEMENT_H

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Stores a validated XML element before constructing UI objects.
 */
struct XmlElement {
    /**
     * @brief Case-sensitive element name.
     */
    std::string name_;

    /**
     * @brief Attributes by name, as decoded by Expat.
     */
    std::map<std::string, std::string, std::less<>> attributes_;

    /**
     * @brief Nested elements in document order.
     */
    std::vector<XmlElement> children_;

    /**
     * @brief One-based source line for errors.
     */
    std::size_t line_ = 0;
};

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
