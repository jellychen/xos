/**
 * @file font-reader.cc
 * @brief Extracts UTF-8 names from bounded big-endian SFNT and collection records.
 */

#include "font-reader.h"

#include <array>
#include <fstream>
#include <utility>

namespace XOS::SystemFonts::Detail {

namespace {

/**
 * @brief Borrows a checked region of the current input buffer.
 */
using Bytes = std::span<const unsigned char>;

/**
 * @brief Reads an unsigned big-endian short without alignment assumptions.
 * @param bytes Validated record containing both bytes.
 * @param offset Byte position within the record.
 * @return Host-order value.
 */
[[nodiscard]] std::uint16_t Read16(Bytes bytes, std::size_t offset) noexcept {
    return static_cast<std::uint16_t>((bytes[offset] << 8) | bytes[offset + 1]);
}

/**
 * @brief Reads an unsigned big-endian word from a table or collection header.
 * @param bytes Validated record containing all four bytes.
 * @param offset Byte position within the record.
 * @return Host-order value.
 */
[[nodiscard]] std::uint32_t Read32(Bytes bytes, std::size_t offset) noexcept {
    return (std::uint32_t{Read16(bytes, offset)} << 16) | Read16(bytes, offset + 2);
}

/**
 * @brief Reads the next contiguous block without repositioning the stream.
 * @param input Binary stream positioned at the requested block.
 * @param buffer Bounded destination usable only on success.
 * @return False on a short read.
 */
[[nodiscard]] bool ReadBlock(std::ifstream& input, std::span<unsigned char> buffer) {
    return static_cast<bool>(input.read(
        reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size())));
}

/**
 * @brief Reads an entire metadata region at a file-relative offset.
 * @param input Open binary font stream, reused across collection members.
 * @param offset Absolute byte offset, including for tables shared by several members.
 * @param buffer Bounded output storage. Contents are usable only on success.
 * @return False on a failed seek or short read.
 */
[[nodiscard]] bool
ReadAt(std::ifstream& input, std::streamoff offset, std::span<unsigned char> buffer) {
    /*
     * One truncated face must not hide later independent collection members.
     */
    input.clear();
    input.seekg(offset);
    return ReadBlock(input, buffer);
}

/**
 * @brief Some Apple families expose only Mac Roman names. Its high half differs from
 * Latin-1, including punctuation, ligatures and the private-use Apple logo.
 */
constexpr char16_t kRoman[] =
    u"\u00c4\u00c5\u00c7\u00c9\u00d1\u00d6\u00dc\u00e1\u00e0\u00e2\u00e4\u00e3"
    u"\u00e5\u00e7\u00e9\u00e8\u00ea\u00eb\u00ed\u00ec\u00ee\u00ef\u00f1\u00f3"
    u"\u00f2\u00f4\u00f6\u00f5\u00fa\u00f9\u00fb\u00fc\u2020\u00b0\u00a2\u00a3"
    u"\u00a7\u2022\u00b6\u00df\u00ae\u00a9\u2122\u00b4\u00a8\u2260\u00c6\u00d8"
    u"\u221e\u00b1\u2264\u2265\u00a5\u00b5\u2202\u2211\u220f\u03c0\u222b\u00aa"
    u"\u00ba\u03a9\u00e6\u00f8\u00bf\u00a1\u00ac\u221a\u0192\u2248\u2206\u00ab"
    u"\u00bb\u2026\u00a0\u00c0\u00c3\u00d5\u0152\u0153\u2013\u2014\u201c\u201d"
    u"\u2018\u2019\u00f7\u25ca\u00ff\u0178\u2044\u20ac\u2039\u203a\ufb01\ufb02"
    u"\u2021\u00b7\u201a\u201e\u2030\u00c2\u00ca\u00c1\u00cb\u00c8\u00cd\u00ce"
    u"\u00cf\u00cc\u00d3\u00d4\uf8ff\u00d2\u00da\u00db\u00d9\u0131\u02c6\u02dc"
    u"\u00af\u02d8\u02d9\u02da\u00b8\u02dd\u02db\u02c7";

/**
 * @brief Decodes a Unicode or Macintosh Roman name without locale conversion state.
 * @param bytes Encoded storage borrowed from the name table.
 * @param roman True when the record uses the single-byte Macintosh Roman encoding.
 * @return Owned UTF-8 text, empty for malformed pairs or embedded NULs.
 * @throws std::bad_alloc If decoded text cannot be allocated.
 */
[[nodiscard]] std::string DecodeName(Bytes bytes, bool roman) {
    if (!roman && bytes.size() % 2 != 0) {
        return {};
    }

    /*
     * Consume surrogate pairs together so each iteration emits one Unicode scalar.
     */
    std::string result;
    for (std::size_t i = 0; i < bytes.size();) {
        /*
         * Read one code unit. UTF-16 may need a second unit for a supplementary scalar.
         */
        std::uint32_t scalar;
        if (roman) {
            /*
             * ASCII bytes have the same value in both encodings.
             */
            const auto byte = bytes[i++];
            scalar          = byte < 128 ? byte : kRoman[byte - 128];
        } else {
            scalar = Read16(bytes, i);
            i += 2;
        }
        if (scalar == 0 || (scalar >= 0xdc00 && scalar <= 0xdfff)) {
            return {};
        }
        if (scalar >= 0xd800 && scalar <= 0xdbff) {
            if (i == bytes.size()) {
                return {};
            }

            /*
             * Supplementary characters start above the basic multilingual plane.
             */
            const auto low = Read16(bytes, i);
            i += 2;
            if (low < 0xdc00 || low > 0xdfff) {
                return {};
            }
            scalar = 0x10000 + ((scalar - 0xd800) << 10) + (low - 0xdc00);
        }

        /*
         * Emit the shortest UTF-8 sequence for each validated scalar.
         */
        if (scalar < 0x80) {
            result += static_cast<char>(scalar);
            continue;
        }
        if (scalar < 0x800) {
            result += static_cast<char>(0xc0 | (scalar >> 6));
        } else {
            if (scalar < 0x10000) {
                result += static_cast<char>(0xe0 | (scalar >> 12));
            } else {
                result += static_cast<char>(0xf0 | (scalar >> 18));
                result += static_cast<char>(0x80 | ((scalar >> 12) & 63));
            }
            result += static_cast<char>(0x80 | ((scalar >> 6) & 63));
        }
        result += static_cast<char>(0x80 | (scalar & 63));
    }
    return result;
}

/**
 * @brief Selects display names and retains localized spellings for exact queries.
 * @param table Complete name table with at least the six-byte header.
 * @param face Destination for decoded metadata.
 * @param budget Remaining encoded name bytes for this file.
 * @return True if the table identifies a family.
 * @throws std::bad_alloc If a name or alias cannot be stored.
 */
[[nodiscard]] bool ReadNames(Bytes table, Face& face, std::size_t& budget) {
    /*
     * Both supported versions put twelve-byte records before shared string storage.
     */
    const auto count   = Read16(table, 2);
    const auto storage = Read16(table, 4);
    if (Read16(table, 0) > 1 || storage > table.size() || 6 + 12 * count > storage) {
        return false;
    }

    /*
     * IDs 16 and 17 give typographic families and styles. IDs 1 and 2 are legacy names.
     * Prefer English display text within each group while retaining every searchable spelling.
     */
    std::array<int, 7> priorities{};
    for (std::size_t i = 0; i < count; ++i) {
        /*
         * Microsoft Unicode and Unicode-platform records use UTF-16BE.
         * Skip legacy code pages and metadata unrelated to face selection.
         */
        const auto record   = table.subspan(6 + 12 * i, 12);
        const auto platform = Read16(record, 0);
        const auto encoding = Read16(record, 2);
        const auto language = Read16(record, 4);
        const auto id       = Read16(record, 6);
        const bool roman    = platform == 1 && encoding == 0;
        if (!roman && platform != 0 && !(platform == 3 && (encoding <= 1 || encoding == 10))) {
            continue;
        }
        if (id != 1 && id != 2 && id != 4 && id != 6 && id != 16 && id != 17) {
            continue;
        }

        /*
         * Bound per-record decoding even if corrupt records repeatedly reference the same bytes.
         */
        const std::size_t length = Read16(record, 8);
        const std::size_t start  = storage + Read16(record, 10);
        if (length > 1024 || start + length > table.size()) {
            continue;
        }
        if (length > budget) {
            return false;
        }
        budget -= length;

        /*
         * A broken translation should not discard other languages of this face.
         */
        auto text = DecodeName(table.subspan(start, length), roman);
        if (text.empty()) {
            continue;
        }

        /*
         * Map alternative names to a common field before comparing display priorities.
         */
        const std::size_t field = id >= 16 ? id - 15 : id;
        const bool english      = (platform == 3 && language == 0x0409) || (roman && language == 0);
        const int  priority     = (id >= 16 ? 4 : 1) + (english ? 2 : platform == 0 ? 1 : 0);
        if (priority > priorities[field]) {
            priorities[field] = priority;
            switch (field) {
            case 1: face.font_.family_ = text; break;
            case 2: face.font_.style_ = text; break;
            case 4: face.font_.full_name_ = text; break;
            case 6: face.font_.postscript_name_ = text; break;
            }
        }
        if (field == 1) {
            if (!english) {
                face.font_.family_names_.emplace_back(platform == 3 ? language : 0, text);
            }
            face.families_.push_back(std::move(text));
        } else if (field == 4 || field == 6) {
            face.names_.push_back(std::move(text));
        }
    }
    return !face.font_.family_.empty();
}

/**
 * @brief Locates one face's name table without reading outlines or bitmap strikes.
 * @param input Open stream for the entire font file.
 * @param header Twelve-byte face header. The input is positioned just past it.
 * @param face Destination for valid name records.
 * @param budget Remaining encoded name bytes for this file.
 * @return False for unsupported signatures, invalid sizes or unreadable names.
 * @throws std::bad_alloc If metadata buffers cannot be allocated.
 */
[[nodiscard]] bool ReadFace(std::ifstream& input, Bytes header, Face& face, std::size_t& budget) {
    /*
     * Accept TrueType, CFF OpenType and the older Apple TrueType signature.
     * The SFNT search range limits a directory to fewer than 4096 tables.
     */
    const auto version = Read32(header, 0);
    const auto count   = Read16(header, 4);
    if ((version != 0x00010000 && version != 0x4f54544f && version != 0x74727565) || count == 0 ||
        count >= 4096) {
        return false;
    }

    /*
     * Fetch the directory in one read. Table offsets are absolute even inside a TTC.
     */
    std::vector<unsigned char> directory(16 * count);
    if (!ReadBlock(input, directory)) {
        return false;
    }
    for (std::size_t i = 0; i < directory.size(); i += 16) {
        if (Read32(directory, i) != 0x6e616d65) {
            continue;
        }

        /*
         * The storage base, string offset and length are each 16 bits.
         * Reject excessive sizes before allocating from an untrusted table length.
         */
        const auto start = Read32(directory, i + 8);
        const auto size  = Read32(directory, i + 12);
        if (size < 6 || size > 3 * 65536) {
            return false;
        }

        /*
         * The name table is the only payload needed by the index.
         */
        std::vector<unsigned char> table(size);
        return ReadAt(input, start, table) && ReadNames(table, face, budget);
    }
    return false;
}

}

