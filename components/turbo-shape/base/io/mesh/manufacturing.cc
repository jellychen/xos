/**
 * @file manufacturing.cc
 * @brief 3MF build instances, component transforms and AMF triangle volumes.
 */

#include "package.h"

#include <limits>
#include <map>

namespace XOS::TS::Detail::Model {

namespace {

/**
 * @brief Holds object-local triangles or references until the build graph is available.
 */
struct Object {
    /**
     * @brief Vertices and triangles whose indices are local to this object.
     */
    std::vector<glm::dvec3> points_;
    std::vector<glm::uvec3> triangles_;

    /**
     * @brief Child object identifiers and local-to-parent transformations.
     */
    std::vector<std::pair<uint32_t, glm::dmat4>> children_;
};

/**
 * @brief Finds one quoted XML attribute with an exact, unprefixed name.
 * @param attributes Remainder of the opening tag.
 * @param name Property to retrieve.
 * @return Borrowed value or empty on absence.
 */
Text Attribute(Text attributes, Text name) {
    while (!attributes.empty()) {
        auto key = Take(attributes, '=');
        if (attributes.empty()) {
            break;
        }
        key              = Word(key);
        const auto start = attributes.find_first_not_of(" \r\n\t");
        Check(start != Text::npos);
        attributes.remove_prefix(start);
        const char quote = attributes.front();
        Check(quote == '"' || quote == '\'', "Expected quoted XML attribute");
        attributes.remove_prefix(1);
        Check(attributes.find(quote) != Text::npos);
        const auto value = Take(attributes, quote);
        if (key == name) {
            return value;
        }
    }
    return {};
}

/**
 * @brief Flattens one build instance without allowing cycles or external object references.
 * @param objects Parsed model resources.
 * @param root Root object index.
 * @param transform Unit conversion and instance matrix.
 * @param mesh Output geometry budget.
 * @param budget Remaining number of object expansions.
 */
void Instance(
    const std::map<uint32_t, Object>& objects,
    uint32_t                          root,
    const glm::dmat4&                 transform,
    Geometry&                         mesh,
    size_t&                           budget) {
    std::vector<uint32_t> chain;
    const auto emit = [&](const auto& self, uint32_t id, const glm::dmat4& matrix) -> void {
        Check(
            budget && chain.size() < 128 &&
                std::find(chain.begin(), chain.end(), id) == chain.end(),
            "Invalid manufacturing assembly");
        --budget;
        chain.push_back(id);
        const auto&  object = objects.at(id);
        const size_t start  = mesh.points_.size();
        const auto   det    = glm::determinant(glm::dmat3(matrix));
        Check(
            std::isfinite(det) && det != 0 &&
            (!object.triangles_.empty() || !object.children_.empty()));
        for (const auto& v : object.points_) {
            /*
             * Parse in binary64 and apply unit and occurrence transforms before
             * narrowing. Valid decimal coordinates can underflow a float reader.
             */
            const auto     world = glm::dvec3(matrix * glm::dvec4(v, 1.));
            constexpr auto kMax  = std::numeric_limits<float>::max();
            Check(
                std::abs(world.x) <= kMax && std::abs(world.y) <= kMax && std::abs(world.z) <= kMax,
                "Manufacturing coordinate outside mesh precision");
            mesh.Add(glm::vec3(world));
        }
        for (auto t : object.triangles_) {
            Check(
                t.x < object.points_.size() && t.y < object.points_.size() &&
                t.z < object.points_.size());
            if (det < 0) {
                std::swap(t.y, t.z);
            }
            mesh.Triangle(start + t.x, start + t.y, start + t.z);
        }
        for (const auto& [child, local] : object.children_) {
            self(self, child, matrix * local);
        }
        chain.pop_back();
    };
    emit(emit, root, transform);
}

}

/**
 * @brief Reads a bounded XML token stream without fetching entities or extracting any paths.
 * @param bytes Manufacturing package or AMF XML.
 * @param format 3MF or AMF.
 * @param mesh Result in millimeters.
 */
void LoadManufacturing(Text bytes, Encoding format, Geometry& mesh) {
    std::string storage;
    if (bytes.starts_with("PK\x03\x04")) {
        storage = Unpack(bytes, mesh.max_bytes_);
        bytes   = storage;
    }
    bool                       amf  = format == Encoding::AMF;
    bool                       root = false;
    std::map<uint32_t, Object> objects;
    Object                     build;
    Object*                    current = nullptr;
    std::vector<Text>          stack;
    glm::dvec3                 point(0);
    glm::uvec3                 triangle(0);
    unsigned                   fields = 0;
    size_t                     points = 0, corners = 0;
    double                     scale = 1;
    while (!bytes.empty()) {
        auto value = Take(bytes, '<');
        if (bytes.empty()) {
            Check(Word(value).empty());
            break;
        }
        if (bytes.starts_with("!--")) {
            const auto end = bytes.find("-->");
            Check(end != Text::npos);
            bytes.remove_prefix(end + 3);
            continue;
        }
        Check(bytes.find('>') != Text::npos);
        auto tag = Take(bytes, '>');
        if (tag.starts_with('?')) {
            continue;
        }
        Check(!tag.starts_with('!'), "Unsupported XML declaration");
        const bool close = tag.starts_with('/'), empty = tag.ends_with('/');
        if (close) {
            tag.remove_prefix(1);
        }
        if (empty) {
            tag.remove_suffix(1);
        }
        auto name = Word(tag);
        if (const auto colon = name.find(':'); colon != Text::npos) {
            name.remove_prefix(colon + 1);
        }
        if (close) {
            Check(!stack.empty() && stack.back() == name && !empty, "Mismatched XML element");
            stack.pop_back();
            if (name == "object") {
                current = nullptr;
            }
            if (amf && current) {
                if (name == "x" || name == "y" || name == "z") {
                    point[name[0] - 'x'] = Number<double>(Word(value));
                    fields |= 1u << (name[0] - 'x');
                } else if (name == "v1" || name == "v2" || name == "v3") {
                    triangle[name[1] - '1'] = Number<uint32_t>(Word(value));
                    fields |= 1u << (name[1] - '1');
                } else if (name == "vertex") {
                    Check(fields == 7 && ++points <= mesh.max_elements_);
                    current->points_.push_back(point);
                } else if (name == "triangle") {
                    Check(fields == 7 && (corners += 3) <= mesh.max_elements_);
                    current->triangles_.push_back(triangle);
                }
            }
            continue;
        }
        if (stack.empty()) {
            Check(!root && (name == "amf" || name == "model"), "Expected a manufacturing model");
            root            = true;
            amf             = name == "amf";
            const auto unit = Attribute(tag, "unit");
            if (unit == "inch") {
                scale = 25.4;
            } else if (unit == "foot" || unit == "feet") {
                scale = 304.8;
            } else if (unit == "meter") {
                scale = 1000;
            } else if (unit == "centimeter") {
                scale = 10;
            } else if (unit == "micron") {
                scale = .001;
            } else {
                Check(unit.empty() || unit == "millimeter", "Unknown manufacturing unit");
            }
            Check(
                Attribute(tag, "requiredextensions").empty(), "Unsupported required 3MF extension");
        }
        if (!empty) {
            Check(stack.size() < 128);
            stack.push_back(name);
        }
        if (name == "object") {
            const auto id = Number<uint32_t>(Attribute(tag, "id"));
            Check(!current && !empty && !objects.contains(id));
            current = &objects[id];
            if (amf) {
                build.children_.emplace_back(id, glm::dmat4(1));
            }
        } else if (name == "item" || name == "component") {
            Check(!amf && (name == "item" || current));
            auto matrix    = glm::dmat4(1);
            auto transform = Attribute(tag, "transform");
            if (!transform.empty()) {
                for (int i = 0; i < 12; ++i) {
                    matrix[i / 3][i % 3] = Number<double>(Word(transform));
                }
                Check(Word(transform).empty());
            }
            auto& parent = name == "item" ? build : *current;
            parent.children_.emplace_back(Number<uint32_t>(Attribute(tag, "objectid")), matrix);
        } else if (name == "vertex" || name == "triangle") {
            Check(current && (!amf || !empty));
            fields = 0;
            if (!amf && name == "vertex") {
                Check(++points <= mesh.max_elements_);
                current->points_.push_back(
                    {Number<double>(Attribute(tag, "x")),
                     Number<double>(Attribute(tag, "y")),
                     Number<double>(Attribute(tag, "z"))});
            } else if (!amf) {
                Check((corners += 3) <= mesh.max_elements_);
                current->triangles_.push_back(
                    {Number<uint32_t>(Attribute(tag, "v1")),
                     Number<uint32_t>(Attribute(tag, "v2")),
                     Number<uint32_t>(Attribute(tag, "v3"))});
            }
        } else if (name == "constellation" || name == "edge") {
            throw std::invalid_argument("Unsupported curved or instanced AMF data");
        }
    }
    Check(stack.empty() && root && !build.children_.empty(), "Incomplete manufacturing scene");
    auto units    = glm::dmat4(scale);
    units[3][3]   = 1;
    size_t budget = mesh.max_elements_;
    for (const auto& [id, matrix] : build.children_) {
        Instance(objects, id, units * matrix, mesh, budget);
    }
}

/**
 * @brief Writes a single manufacturing object with millimeter coordinates.
 * @param source Source vertices.
 * @param format AMF or packaged 3MF.
 * @param triangles Complete triangle indices.
 * @param bytes Output model or package.
 */
void SaveManufacturing(
    const MeshView& source,
    Encoding        format,
    Triangles       triangles,
    std::string&    bytes) {
    const bool  amf = format == Encoding::AMF;
    std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>)";
    xml +=
        amf ? R"(<amf unit="millimeter" version="1.1">)"
            : R"(<model unit="millimeter" xml:lang="en-US" xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02"><resources>)";
    xml += amf ? R"(<object id="1">)" : R"(<object id="1" type="model">)";
    xml += "<mesh><vertices>";
    for (const auto& p : source.points_) {
        const auto x = Decimal(p.x), y = Decimal(p.y), z = Decimal(p.z);
        xml += amf ? "<vertex><coordinates><x>" + x + "</x><y>" + y + "</y><z>" + z +
                         "</z></coordinates></vertex>"
                   : "<vertex x=\"" + x + "\" y=\"" + y + "\" z=\"" + z + "\"/>";
    }
    xml += amf ? "</vertices><volume>" : "</vertices><triangles>";
    for (size_t i = 0; i < triangles.size(); i += 3) {
        const auto a = Decimal(triangles[i]), b = Decimal(triangles[i + 1]),
                   c = Decimal(triangles[i + 2]);
        xml += amf ? "<triangle><v1>" + a + "</v1><v2>" + b + "</v2><v3>" + c + "</v3></triangle>"
                   : "<triangle v1=\"" + a + "\" v2=\"" + b + "\" v3=\"" + c + "\"/>";
    }
    if (amf) {
        xml += "</volume></mesh></object></amf>";
        bytes.swap(xml);
    } else {
        xml +=
            R"(</triangles></mesh></object></resources><build><item objectid="1"/></build></model>)";
        Pack(xml, bytes);
    }
}

}
