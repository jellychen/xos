/**
 * @file device-tree.cc
 * @brief Validates the bounds of firmware FDT tokens before reading them.
 */

#include "arch/arm64/device-tree.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * FDT header signature and structure tags from the Devicetree specification.
 */
constexpr unsigned kMagic     = 0xd00dfeed;
constexpr unsigned kBeginNode = 1;
constexpr unsigned kEndNode   = 2;
constexpr unsigned kProperty  = 3;
constexpr unsigned kNop       = 4;

/**
 * @brief Compares two terminated strings.
 * @param left First string.
 * @param right Second string.
 * @return True if both strings contain the same bytes.
 */
bool Equal(const char* left, const char* right) noexcept {
    while (*left == *right && *left != '\0') {
        ++left;
        ++right;
    }
    return *left == *right;
}

/**
 * @brief Locates a terminator inside a firmware section.
 * @param begin First possible string byte.
 * @param end Exclusive limit.
 * @return Terminator or the limit if unterminated.
 */
const uint8_t* StringEnd(const uint8_t* begin, const uint8_t* end) noexcept {
    while (begin < end && *begin != 0) {
        ++begin;
    }
    return begin;
}

/**
 * @brief Rounds the token payload size up to the FDT's cell alignment.
 * @param size Payload length in bytes.
 * @return Padded size.
 */
size_t AlignCell(size_t size) noexcept {
    return (size + 3) & ~size_t{3};
}

/**
 * @brief Advances past a node name and its alignment bytes.
 * @param name Node's first name byte.
 * @param end Exclusive structure boundary.
 * @return First token inside the node, or null on malformed input.
 */
DeviceTree::Node SkipName(const uint8_t* name, const uint8_t* end) noexcept {
    const uint8_t* terminator = StringEnd(name, end);
    const size_t   padded     = AlignCell(terminator - name + 1);
    return terminator != end && padded <= static_cast<size_t>(end - name) ? name + padded : nullptr;
}

}  // namespace

/**
 * @brief Validates the root, property-name table and their containing firmware buffer.
 * @param address Physical tree address.
 * @param capacity Maximum byte count supplied by the platform.
 * @return True if the root is accessible.
 */
bool DeviceTree::Initialize(uintptr_t address, size_t capacity) noexcept {
    root_            = nullptr;
    const auto* data = reinterpret_cast<const uint8_t*>(address);
    if (capacity < 40 || ReadCells(data, 1) != kMagic) {
        return false;
    }

    const auto total         = ReadCells(data + 4, 1);
    const auto structure     = ReadCells(data + 8, 1);
    const auto strings       = ReadCells(data + 12, 1);
    const auto stringsSize   = ReadCells(data + 32, 1);
    const auto structureSize = ReadCells(data + 36, 1);
    if (total > capacity || structure < 40 || structure > total || strings > total ||
        stringsSize > total - strings || structureSize > total - structure || structureSize < 8 ||
        ReadCells(data + structure, 1) != kBeginNode) {
        return false;
    }
    end_          = data + structure + structureSize;
    strings_      = data + strings;
    strings_size_ = stringsSize;
    root_         = SkipName(data + structure + 4, end_);
    return root_ != nullptr;
}

/**
 * @brief Returns the firmware tree's root node.
 * @return Root token position or null.
 */
DeviceTree::Node DeviceTree::Root() const noexcept {
    return root_;
}

/**
 * @brief Walks node tokens, invoking the callback only for direct children.
 * @param parent Node to traverse.
 * @param visit Child callback.
 * @param context User argument forwarded to the callback.
 */
void DeviceTree::VisitChildren(Node parent, Visitor visit, void* context) const noexcept {
    unsigned depth = 0;
    auto*    token = parent;
    while (token != nullptr && end_ - token >= 4) {
        const auto tag = ReadCells(token, 1);
        token += 4;
        switch (tag) {
        case kBeginNode: {
            const auto* name = reinterpret_cast<const char*>(token);
            token            = SkipName(token, end_);
            if (token != nullptr && depth == 0) {
                visit(name, token, context);
            }
            ++depth;
            break;
        }
        case kEndNode:
            if (depth == 0) {
                return;
            }
            --depth;
            break;
        case kProperty: {
            if (end_ - token < 8) {
                return;
            }

            const size_t size = AlignCell(ReadCells(token, 1));
            token += 8;
            if (size > static_cast<size_t>(end_ - token)) {
                return;
            }
            token += size;
            break;
        }
        case kNop: break;
        default:   return;
        }
    }
}

/**
 * @brief Searches a node's property prefix before its first child.
 * @param node Node to search.
 * @param name Expected property name.
 * @param size Receives the unpadded payload size.
 * @return Matching data or null.
 */
const uint8_t* DeviceTree::Property(Node node, const char* name, size_t& size) const noexcept {
    size = 0;
    for (auto* token = node; token != nullptr && end_ - token >= 4;) {
        const auto tag = ReadCells(token, 1);
        token += 4;
        if (tag == kNop) {
            continue;
        }
        if (tag != kProperty || end_ - token < 8) {
            break;
        }

        const size_t length  = ReadCells(token, 1);
        const size_t nameOff = ReadCells(token + 4, 1);
        const size_t padded  = AlignCell(length);
        token += 8;
        if (padded > static_cast<size_t>(end_ - token) || nameOff >= strings_size_) {
            break;
        }

        const uint8_t* propertyName = strings_ + nameOff;
        const uint8_t* stringsEnd   = strings_ + strings_size_;
        if (StringEnd(propertyName, stringsEnd) != stringsEnd &&
            Equal(reinterpret_cast<const char*>(propertyName), name)) {
            size = length;
            return token;
        }
        token += padded;
    }
    return nullptr;
}

/**
 * @brief Searches a property's bounded list of complete strings.
 * @param node Node to search.
 * @param name Property name.
 * @param value Expected member.
 * @return True if one member matches.
 */
bool DeviceTree::HasString(Node node, const char* name, const char* value) const noexcept {
    size_t      size;
    const auto* item = Property(node, name, size);
    while (size != 0) {
        const uint8_t* end        = item + size;
        const uint8_t* terminator = StringEnd(item, end);
        if (terminator == end) {
            return false;
        }
        if (Equal(reinterpret_cast<const char*>(item), value)) {
            return true;
        }
        item = terminator + 1;
        size = end - item;
    }
    return false;
}

/**
 * @brief Decodes a firmware integer without requiring aligned reads.
 * @param data First byte of the field.
 * @param cells Number of four-byte cells.
 * @return Host integer value.
 */
uint64_t DeviceTree::ReadCells(const uint8_t* data, unsigned cells) noexcept {
    uint64_t value = 0;
    for (unsigned byte = 0; byte < cells * 4; ++byte) {
        value = (value << 8) | data[byte];
    }
    return value;
}

}  // namespace XOS::MiniOS::Detail
