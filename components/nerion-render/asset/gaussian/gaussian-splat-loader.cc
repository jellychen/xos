/**
 * @file gaussian-splat-loader.cc
 * @brief Decode scalar PLY vertex attributes and the legacy packed Gaussian record format.
 */

#include "gaussian-splat-loader.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Supported encodings for PLY scalar properties.
 */
enum class Scalar {
    I8,
    U8,
    I16,
    U16,
    I32,
    U32,
    F32,
    F64
};

/**
 * @brief One scalar field in the declared vertex row, in source order.
 */
struct Property {
    /**
     * @brief Authored field name and its binary representation.
     */
    std::string name_;
    Scalar      type_;
};

/**
 * @brief Resolve canonical PLY scalar type names and their common numerical aliases.
 * @param name Type name read from the file header.
 * @return Binary type of the declared scalar.
 */
Scalar ScalarType(const std::string& name) {
    constexpr std::array<const char*, 8> kShort{
        "char", "uchar", "short", "ushort", "int", "uint", "float", "double"};
    constexpr std::array<const char*, 8> kSized{
        "int8", "uint8", "int16", "uint16", "int32", "uint32", "float32", "float64"};
    for (std::size_t i = 0; i < kShort.size(); ++i) {
        if (name == kShort[i] || name == kSized[i]) {
            return static_cast<Scalar>(i);
        }
    }
    throw std::invalid_argument("Unsupported Gaussian PLY property type: " + name);
}

/**
 * @brief Return the byte width of a scalar.
 * @param type PLY storage type.
 * @return Byte count of the binary encoding.
 */
unsigned Width(Scalar type) {
    constexpr std::array<unsigned, 8> kWidths{1, 1, 2, 2, 4, 4, 4, 8};
    return kWidths[static_cast<unsigned>(type)];
}

/**
 * @brief Read an unaligned binary scalar using the file's declared endian order.
 * @param bytes Start of a complete field within the current row.
 * @param type Scalar encoding.
 * @param bigEndian True for the PLY big-endian format.
 * @return Numerically decoded scalar.
 */
double Decode(const unsigned char* bytes, Scalar type, bool bigEndian) {
    const unsigned width = Width(type);
    std::uint64_t  bits{};
    for (unsigned i = 0; i < width; ++i) {
        bits |= std::uint64_t(bytes[bigEndian ? width - 1 - i : i]) << (8 * i);
    }
    switch (type) {
    case Scalar::I8:  return std::bit_cast<std::int8_t>(std::uint8_t(bits));
    case Scalar::I16: return std::bit_cast<std::int16_t>(std::uint16_t(bits));
    case Scalar::I32: return std::bit_cast<std::int32_t>(std::uint32_t(bits));
    case Scalar::F32: return std::bit_cast<float>(std::uint32_t(bits));
    case Scalar::F64: return std::bit_cast<double>(bits);
    default:          return double(bits);
    }
}

/**
 * @brief Reject a malformed header count before it becomes an allocation size.
 * @param count Number of Gaussian records.
 */
void ValidateCount(std::uintmax_t count) {
    if (!count || count > std::uintmax_t(std::numeric_limits<int>::max())) {
        throw std::invalid_argument("Invalid Gaussian vertex count");
    }
}

/**
 * @brief Load a standard Gaussian PLY beginning with the vertex element.
 * @param input Open binary stream positioned at the file start.
 * @param byteCount Full local file length.
 * @param space Encoding of decoded color coefficients.
 * @return Ready-to-render Gaussian node.
 */
