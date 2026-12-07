/**
 * @file binary-reader.cc
 * @brief Validates FBX binary record boundaries and decodes typed properties.
 */

#include "element.h"
#include "../../core/inflate-zlib.h"
#include "../../../../common/memory/endian.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::Detail::fbx {
namespace {

/**
 * @brief Header bytes preceding the little-endian file version.
 */
constexpr std::string_view signature{"Kaydara FBX Binary  \0\x1a\0", 23};

/**
 * @brief Bounds-check reads against a record or property subrange.
 */
class BinaryReader final {
public:

    /**
     * @brief Borrow the FBX byte stream until parsing returns.
     * @param data Borrowed provider payload valid for the duration of the call.
     */
    explicit BinaryReader(std::span<const std::uint8_t> data) : data_(data) {
    }

    /**
     * @brief Decode every top-level record until the required null record.
     */
    [[nodiscard]] Element Read() {
        offset_            = signature.size();
        const auto version = Scalar<std::uint32_t>(data_.size());
        if (version < 7000 || version >= 8000) {
            throw std::invalid_argument("Only FBX 7.x binary files are supported");
        }
        wide_ = version >= 7500;
        Element root;
        for (;;) {
            Element node;
            if (!ReadNode(node, data_.size(), 0)) {
                break;
            }
            root.children_.push_back(std::move(node));
        }
        return root;
    }

private:

    /**
     * @brief Borrow count bytes bounded by the current record or property list.
     * @param count Number of elements to process.
     * @param end Ending boundary of the window or range.
     * @return Borrowed slice of the requested bytes from the reader input.
     */
    [[nodiscard]] std::span<const std::uint8_t> Take(std::uint64_t count, std::size_t end) {
        if (offset_ > end || count > end - offset_) {
            throw std::invalid_argument("Truncated FBX binary record");
        }
        const auto result = data_.subspan(offset_, static_cast<std::size_t>(count));
        offset_ += result.size();
        return result;
    }

    /**
     * @brief Decode a little-endian signed or unsigned scalar, without aligned loads.
     * @tparam T Scalar type stored in the record.
     * @param end End of the current record or property range.
     * @return Numeric value read in the file’s byte order.
     * @throws std::invalid_argument If the record ends within the scalar.
     */
    template <class T>
    [[nodiscard]] T Scalar(std::size_t end) {
        return *XOS::Common::ReadLittleEndian<T>(Take(sizeof(T), end));
    }

    /**
     * @brief Decode a record word using the version-dependent field width.
     * @param end Ending boundary of the window or range.
     * @return The decoded unsigned FBX record value.
     */
    [[nodiscard]] std::uint64_t Word(std::size_t end) {
        return wide_ ? Scalar<std::uint64_t>(end) : Scalar<std::uint32_t>(end);
    }

    /**
     * @brief Borrow a string directly from the immutable encoded stream.
     * @param bytes View of the source data to read or upload.
     * @return Owning UTF-8 copy of the Apple string, or an empty string for absent text.
     */
    [[nodiscard]] static std::string_view Text(std::span<const std::uint8_t> bytes) {
        return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    }

    /**
     * @brief Decode arrays stored raw or as a zlib stream of an exact declared length.
     * @return Typed array value decoded from the FBX property.
     */
    template <class Stored, class Number>
    [[nodiscard]] Value Array(std::size_t end) {
        const auto count    = Scalar<std::uint32_t>(end);
        const auto encoding = Scalar<std::uint32_t>(end);
        const auto length   = Scalar<std::uint32_t>(end);
        auto       bytes    = Take(length, end);
        if (count > remaining_array_bytes_ / sizeof(Number)) {
            throw std::invalid_argument("FBX arrays exceed the decoded size limit");
        }
        remaining_array_bytes_ -= std::size_t(count) * sizeof(Number);
        const std::size_t         required = std::size_t(count) * sizeof(Stored);
        std::vector<std::uint8_t> inflated;
        if (encoding == 1) {
            // Some exporters compress an empty property into a valid empty zlib stream.
            inflated.resize(std::max<std::size_t>(required, 1));
            InflateZlib(bytes, std::span{inflated}.first(required));
            bytes = std::span{inflated}.first(required);
        } else if (encoding != 0 || bytes.size() != required) {
            throw std::invalid_argument("Invalid FBX array encoding or length");
        }
        std::vector<Number> output;
        output.reserve(count);
        // Validated raw or inflated storage contains a whole number of scalar values.
        for (std::size_t offset = 0; offset < required; offset += sizeof(Stored)) {
            output.push_back(
                static_cast<Number>(*XOS::Common::ReadLittleEndian<Stored>(bytes.subspan(offset))));
        }
        return output;
    }

