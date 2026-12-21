/**
 * @file ply-reader.cc
 * @brief Decodes PLY point-cloud headers in ASCII and both binary byte orders.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "scan-field.h"

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief Normalizes PLY scalar names and their fixed width aliases.
 * @param type Declared property type.
 * @param field Destination numeric descriptor.
 * @return False for lists and unknown scalar types.
 */
bool Type(std::string_view type, ScanField& field) noexcept {
    constexpr std::array<std::string_view, 8> names{
        "char", "uchar", "short", "ushort", "int", "uint", "float", "double"};
    constexpr std::array<std::string_view, 8> aliases{
        "int8", "uint8", "int16", "uint16", "int32", "uint32", "float32", "float64"};
    constexpr std::array<unsigned, 8> sizes{1, 1, 2, 2, 4, 4, 4, 8};
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (type == names[i] || type == aliases[i]) {
            field.kind_ = "IUIUIUFF"[i];
            field.size_ = sizes[i];
            return true;
        }
    }
    return false;
}
}

/**
 * @brief Accepts point clouds and rejects nonempty mesh sections before reading vertices.
 * @param bytes Input advanced to the first row.
 * @param fields Output property order.
 * @param count Vertex count.
 * @param encoding Validated representation.
 * @return Diagnostic for this header.
 */
ReadStatus PlyHeader(
    std::string_view&       bytes,
    std::vector<ScanField>& fields,
    std::size_t&            count,
    std::string_view&       encoding) {
    const auto total = bytes.size();
    if (Line(bytes) != "ply") {
        return ReadStatus::INVALID;
    }
    bool vertex = false, element = false;
    while (!bytes.empty()) {
        auto line = Line(bytes);
        if (total - bytes.size() > kMaxHeader) {
            return ReadStatus::LIMIT;
        }
        if (line.find('\0') != line.npos) {
            return ReadStatus::INVALID;
        }
        const auto tag = Token(line);
        if (tag.empty() || tag == "comment" || tag == "obj_info") {
            continue;
        }
        if (tag == "format" && encoding.empty()) {
            encoding = Token(line);
            if (Trim(line) != "1.0" || (encoding != "ascii" && encoding != "binary_little_endian" &&
                                        encoding != "binary_big_endian")) {
                return ReadStatus::UNSUPPORTED;
            }
        } else if (tag == "element" && !encoding.empty()) {
            const auto  name = Token(line);
            std::size_t size;
            if (name.empty() || !Number(Trim(line), size)) {
                return ReadStatus::INVALID;
            }
            element = true;
            vertex  = name == "vertex";
            if (!vertex) {
                if (size) {
                    return ReadStatus::UNSUPPORTED;
                }
                continue;
            }
            if (count || !size) {
                return ReadStatus::INVALID;
            }
            if (size > kMaxPoints) {
                return ReadStatus::LIMIT;
            }
            count = size;
        } else if (tag == "property" && element) {
            if (!vertex) {
                continue;
            }
            if (fields.size() >= kMaxFields) {
                return ReadStatus::LIMIT;
            }
            auto& field = fields.emplace_back();
            if (!Type(Token(line), field)) {
                return ReadStatus::UNSUPPORTED;
            }
            field.name_ = Token(line);
            if (!line.empty() || !field.Valid()) {
                return ReadStatus::INVALID;
            }
        } else if (tag == "end_header" && line.empty() && count && !fields.empty()) {
            return ReadStatus::SUCCESS;
        } else {
            return ReadStatus::INVALID;
        }
    }
    return ReadStatus::INVALID;
}
}

}
