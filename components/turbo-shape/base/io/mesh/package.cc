/**
 * @file package.cc
 * @brief ZIP central-directory processing for self-contained manufacturing files.
 */

#include "package.h"

#include "inflate.h"

namespace XOS::TS::Detail::Model {

namespace {

/**
 * @brief Computes the ZIP checksum of the complete uncompressed part.
 * @param text Uncompressed data.
 * @return IEEE CRC-32.
 */
uint32_t Checksum(Text text) {
    static constexpr auto kTable = [] {
        std::array<uint32_t, 256> table{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int j = 0; j < 8; ++j) {
                v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0u);
            }
            table[i] = v;
        }
        return table;
    }();
    uint32_t crc = UINT32_MAX;
    for (unsigned char c : text) {
        crc = kTable[(crc ^ c) & 255] ^ (crc >> 8);
    }
    return ~crc;
}

}

/**
 * @brief Reads a stored or DEFLATE-compressed primary model with verified byte boundaries.
 * @param bytes Complete ZIP document.
 * @param limit Uncompressed model size limit.
 * @return Owned XML.
 */
std::string Unpack(Text bytes, size_t limit) {
    const auto end = bytes.rfind("PK\x05\x06");
    Check(
        end != Text::npos && bytes.size() - end >= 22 &&
            end + 22 + Read<uint16_t>(bytes, end + 20) == bytes.size(),
        "Invalid package directory");
    const auto entries = Read<uint16_t>(bytes, end + 10);
    size_t     pos     = Read<uint32_t>(bytes, end + 16);
    Check(pos + Read<uint32_t>(bytes, end + 12) == end && Read<uint32_t>(bytes, end + 4) == 0);
    std::string model;
    for (unsigned i = 0; i < entries; ++i) {
        Check(pos + 46 <= end && Read<uint32_t>(bytes, pos) == 0x02014b50);
        const size_t length = Read<uint16_t>(bytes, pos + 28);
        const auto   name   = bytes.substr(pos + 46, length);
        const auto   header = pos;
        pos += 46 + length + Read<uint16_t>(bytes, pos + 30) + Read<uint16_t>(bytes, pos + 32);
        Check(pos <= end);
        if (!name.ends_with(".model") && !name.ends_with(".amf")) {
            continue;
        }
        Check(model.empty(), "Multiple external model parts require explicit composition");
        const size_t local  = Read<uint32_t>(bytes, header + 42);
        const size_t raw    = Read<uint32_t>(bytes, header + 24),
                     packed = Read<uint32_t>(bytes, header + 20);
        const auto method   = Read<uint16_t>(bytes, header + 10);
        Check(
            raw > 0 && raw <= limit && (Read<uint16_t>(bytes, header + 8) & 1) == 0 &&
            (method == 0 || method == 8));
        Check(
            Read<uint32_t>(bytes, local) == 0x04034b50 &&
            Read<uint16_t>(bytes, local + 8) == method);
        const size_t offset =
            local + 30 + Read<uint16_t>(bytes, local + 26) + Read<uint16_t>(bytes, local + 28);
        Check(
            offset + packed <= end &&
            bytes.substr(local + 30, Read<uint16_t>(bytes, local + 26)) == name);
        const auto part = bytes.substr(offset, packed);
        if (method == 0) {
            Check(raw == packed);
            model = part;
        } else {
            model = Inflate(part, raw);
        }
        Check(
            Checksum(model) == Read<uint32_t>(bytes, header + 16),
            "Invalid manufacturing model CRC");
    }
    Check(pos == end && !model.empty(), "Missing primary model part");
    return model;
}

/**
 * @brief Stores the model and OPC metadata with central directory and local sizes in agreement.
 * @param model Manufacturing XML.
 * @param bytes Output ZIP package.
 */
void Pack(Text model, std::string& bytes) {
    constexpr Text kContent =
        R"(<?xml version="1.0" encoding="UTF-8"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/></Types>)";
    constexpr Text kRelations =
        R"(<?xml version="1.0" encoding="UTF-8"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Target="/3D/3dmodel.model" Id="rel0" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/></Relationships>)";
    Check(model.size() < UINT32_MAX - 4096);
    std::string directory;
    const auto  store = [&](Text name, Text data) {
        const auto  offset = bytes.size();
        std::string common;
        for (uint16_t field : {20, 0, 0, 0, 33}) {
            Put(common, field);
        }
        Put(common, Checksum(data));
        Put<uint32_t>(common, data.size());
        Put<uint32_t>(common, data.size());
        Put<uint16_t>(common, name.size());
        Put<uint16_t>(common, 0);
        Put<uint32_t>(bytes, 0x04034b50);
        bytes += common;
        bytes += name;
        bytes += data;
        Put<uint32_t>(directory, 0x02014b50);
        Put<uint16_t>(directory, 20);
        directory += common;
        directory.append(10, '\0');
        Put<uint32_t>(directory, offset);
        directory += name;
    };
    store("[Content_Types].xml", kContent);
    store("_rels/.rels", kRelations);
    store("3D/3dmodel.model", model);
    const auto offset = bytes.size();
    bytes += directory;
    Put<uint32_t>(bytes, 0x06054b50);
    Put<uint32_t>(bytes, 0);
    Put<uint16_t>(bytes, 3);
    Put<uint16_t>(bytes, 3);
    Put<uint32_t>(bytes, directory.size());
    Put<uint32_t>(bytes, offset);
    Put<uint16_t>(bytes, 0);
}

}