std::shared_ptr<GaussianSplats>
ReadPly(std::istream& input, std::uintmax_t byteCount, TextureColorSpace space) {
    bool                  ascii           = false;
    bool                  bigEndian       = false;
    bool                  format          = false;
    bool                  vertices        = false;
    bool                  inVertexElement = false;
    bool                  ended           = false;
    std::size_t           count{};
    std::vector<Property> properties;
    std::string           line;
    std::getline(input, line);
    if (line != "ply" && line != "ply\r") {
        throw std::invalid_argument("Expected a Gaussian PLY header");
    }
    while (std::getline(input, line)) {
        std::istringstream header{line};
        std::string        tag;
        header >> tag;
        if (tag == "end_header") {
            ended = true;
            break;
        }
        if (tag == "format") {
            std::string encoding;
            std::string version;
            header >> encoding >> version;
            if (format || version != "1.0") {
                throw std::invalid_argument("Expected Gaussian PLY format version 1.0");
            }
            ascii     = encoding == "ascii";
            bigEndian = encoding == "binary_big_endian";
            format    = ascii || bigEndian || encoding == "binary_little_endian";
        } else if (tag == "element") {
            std::string name;
            std::size_t length{};
            if (!(header >> name >> length)) {
                throw std::invalid_argument("Malformed Gaussian PLY element");
            }
            inVertexElement = name == "vertex";
            // The trained-model schema places its vertex table before any other payload.
            if (!vertices && !inVertexElement && length != 0) {
                throw std::invalid_argument("Gaussian PLY expects the vertex table first");
            }
            if (inVertexElement) {
                if (vertices) {
                    throw std::invalid_argument("Duplicate Gaussian PLY vertex table");
                }
                vertices = true;
                count    = length;
            }
        } else if (tag == "property" && inVertexElement) {
            std::string type;
            std::string name;
            if (!(header >> type >> name) || type == "list" ||
                std::ranges::find(properties, name, &Property::name_) != properties.end()) {
                throw std::invalid_argument("Gaussian PLY requires unique scalar vertex fields");
            }
            properties.push_back({std::move(name), ScalarType(type)});
        }
    }
    ValidateCount(count);
    if (!format || !ended || !vertices) {
        throw std::invalid_argument("Incomplete Gaussian PLY header");
    }
    const auto field = [&](const std::string& name) {
        return std::ranges::find(properties, name, &Property::name_) - properties.begin();
    };
    constexpr std::array kNames{
        "x",
        "y",
        "z",
        "scale_0",
        "scale_1",
        "scale_2",
        "rot_0",
        "rot_1",
        "rot_2",
        "rot_3",
        "f_dc_0",
        "f_dc_1",
        "f_dc_2",
        "opacity"};
    std::array<std::size_t, kNames.size()> offsets{};
    for (std::size_t i = 0; i < kNames.size(); ++i) {
        offsets[i] = field(kNames[i]);
        if (offsets[i] == properties.size()) {
            throw std::invalid_argument("Missing Gaussian PLY field: " + std::string(kNames[i]));
        }
    }
    const auto extra = std::ranges::count_if(
        properties, [](const Property& property) { return property.name_.starts_with("f_rest_"); });
    if (extra != 0 && extra != 9 && extra != 24 && extra != 45) {
        throw std::invalid_argument(
            "Gaussian PLY supports spherical harmonic degrees zero through three");
    }
    std::vector<std::size_t> harmonicIndices;
    for (int i = 0; i < extra; ++i) {
        const auto index = field("f_rest_" + std::to_string(i));
        if (std::size_t(index) == properties.size()) {
            throw std::invalid_argument("Gaussian PLY harmonic indices must be consecutive");
        }
        harmonicIndices.push_back(index);
    }
    std::size_t recordSize{};
    for (const auto& property : properties) {
        recordSize += Width(property.type_);
    }
    const auto dataOffset = input.tellg();
    const auto minRowSize = ascii ? properties.size() : recordSize;
    if (dataOffset < 0 || std::uintmax_t(dataOffset) > byteCount ||
        count > (byteCount - std::uintmax_t(dataOffset)) / minRowSize) {
        throw std::invalid_argument("Truncated Gaussian PLY payload");
    }

    std::vector<GaussianSplat> splats;
    std::vector<float>         harmonics;
    splats.reserve(count);
    harmonics.reserve(count * harmonicIndices.size());
    std::vector<unsigned char> bytes(recordSize);
    std::vector<float>         values(properties.size());
    constexpr float            kDc = 0.2820947918f;
    for (std::size_t row = 0; row < count; ++row) {
        if (ascii) {
            for (auto& value : values) {
                if (!(input >> value)) {
                    throw std::invalid_argument("Truncated Gaussian PLY text row");
                }
            }
        } else {
            if (!input.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) {
                throw std::invalid_argument("Truncated Gaussian PLY binary row");
            }
            std::size_t offset{};
            for (std::size_t i = 0; i < properties.size(); ++i) {
                const auto type = properties[i].type_;
                values[i]       = float(Decode(bytes.data() + offset, type, bigEndian));
                offset += Width(type);
            }
        }
        const auto value = [&](std::size_t i) { return values[offsets[i]]; };
        // Graphdeco stores log scale and opacity logits, with quaternion W before XYZ.
        const float opacity = 1.0f / (1.0f + std::exp(-value(13)));
        splats.push_back({
            {value(0), value(1), value(2)},
            {std::exp(value(3)), std::exp(value(4)), std::exp(value(5))},
            {value(6), value(7), value(8), value(9)},
            {0.5f + kDc * value(10), 0.5f + kDc * value(11), 0.5f + kDc * value(12), opacity}
        });
        for (const auto index : harmonicIndices) {
            harmonics.push_back(values[index]);
        }
    }
    return std::make_shared<GaussianSplats>(std::move(splats), std::move(harmonics), space);
}

