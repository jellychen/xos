/**
 * @file graph.h
 * @brief Indexed access to FBX scene objects and connections.
 */

#ifndef NXR_RENDER_ASSET_FBX_GRAPH_H
#define NXR_RENDER_ASSET_FBX_GRAPH_H

#include "connection.h"
#include "element.h"

#include <unordered_map>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Resolve FBX's numeric object references while retaining authored connection order.
 */
class Graph final {
public:

    /**
     * @brief Index a parsed file. The file owns all record addresses and text.
     */
    explicit Graph(const Element& file);

    /**
     * @brief Find a record by ID. An unknown object or a mismatched type returns null.
     */
    [[nodiscard]] const Element* Object(std::int64_t id, std::string_view type = {}) const;

    /**
     * @brief Return every object in the same order as the source.
     */
    [[nodiscard]] std::span<const Element> Objects() const noexcept {
        return objects_;
    }

    /**
     * @brief Return the exporter string from the file header, when present.
     */
    [[nodiscard]] std::string_view Creator() const noexcept {
        return creator_;
    }

    /**
     * @brief Find children linked into this object, in connection order.
     */
    [[nodiscard]] std::span<const Connection> Children(std::int64_t id) const noexcept;

    /**
     * @brief Find parents that receive connections from this object.
     */
    [[nodiscard]] std::span<const Connection> Parents(std::int64_t id) const noexcept;

private:

    /**
     * @brief Header metadata borrowed for exporter-specific interpretations.
     */
    std::string_view creator_;

    /**
     * @brief Borrowed source records used for deterministic scene traversal.
     */
    std::span<const Element> objects_;

    /**
     * @brief Numeric ID lookup for authored objects.
     */
    std::unordered_map<std::int64_t, const Element*> by_id_;

    /**
     * @brief Directed incoming connections, including material slot order.
     */
    std::unordered_map<std::int64_t, std::vector<Connection>> children_;

    /**
     * @brief Directed outgoing connections.
     */
    std::unordered_map<std::int64_t, std::vector<Connection>> parents_;
};

/**
 * @brief Read a Properties70 or Properties60 field by its authoring name.
 */
[[nodiscard]] const Element* Property(const Element& object, std::string_view key);

/**
 * @brief Resolve a numeric property with the FBX default chosen by its consumer.
 */
[[nodiscard]] double Number(const Element& object, std::string_view property, double fallback);

/**
 * @brief Return the object name without its binary suffix or ASCII class prefix.
 */
[[nodiscard]] std::string_view Name(const Element& object);

}  // namespace XOS::Nerion::Detail::fbx
#endif
