/**
 * @file pcd-reader.cc
 * @brief Validates PCD 0.7 field tables and expands field-major LZF blocks.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "scan-field.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Checks column widths and both ways of declaring the point count.
 * @param bytes Input advanced to the payload on success.
 * @param fields Output schema borrowing field names from the header.
 * @param count Declared number of points.
 * @param encoding Representation token.
 * @return Unsupported for unknown encodings, invalid for contradictory fields.
 */
ReadStatus PcdHeader(
    std::string_view&       bytes,
    std::vector<ScanField>& fields,
    std::size_t&            count,
    std::string_view&       encoding) {
    std::string_view names, sizes, types, counts;
    std::size_t      width = 0, height = 1;
    const auto       total      = bytes.size();
    bool             haveHeight = false, haveCounts = false;
    while (!bytes.empty()) {
        auto line = Line(bytes);
        if (total - bytes.size() > kMaxHeader) {
            return ReadStatus::LIMIT;
        }
        if (line.find('\0') != line.npos) {
            return ReadStatus::INVALID;
        }
        const auto tag = Token(line);
        line           = Trim(line);
        if (tag.empty() || tag.starts_with('#') || tag == "VERSION" || tag == "VIEWPOINT") {
            continue;
        }
        if (line.empty()) {
            return ReadStatus::INVALID;
        }
        if (tag == "FIELDS" && names.empty()) {
            names = line;
        } else if (tag == "SIZE" && sizes.empty()) {
            sizes = line;
        } else if (tag == "TYPE" && types.empty()) {
            types = line;
        } else if (tag == "COUNT" && !haveCounts) {
            counts     = line;
            haveCounts = true;
        } else if (tag == "WIDTH" && !width) {
            if (!Number(line, width) || !width) {
                return ReadStatus::INVALID;
            }
        } else if (tag == "HEIGHT" && !haveHeight) {
            if (!Number(line, height) || !height) {
                return ReadStatus::INVALID;
            }
            haveHeight = true;
        } else if (tag == "POINTS" && !count) {
            if (!Number(line, count) || !count) {
                return ReadStatus::INVALID;
            }
        } else if (tag == "DATA") {
            encoding = line;
            break;
        } else {
            return ReadStatus::INVALID;
        }
    }
    if (names.empty() || encoding.empty() || (!width && !count)) {
        return ReadStatus::INVALID;
    }
    if (encoding != "ascii" && encoding != "binary" && encoding != "binary_compressed") {
        return ReadStatus::UNSUPPORTED;
    }
    if (width > kMaxPoints / height || count > kMaxPoints) {
        return ReadStatus::LIMIT;
    }
    if (count && width && count != width * height) {
        return ReadStatus::INVALID;
    }
    if (!count) {
        count = width * height;
    }
    while (!names.empty()) {
        if (fields.size() >= kMaxFields) {
            return ReadStatus::LIMIT;
        }
        auto& field     = fields.emplace_back();
        field.name_     = Token(names);
        const auto type = Token(types);
        if (type.size() != 1 || !Number(Token(sizes), field.size_) ||
            (haveCounts && !Number(Token(counts), field.count_))) {
            return ReadStatus::INVALID;
        }
        field.kind_ = type[0];
        if (field.kind_ >= 'a' && field.kind_ <= 'z') {
            field.kind_ = char(field.kind_ - 'a' + 'A');
        }
        if (!field.Valid()) {
            return ReadStatus::INVALID;
        }
    }
    return sizes.empty() && types.empty() && counts.empty() ? ReadStatus::SUCCESS
                                                            : ReadStatus::INVALID;
}

/**
 * @brief Expands literal runs and overlapping backwards references in one pass.
 * @param bytes Little-endian compressed and expanded sizes followed by LZF commands.
 * @param size Expected stride times point count.
 * @param storage Private expansion buffer.
 * @return True only if every source and destination byte was accounted for.
 */
bool UnpackPcd(std::string_view bytes, std::size_t size, std::string& storage) {
    if (bytes.size() < 8 || size > kMaxBytes ||
        ReadValue<std::uint32_t>(bytes.data()) != bytes.size() - 8 ||
        ReadValue<std::uint32_t>(bytes.data() + 4) != size) {
        return false;
    }
    bytes.remove_prefix(8);
    if ((size + 263) / 264 > bytes.size()) {
        return false;
    }
    storage.reserve(size);
    while (!bytes.empty()) {
        const auto control = static_cast<unsigned char>(bytes.front());
        bytes.remove_prefix(1);
        if (control < 32) {
            const auto length = std::size_t(control) + 1;
            if (length > bytes.size() || length > size - storage.size()) {
                return false;
            }
            storage.append(bytes.substr(0, length));
            bytes.remove_prefix(length);
            continue;
        }
        std::size_t length = (control >> 5) + 2;
        if (length == 9) {
            if (bytes.empty()) {
                return false;
            }
            length += static_cast<unsigned char>(bytes.front());
            bytes.remove_prefix(1);
        }
        if (bytes.empty() || length > size - storage.size()) {
            return false;
        }
        const std::size_t distance =
            1 + ((control & 31) << 8) + static_cast<unsigned char>(bytes.front());
        bytes.remove_prefix(1);
        if (distance > storage.size()) {
            return false;
        }

        /*
         * LZF can repeat a pattern shorter than the run itself. Each new byte
         * is available to later copies, so a single memmove is insufficient.
         */
        for (std::size_t i = 0; i < length; ++i) {
            storage.push_back(storage[storage.size() - distance]);
        }
    }
    return storage.size() == size;
}
}

}