/**
 * @brief Decode the packed position, linear scale, RGBA and byte quaternion records.
 * @param input Binary stream at the first record.
 * @param byteCount Total payload size.
 * @param space Authored color encoding.
 * @return Ready-to-render Gaussian node.
 */
std::shared_ptr<GaussianSplats>
ReadPacked(std::istream& input, std::uintmax_t byteCount, TextureColorSpace space) {
    constexpr int kRecordBytes = 32;
    const auto    count        = byteCount / kRecordBytes;
    ValidateCount(count);
    if (byteCount % kRecordBytes != 0) {
        throw std::invalid_argument("Packed Gaussian files require complete 32-byte records");
    }
    std::vector<GaussianSplat> splats;
    splats.reserve(count);
    for (std::uintmax_t i = 0; i < count; ++i) {
        std::array<unsigned char, kRecordBytes> bytes;
        if (!input.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) {
            throw std::runtime_error("Truncated packed Gaussian file");
        }
        const auto value = [&](unsigned offset) {
            return float(Decode(bytes.data() + offset, Scalar::F32, false));
        };
        const auto rotation = [&](unsigned offset) { return (float(bytes[offset]) - 128) / 128; };
        splats.push_back({
            {value(0), value(4), value(8)},
            {value(12), value(16), value(20)},
            {rotation(28), rotation(29), rotation(30), rotation(31)},
            {bytes[24] / 255.0f, bytes[25] / 255.0f, bytes[26] / 255.0f, bytes[27] / 255.0f}
        });
    }
    return std::make_shared<GaussianSplats>(std::move(splats), std::vector<float>{}, space);
}

}  // namespace

/**
 * @brief Open a trained Gaussian file, choosing the PLY or packed decoder.
 * @param path Source path on the local filesystem.
 * @param colorSpace RGB encoding specified by the application.
 * @return Ready-to-render Gaussian node.
 */
std::shared_ptr<GaussianSplats> GaussianSplatLoader::Load(
    const std::filesystem::path& path,
    TextureColorSpace            colorSpace) const {
    std::ifstream input{path, std::ios::binary | std::ios::ate};
    const auto    size = input.tellg();
    if (!input || size <= 0) {
        throw std::runtime_error("Cannot read Gaussian model: " + path.string());
    }
    input.imbue(std::locale::classic());
    input.seekg(0);
    auto extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (extension == ".splat") {
        return ReadPacked(input, std::uintmax_t(size), colorSpace);
    }
    return ReadPly(input, std::uintmax_t(size), colorSpace);
}

}  // namespace XOS::Nerion