    /**
     * @brief Dispatch the type tag before decoding the bounded payload.
     * @param end Ending boundary of the window or range.
     * @return The parsed FBX property value.
     */
    [[nodiscard]] Value Property(std::size_t end) {
        switch (Scalar<std::uint8_t>(end)) {
        case 'Y': return std::int64_t{Scalar<std::int16_t>(end)};
        case 'C': return std::int64_t{Scalar<std::uint8_t>(end) & 1};
        case 'I': return std::int64_t{Scalar<std::int32_t>(end)};
        case 'L': return Scalar<std::int64_t>(end);
        case 'F': return static_cast<double>(Scalar<float>(end));
        case 'D': return Scalar<double>(end);
        case 'S': return Text(Take(Scalar<std::uint32_t>(end), end));
        case 'R': return Take(Scalar<std::uint32_t>(end), end);
        case 'c':
        case 'b': return Array<std::uint8_t, std::int64_t>(end);
        case 'i': return Array<std::int32_t, std::int64_t>(end);
        case 'l': return Array<std::int64_t, std::int64_t>(end);
        case 'f': return Array<float, double>(end);
        case 'd': return Array<double, double>(end);
        default:  throw std::invalid_argument("Unknown FBX binary property type");
        }
    }

    /**
     * @brief Read a record or return false when its null terminator closes the record list.
     * @param node Scene or imported asset node being processed.
     * @param parentEnd End boundary of the containing asset element.
     * @param depth Depth attachment or depth data consumed by the operation.
     * @return True when a node record was read before the end marker.
     */
    bool ReadNode(Element& node, std::size_t parentEnd, unsigned depth) {
        if (depth >= 128) {
            throw std::invalid_argument("FBX record hierarchy is too deep");
        }
        const auto end           = Word(parentEnd);
        const auto count         = Word(parentEnd);
        const auto propertyBytes = Word(parentEnd);
        const auto nameLength    = Scalar<std::uint8_t>(parentEnd);
        // A zero header is the child-list terminator, so it has no record body to decode.
        if (end == 0 && count == 0 && propertyBytes == 0 && nameLength == 0) {
            return false;
        }
        if (end > parentEnd || offset_ > end || nameLength == 0 || count > propertyBytes) {
            throw std::invalid_argument("Invalid FBX binary record header");
        }
        const auto nodeEnd = static_cast<std::size_t>(end);
        node.name_         = Text(Take(nameLength, nodeEnd));
        if (propertyBytes > nodeEnd - offset_) {
            throw std::invalid_argument("FBX properties extend beyond their record");
        }
        const auto propertyEnd = offset_ + static_cast<std::size_t>(propertyBytes);
        // Every scalar needs at least its type tag and one byte of payload.
        if (count > propertyBytes / 2) {
            throw std::invalid_argument("Invalid FBX binary property count");
        }
        // Limit each property read to the declared property span. Malformed payloads must not
        // consume child headers.
        for (std::uint64_t index = 0; index < count; ++index) {
            node.values_.push_back(Property(propertyEnd));
        }
        if (offset_ != propertyEnd) {
            throw std::invalid_argument("FBX binary property length mismatch");
        }
        // Child records have their own lengths, bounded by the enclosing node's declared end.
        while (offset_ < nodeEnd) {
            Element child;
            if (!ReadNode(child, nodeEnd, depth + 1)) {
                break;
            }
            node.children_.push_back(std::move(child));
        }
        if (offset_ != nodeEnd) {
            throw std::invalid_argument("FBX null record appears before the declared end");
        }
        return true;
    }

    /**
     * @brief Encoded source owning all borrowed names and property strings.
     */
    std::span<const std::uint8_t> data_;

    /**
     * @brief Next byte in the current record.
     */
    std::size_t offset_{};

    /**
     * @brief Remaining aggregate allowance for typed numeric arrays.
     */
    std::size_t remaining_array_bytes_{512u * 1024 * 1024};

    /**
     * @brief Whether record headers use the FBX 7.5 field width.
     */
    bool wide_{};
};

}  // namespace

/**
 * @brief Identify the complete binary FBX signature before selecting a parser.
 * @param bytes Borrowed file bytes available to the parser.
 * @return True when the bytes begin with the complete binary FBX signature.
 */
bool IsBinary(std::span<const std::uint8_t> bytes) noexcept {
    return bytes.size() >= signature.size() &&
           std::equal(signature.begin(), signature.end(), bytes.begin());
}

/**
 * @brief Parse binary FBX 7.x, with 32-bit offsets before 7500 and 64-bit offsets after.
 * @param bytes Borrowed file bytes available to the parser.
 * @return Parsed FBX element tree.
 */
Element ReadBinary(std::span<const std::uint8_t> bytes) {
    if (!IsBinary(bytes)) {
        throw std::invalid_argument("Expected a binary FBX header");
    }
    return BinaryReader{bytes}.Read();
}

}  // namespace XOS::Nerion::Detail::fbx
