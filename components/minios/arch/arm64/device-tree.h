/**
 * @file device-tree.h
 * @brief Bounded reader for the FDT passed to an Arm virt boot.
 */

#ifndef MINIOS_ARCH_ARM64_DEVICE_TREE_H
#define MINIOS_ARCH_ARM64_DEVICE_TREE_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Reads node names and properties directly from a firmware tree in reserved RAM.
 */
class DeviceTree {
public:

    /**
     * @brief Identifies the first token following a node's name, or null for an absent node.
     */
    using Node = const uint8_t*;

    /**
     * @brief Visits a direct child using its name and property position.
     */
    using Visitor = void (*)(const char* name, Node node, void* context) noexcept;

    /**
     * @brief Validates the FDT header and its structure and string ranges.
     * @param address Physical address supplied by the platform.
     * @param capacity Available bytes in the reserved boot memory.
     * @return True when the root and string table can be read.
     */
    [[nodiscard]] bool Initialize(uintptr_t address, size_t capacity) noexcept;

    /**
     * @brief Returns the root node of the initialized tree.
     * @return Root node or null if initialization failed.
     */
    [[nodiscard]] Node Root() const noexcept;

    /**
     * @brief Visits only the immediate children of the given node.
     * @param parent Node whose children to visit.
     * @param visit Callback invoked in FDT order.
     * @param context Borrowed argument forwarded to the callback.
     */
    void VisitChildren(Node parent, Visitor visit, void* context) const noexcept;

    /**
     * @brief Finds an immediate property of a node.
     * @param node Node whose properties to search.
     * @param name Property name.
     * @param size Receives the property's size in bytes, or zero on failure.
     * @return Borrowed property data or null if missing.
     */
    [[nodiscard]] const uint8_t* Property(Node node, const char* name, size_t& size) const noexcept;

    /**
     * @brief Tests membership of a NUL-separated string property.
     * @param node Node whose property to search.
     * @param name Property name.
     * @param value Complete expected string.
     * @return True if the string is in the property.
     */
    [[nodiscard]] bool HasString(Node node, const char* name, const char* value) const noexcept;

    /**
     * @brief Reads up to two big-endian FDT cells.
     * @param data First cell of the integer.
     * @param cells Number of cells, one or two.
     * @return Decoded integer.
     */
    [[nodiscard]] static uint64_t ReadCells(const uint8_t* data, unsigned cells) noexcept;

private:

    /**
     * @brief First token after the validated root node name.
     */
    Node root_;

    /**
     * @brief Exclusive end of the validated structure block.
     */
    const uint8_t* end_;

    /**
     * @brief Validated string table shared by node properties.
     */
    const uint8_t* strings_;

    /**
     * @brief Total string table size in bytes.
     */
    size_t strings_size_;
};

}  // namespace XOS::MiniOS::Detail

#endif
