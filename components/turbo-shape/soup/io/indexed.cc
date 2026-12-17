/**
 * @file indexed.cc
 * @brief Polygon geometry in classic VRML, XML X3D and ASCII VTK PolyData.
 */

#include "codec.h"

namespace XOS::TS::Detail::Model {

namespace {

/**
 * @brief Consumes a number separated by commas or whitespace.
 * @param text Remaining array field.
 * @return Individual number without delimiters.
 */
Text Item(Text& text) {
    constexpr Text kSeparators = " ,\t\r\n";
    text.remove_prefix(std::min(text.size(), text.find_first_not_of(kSeparators)));
    const auto item = text.substr(0, text.find_first_of(kSeparators));
    text.remove_prefix(item.size());
    return item;
}

/**
 * @brief Extracts a quoted XML attribute or a classic bracketed array.
 * @param block One indexed face set.
 * @param key Field name.
 * @param xml Whether fields use XML quoting.
 * @return Borrowed array payload.
 */
Text Array(Text block, Text key, bool xml) {
    const auto index = block.find(key);
    Check(index != Text::npos, "Missing indexed geometry property");
    block.remove_prefix(index + key.size());
    const auto start = block.find_first_not_of(" \r\n\t=");
    Check(start != Text::npos);
    const auto delimiter = block[start];
    Check(xml ? (delimiter == '"' || delimiter == '\'') : delimiter == '[');
    block.remove_prefix(start + 1);
    const auto end = block.find(xml ? delimiter : ']');
    Check(end != Text::npos, "Unterminated geometry property");
    return block.substr(0, end);
}

/**
 * @brief Reads ASCII legacy VTK polygons after checking the declared list sizes.
 * @param bytes Complete file.
 * @param mesh Private output.
 */
void Vtk(Text bytes, Geometry& mesh) {
    Check(Take(bytes, '\n').starts_with("# vtk DataFile"));
    Take(bytes, '\n');
    Check(
        Word(bytes) == "ASCII" && Word(bytes) == "DATASET" && Word(bytes) == "POLYDATA" &&
            Word(bytes) == "POINTS",
        "Expected ASCII VTK POLYDATA");
    const auto n      = Number<uint32_t>(Word(bytes));
    const auto scalar = Word(bytes);
    Check((scalar == "float" || scalar == "double") && n <= mesh.limits_.max_elements_);
    for (size_t i = 0; i < n; ++i) {
        mesh.Add(Vector(bytes));
    }
    Check(Word(bytes) == "POLYGONS");
    const auto faces = Number<uint32_t>(Word(bytes)), total = Number<uint32_t>(Word(bytes));
    for (size_t i = 0; i < faces; ++i) {
        const auto size = Number<uint32_t>(Word(bytes));
        Check(size >= 3 && mesh.indices_.size() + size <= mesh.limits_.max_elements_);
        mesh.sizes_.push_back(size);
        for (size_t j = 0; j < size; ++j) {
            mesh.indices_.push_back(Number<uint32_t>(Word(bytes)));
        }
    }
    Check(mesh.indices_.size() + faces == total, "Inconsistent VTK polygon lengths");
    const auto next = Word(bytes);
    Check(
        next.empty() || next == "POINT_DATA" || next == "CELL_DATA",
        "Unsupported VTK geometry block");
}

}

/**
 * @brief Reads static polygon nodes, refusing transforms or external references.
 * @param bytes Source document.
 * @param format Indexed polygon syntax.
 * @param mesh Decoded geometry in original coordinate units.
 */
void LoadIndexed(Text bytes, SoupFormat format, Geometry& mesh) {
    if (format == SoupFormat::VTK) {
        Vtk(bytes, mesh);
        return;
    }
    const bool xml = format == SoupFormat::X3D;
    Check(
        bytes.find("Transform") == Text::npos && bytes.find("Inline") == Text::npos &&
            bytes.find(" USE ") == Text::npos && bytes.find("USE=") == Text::npos,
        "Unsupported instanced Web3D geometry");
    if (xml) {
        Check(bytes.find("</X3D>") != Text::npos, "Incomplete X3D document");
    } else {
        Check(
            bytes.starts_with("#VRML V2.0") || bytes.starts_with("#X3D"),
            "Expected classic Web3D header");
    }
    constexpr Text kNode = "IndexedFaceSet";
    while (true) {
        const auto start = bytes.find(kNode);
        if (start == Text::npos) {
            break;
        }
        bytes.remove_prefix(start + kNode.size());
        size_t end = 0;
        if (xml) {
            end = bytes.find("</IndexedFaceSet>");
            Check(end != Text::npos, "Incomplete X3D face set");
        } else {
            end = bytes.find('{');
            Check(end != Text::npos);
            size_t depth = 1;
            while (++end < bytes.size()) {
                if (bytes[end] == '{') {
                    ++depth;
                }
                if (bytes[end] == '}' && --depth == 0) {
                    break;
                }
            }
            Check(end < bytes.size(), "Incomplete VRML face set");
        }
        const auto node = bytes.substr(0, end);
        bytes.remove_prefix(end + (xml ? Text("</IndexedFaceSet>").size() : 1));
        const auto coordinates = node.find("Coordinate");
        Check(coordinates != Text::npos);
        auto       data = Array(node.substr(coordinates), "point", xml);
        const auto base = mesh.points_.size();
        while (true) {
            const auto first = Item(data);
            if (first.empty()) {
                break;
            }
            mesh.Add({Number<float>(first), Number<float>(Item(data)), Number<float>(Item(data))});
        }
        bool reverse = false;
        if (const auto at = node.find("ccw"); at != Text::npos) {
            auto field = node.substr(at + 3);
            field.remove_prefix(std::min(field.size(), field.find_first_not_of(" \t\r\n=\"'")));
            reverse =
                field.starts_with("FALSE") || field.starts_with("false") || field.starts_with('0');
        }
        auto ids   = Array(node, "coordIndex", xml);
        auto first = mesh.indices_.size();
        while (true) {
            const auto token = Item(ids);
            if (token.empty() || token == "-1") {
                const auto count = mesh.indices_.size() - first;
                if (token.empty() && !count) {
                    break;
                }
                Check(count >= 3);
                if (reverse) {
                    std::reverse(mesh.indices_.begin() + first, mesh.indices_.end());
                }
                mesh.sizes_.push_back(count);
                first = mesh.indices_.size();
                if (token.empty()) {
                    break;
                }
                continue;
            }
            const auto id = Number<uint32_t>(token);
            Check(
                base + id < mesh.points_.size() &&
                mesh.indices_.size() < mesh.limits_.max_elements_);
            mesh.indices_.push_back(base + id);
        }
    }
}

/**
 * @brief Preserves original polygon rings in a single static indexed mesh.
 * @param soup Source geometry.
 * @param format Web3D or VTK syntax.
 * @param bytes Output document.
 */
void SaveIndexed(const Soup& soup, SoupFormat format, std::string& bytes) {
    const bool xml = format == SoupFormat::X3D, vtk = format == SoupFormat::VTK;
    if (vtk) {
        bytes = "# vtk DataFile Version 3.0\nMesh\nASCII\nDATASET POLYDATA\nPOINTS " +
                Decimal(soup.VerticesCount()) + " float\n";
    } else if (xml) {
        bytes =
            R"(<?xml version="1.0" encoding="UTF-8"?><X3D profile="Interchange" version="3.3"><Scene><Shape><IndexedFaceSet convex="false" coordIndex=")";
    } else {
        bytes =
            "#VRML V2.0 utf8\nShape { geometry IndexedFaceSet { convex FALSE coord Coordinate { "
            "point [\n";
    }
    const auto points = [&] {
        for (const auto& v : soup.Vertices().View()) {
            bytes += Decimal(v.x) + " " + Decimal(v.y) + " " + Decimal(v.z) + "\n";
        }
    };
    if (!xml) {
        points();
    }
    if (vtk) {
        size_t total = soup.FacesCount();
        for (auto n : soup.FacesVerticesCount().View()) {
            total += n;
        }
        bytes += "POLYGONS " + Decimal(soup.FacesCount()) + " " + Decimal(total) + "\n";
    } else if (!xml) {
        bytes += "] } coordIndex [\n";
    }
    Faces(soup, [&](size_t start, uint32_t count) {
        if (vtk) {
            bytes += Decimal(count) + " ";
        }
        for (size_t j = 0; j < count; ++j) {
            bytes += Decimal(soup.FacesIndices()[start + j]) + " ";
        }
        bytes += vtk ? "\n" : "-1\n";
    });
    if (xml) {
        bytes += "\"><Coordinate point=\"";
        points();
        bytes += "\"/></IndexedFaceSet></Shape></Scene></X3D>";
    } else if (!vtk) {
        bytes += "] } }\n";
    }
}

}
