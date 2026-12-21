/**
 * @file graph.cc
 * @brief Indexes FBX records without copying their fields or connections.
 */

#include "graph.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Index a parsed file. The file owns all record addresses and text.
 * @param file Parsed FBX tree, which must outlive the graph and its borrowed records.
 */
Graph::Graph(const Element& file) {
    if (const auto* header = file.Find("FBXHeaderExtension")) {
        if (const auto* creator = header->Find("Creator")) {
            creator_ = creator->String();
        }
    }
    const auto* objects = file.Find("Objects");
    if (!objects) {
        throw std::invalid_argument("FBX file has no object list");
    }
    objects_ = objects->children_;
    // Resolve numeric connections through one ID index instead of searching all records for each
    // edge.
    for (const auto& object : objects_) {
        if (!object.values_.empty() && std::holds_alternative<std::int64_t>(object.values_[0]) &&
            !by_id_.emplace(object.Integer(), &object).second) {
            throw std::invalid_argument("Duplicate FBX object ID");
        }
    }
    if (const auto* links = file.Find("Connections")) {
        // Keep both edge directions so hierarchy, material and skin consumers can traverse only the
        // links they need.
        for (const auto& link : links->children_) {
            const auto kind = link.String();
            if (link.name_ != "C" || (kind != "OO" && kind != "OP")) {
                continue;
            }
            const auto child    = link.Integer(1);
            const auto parent   = link.Integer(2);
            const auto property = kind == "OP" ? link.String(3) : std::string_view{};
            children_[parent].push_back({child, property});
            parents_[child].push_back({parent, property});
        }
    }
}

/**
 * @brief Find a record by ID. An unknown object or a mismatched type returns null.
 * @param id FBX object or connection identifier.
 * @param type Required FBX record type, when the caller supplies one.
 * @return Borrowed FBX record, or null when the ID or optional type does not match.
 */
const Element* Graph::Object(std::int64_t id, std::string_view type) const {
    const auto found = by_id_.find(id);
    if (found == by_id_.end() || (!type.empty() && found->second->name_ != type)) {
        return nullptr;
    }
    return found->second;
}

/**
 * @brief Find children linked into this object, in connection order.
 * @param id FBX object or connection identifier.
 * @return Borrowed connection range in file order, empty when there are no children.
 */
std::span<const Connection> Graph::Children(std::int64_t id) const noexcept {
    const auto found = children_.find(id);
    return found == children_.end() ? std::span<const Connection>{} : std::span{found->second};
}

/**
 * @brief Find parents that receive connections from this object.
 * @param id FBX object or connection identifier.
 * @return Borrowed connection range, empty when the object has no linked parents.
 */
std::span<const Connection> Graph::Parents(std::int64_t id) const noexcept {
    const auto found = parents_.find(id);
    return found == parents_.end() ? std::span<const Connection>{} : std::span{found->second};
}

/**
 * @brief Read a Properties70 or Properties60 field by its authoring name.
 * @param object Parsed FBX object whose authored properties are inspected.
 * @param key Name used to locate the FBX record or property.
 * @return Borrowed property record, or null if the object has no matching property.
 */
const Element* Property(const Element& object, std::string_view key) {
    const auto* fields = object.Find("Properties70");
    if (!fields) {
        fields = object.Find("Properties60");
    }
    if (fields) {
        const auto found = std::ranges::find_if(
            fields->children_, [key](const Element& field) { return field.String() == key; });
        if (found != fields->children_.end()) {
            return &*found;
        }
    }
    return object.Find(key);
}

/**
 * @brief Resolve a numeric property with the FBX default chosen by its consumer.
 * @param object Parsed FBX object whose authored properties are inspected.
 * @param property Name of the authored numeric property.
 * @param fallback Value used when the authored field is absent or unusable.
 * @return Field value converted to a double, or the supplied fallback when the field is absent.
 */
double Number(const Element& object, std::string_view property, double fallback) {
    const auto* field = Property(object, property);
    if (!field || field->values_.empty()) {
        return fallback;
    }
    return field->Number(field->values_.size() - 1, fallback);
}

/**
 * @brief Return the object name without its binary suffix or ASCII class prefix.
 * @param object Parsed FBX object whose authored properties are inspected.
 * @return Borrowed view of the normalized FBX object name.
 */
std::string_view Name(const Element& object) {
    const auto name = object.String(1);
    if (const auto binarySuffix = name.find('\0'); binarySuffix != std::string_view::npos) {
        return name.substr(0, binarySuffix);
    }
    const auto prefix = name.find("::");
    return prefix == std::string_view::npos ? name : name.substr(prefix + 2);
}

}  // namespace XOS::Nerion::Detail::fbx
