/**
 * @file xml-node.h
 * @brief Owned XML elements used while compiling an SVG document.
 */

#ifndef XOS_PICASSO_SVG_XML_NODE_H
#define XOS_PICASSO_SVG_XML_NODE_H

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Picasso::Detail {

/**
 * @brief Retains one XML element with decoded attributes and ordered children.
 */
struct XmlNode {
    /**
     * @brief Qualified name as spelled in the XML source.
     */
    std::string name_;

    /**
     * @brief Name and decoded value for each attribute in the start tag.
     */
    std::vector<std::pair<std::string, std::string>> attributes_;

    /**
     * @brief Elements nested directly inside the start and end tags.
     */
    std::vector<XmlNode> children_;

    /**
     * @brief Whether this element contains non-whitespace character data.
     */
    bool has_text_ = false;

    /**
     * @brief Reads a decoded attribute if present.
     * @param name Qualified attribute name.
     * @return Value borrowed from this element.
     */
    [[nodiscard]] std::optional<std::string_view> Attribute(std::string_view name) const noexcept;
};

/**
 * @brief Reads an SVG XML document from UTF-8 memory.
 * @param text Document bytes borrowed for the duration of the call.
 * @return Parsed root and its contained elements.
 */
[[nodiscard]] XmlNode ParseSvgXml(std::string_view text);

}

#endif
