/**
 * @file ply.cc
 * @brief Schema-directed ASCII, little-endian and big-endian PLY interchange.
 */

#include "codec.h"

#include <tuple>

namespace XOS::TS::Detail::Model {

namespace {

/**
 * @brief Records the scalar or list type of one named PLY field.
 */
struct Field {
    /**
     * @brief Length type for a list, scalar type of each item, and source name.
     */
    Text length_, type_, name_;
};

/**
 * @brief Decodes one declared scalar in the file's byte order.
 * @param bytes Remaining payload.
 * @param type PLY scalar name.
 * @param ascii Read whitespace-delimited fields.
 * @param big Select big-endian binary encoding.
 * @return Value promoted to double without losing 32-bit integers.
 */
double Scalar(Text& bytes, Text type, bool ascii, bool big) {
    const auto read = [&]<class T>() -> double {
        if (ascii) {
            return Number<T>(Word(bytes));
        }
        const auto value = Read<T>(bytes, 0, big);
        bytes.remove_prefix(sizeof(T));
        return value;
    };
    if (type == "char" || type == "int8") {
        return read.template operator()<int8_t>();
    }
    if (type == "uchar" || type == "uint8") {
        return read.template operator()<uint8_t>();
    }
    if (type == "short" || type == "int16") {
        return read.template operator()<int16_t>();
    }
    if (type == "ushort" || type == "uint16") {
        return read.template operator()<uint16_t>();
    }
    if (type == "int" || type == "int32") {
        return read.template operator()<int32_t>();
    }
    if (type == "uint" || type == "uint32") {
        return read.template operator()<uint32_t>();
    }
    if (type == "float" || type == "float32") {
        return read.template operator()<float>();
    }
    if (type == "double" || type == "float64") {
        return read.template operator()<double>();
    }
    throw std::invalid_argument("Unknown PLY property type");
}

}

/**
 * @brief Reads properties in declared order and consumes unneeded data without guessing strides.
 * @param bytes Source.
 * @param format PLY.
 * @param mesh Unpublished output.
 */
void LoadPly(Text bytes, SoupFormat format, Geometry& mesh) {
    static_cast<void>(format);
    auto line = Take(bytes, '\n');
    Check(Word(line) == "ply", "Missing PLY header");
    line = Take(bytes, '\n');
    Check(Word(line) == "format");
    const auto encoding = Word(line);
    const bool ascii = encoding == "ascii", big = encoding == "binary_big_endian";
    Check((ascii || big || encoding == "binary_little_endian") && Word(line) == "1.0");
    using Schema = std::vector<Field>;
    std::vector<std::tuple<Text, uint32_t, Schema>> elements;
    while (true) {
        Check(!bytes.empty(), "Truncated PLY header");
        line              = Take(bytes, '\n');
        const auto record = Word(line);
        if (record == "end_header") {
            break;
        }
        if (record == "element") {
            const auto name  = Word(line);
            const auto count = Number<uint32_t>(Word(line));
            Check(count <= mesh.limits_.max_elements_);
            elements.emplace_back(name, count, Schema{});
        } else if (record == "property") {
            Check(!elements.empty());
            Field field;
            field.type_ = Word(line);
            if (field.type_ == "list") {
                field.length_ = Word(line);
                field.type_   = Word(line);
            }
            field.name_ = Word(line);
            std::get<2>(elements.back()).push_back(field);
        } else {
            Check(
                record == "comment" || record == "obj_info" || record.empty(),
                "Unknown PLY header entry");
        }
    }
    const auto read  = [&](Text type) { return Scalar(bytes, type, ascii, big); };
    const auto index = [&](Text type) {
        const auto value = read(type);
        Check(value >= 0 && value <= UINT32_MAX && std::trunc(value) == value);
        return static_cast<uint32_t>(value);
    };
    for (const auto& [name, count, fields] : elements) {
        Check(!fields.empty() || count == 0);
        for (size_t i = 0; i < count; ++i) {
            glm::vec3 p(std::numeric_limits<float>::quiet_NaN()), normal(0), color(0);
            bool      hasNormal = false, hasColor = false, face = false;
            for (const auto& field : fields) {
                const auto key = field.name_;
                if (!field.length_.empty()) {
                    const auto n = index(field.length_);
                    Check(n <= mesh.limits_.max_elements_);
                    if (name == "face" && (key == "vertex_indices" || key == "vertex_index")) {
                        Check(
                            n >= 3 && mesh.indices_.size() + n <= mesh.limits_.max_elements_ &&
                            !face);
                        mesh.sizes_.push_back(n);
                        for (size_t j = 0; j < n; ++j) {
                            mesh.indices_.push_back(index(field.type_));
                        }
                        face = true;
                    } else {
                        for (size_t j = 0; j < n; ++j) {
                            read(field.type_);
                        }
                    }
                    continue;
                }
                const auto value = read(field.type_);
                if (name == "vertex") {
                    if (key == "x" || key == "y" || key == "z") {
                        p[key[0] - 'x'] = value;
                    } else if (key == "nx" || key == "ny" || key == "nz") {
                        normal[key[1] - 'x'] = value;
                        hasNormal            = true;
                    } else if (key == "red" || key == "green" || key == "blue") {
                        color[key == "red" ? 0 : key == "green" ? 1 : 2] = value / 255;
                        hasColor                                         = true;
                    }
                }
            }
            Check(name != "face" || face, "Missing PLY polygon list");
            if (name == "vertex") {
                mesh.Add(p);
                if (hasNormal) {
                    mesh.normals_.push_back(normal);
                }
                if (hasColor) {
                    mesh.colors_.push_back(color);
                }
            }
        }
    }
}

/**
 * @brief Writes a binary little-endian polygon stream with 32-bit list counts.
 * @param soup Source.
 * @param format PLY.
 * @param triangles Unused for native polygon lists.
 * @param bytes Destination.
 */
void SavePly(const Soup& soup, SoupFormat format, Triangles triangles, std::string& bytes) {
    static_cast<void>(format);
    static_cast<void>(triangles);
    const bool normals = soup.HasVerticesNormal(), colors = !soup.VerticesColor().Empty();
    bytes = "ply\nformat binary_little_endian 1.0\nelement vertex " +
            Decimal(soup.VerticesCount()) +
            "\nproperty float x\nproperty float y\nproperty float z\n";
    if (normals) {
        bytes += "property float nx\nproperty float ny\nproperty float nz\n";
    }
    if (colors) {
        bytes += "property uchar red\nproperty uchar green\nproperty uchar blue\n";
    }
    bytes += "element face " + Decimal(soup.FacesCount()) +
             "\nproperty list uint int vertex_indices\nend_header\n";
    for (size_t i = 0; i < soup.VerticesCount(); ++i) {
        for (int k = 0; k < 3; ++k) {
            Put(bytes, soup.Vertices()[i][k]);
        }
        if (normals) {
            for (int k = 0; k < 3; ++k) {
                Put(bytes, soup.VerticesNormal()[i][k]);
            }
        }
        if (colors) {
            for (int k = 0; k < 3; ++k) {
                const auto color = soup.VerticesColor()[i][k];
                Check(std::isfinite(color));
                bytes.push_back(char(std::lround(std::clamp(color, 0.f, 1.f) * 255)));
            }
        }
    }
    Faces(soup, [&](size_t first, uint32_t count) {
        Put(bytes, count);
        for (size_t j = first; j < first + count; ++j) {
            Check(soup.FacesIndices()[j] <= INT32_MAX);
            Put(bytes, soup.FacesIndices()[j]);
        }
    });
}

}