/**
 * @brief Opens each candidate once and preserves the original collection indices.
 * @param path Absolute native file path.
 * @return Owned faces, empty for unreadable or unsupported files.
 * @throws std::bad_alloc If metadata or result storage runs out of memory.
 */
std::vector<Face> ReadFaces(const std::filesystem::path& path) {
    /*
     * Reading the header also verifies actual read access under the process sandbox.
     */
    std::ifstream                 input(path, std::ios::binary);
    std::array<unsigned char, 12> header;
    if (!input || !ReadBlock(input, header)) {
        return {};
    }

    /*
     * A single font starts at byte zero. Collections carry a bounded array of offsets.
     */
    std::vector<unsigned char> offsets;
    std::uint32_t              count = 1;
    if (Read32(header, 0) == 0x74746366) {
        count = Read32(header, 8);
        if (count == 0 || count > 256) {
            return {};
        }
        offsets.resize(4 * count);
        if (!ReadBlock(input, offsets)) {
            return {};
        }
    }

    /*
     * Skip individual malformed members without renumbering the rest of the file.
     */
    std::vector<Face> faces;

    /*
     * A corrupt collection may repeat offsets into one small string pool. Bound total
     * decoding work independently of the number of references to that pool.
     */
    std::size_t budget = 4 * 1024 * 1024;
    for (std::uint32_t index = 0; index < count; ++index) {
        /*
         * Transfer only successfully decoded records to the catalog builder.
         */
        if (!offsets.empty() && !ReadAt(input, Read32(offsets, 4 * index), header)) {
            continue;
        }

        /*
         * For standalone fonts the initial header read already positioned the stream.
         */
        Face face;
        if (ReadFace(input, header, face, budget)) {
            face.font_.path_  = path;
            face.font_.index_ = index;
            faces.push_back(std::move(face));
        }
    }
    return faces;
}

}
