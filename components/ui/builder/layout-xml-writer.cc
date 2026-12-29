/**
 * @file layout-xml-writer.cc
 * @brief Write the named-action subset shared by the C++ and XML layout builders.
 */

#include "layout-builder.h"

namespace XOS::UI {
namespace {

/**
 * @brief Append the current node to the XML output buffer.
 * @param node Node being processed in the hierarchy.
 * @param depth Depth.
 * @param out Receives the requested result on success.
 * @param error Receives diagnostic text on failure.
 * @return True if the operation succeeds.
 */
bool Append(const LayoutNode& node, unsigned depth, std::string& out, std::string& error) {
    if (depth >= 128 || node.callbacks_ || node.initialize_) {
        error = depth >= 128 ? "XML nesting exceeds 128 elements"
                             : "replace inline callbacks with named actions before XML export";
        return false;
    }

    /*
     * Reject markup delimiters before emitting names. Expat validates XML names and UTF-8 below.
     */
    const auto nameOk = [](std::string_view name) {
        return !name.empty() && name.find_first_of(" \t\n\r<>/=\"'&?!") == name.npos;
    };
    if (!nameOk(node.name_)) {
        error = "invalid XML tag name";
        return false;
    }
    out.append(depth * 2, ' ').append("<").append(node.name_);
    for (const auto& [name, value] : node.attributes_) {
        if (!nameOk(name)) {
            error = "invalid XML attribute name";
            return false;
        }
        out.append(" ").append(name).append("=\"");
        for (char c : value) {
            switch (c) {
            case '&':  out.append("&amp;"); break;
            case '"':  out.append("&quot;"); break;
            case '<':  out.append("&lt;"); break;
            case '>':  out.append("&gt;"); break;
            case '\n': out.append("&#10;"); break;
            case '\r': out.append("&#13;"); break;
            case '\t': out.append("&#9;"); break;
            default:   out.push_back(c); break;
            }
        }
        out.push_back('"');
    }
    if (node.children_.empty()) {
        out.append("/>\n");
    } else {
        out.append(">\n");
        for (const auto& child : node.children_) {
            if (!Append(child, depth + 1, out, error)) {
                return false;
            }
        }
        out.append(depth * 2, ' ').append("</").append(node.name_).append(">\n");
    }
    return true;
}
}

/**
 * @brief Export a portable declaration. Inline callbacks must first be replaced by named actions.
 * @param root Root of the hierarchy.
 * @param error Receives diagnostic text on failure.
 * @return The matching value, or no value if unavailable.
 */
std::optional<std::string> SerializeLayoutXml(const LayoutNode& root, std::string& error) {
    std::string out;
    if (!Append(root, 0, out, error) || !ParseLayoutXml(out, error)) {
        return std::nullopt;
    }
    return out;
}

}
