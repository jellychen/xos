/**
 * @file text.cc
 * @brief Wavefront corner references and polygon-preserving OFF interchange.
 */

#include "codec.h"

namespace XOS::TS::Detail::Model {

namespace {

/**
 * @brief Reads a nonempty record, leaving comments and line endings out of the grammar.
 * @param bytes Remaining text.
 * @return Current record, empty at end.
 */
Text Line(Text& bytes) {
    while (!bytes.empty()) {
        auto line = Take(bytes, '\n');
        line      = line.substr(0, line.find('#'));
        if (line.find_first_not_of(" \t\r") != Text::npos) {
            return line;
        }
    }
    return {};
}

/**
 * @brief Resolves one-based and backward-relative OBJ references at their point of use.
 * @param token Index field.
 * @param count Available elements in this channel.
 * @return Validated zero-based reference.
 */
uint32_t Reference(Text token, size_t count) {
    const auto n     = Number<int64_t>(token);
    const auto index = n > 0 ? n - 1 : n + int64_t(count);
    Check(index >= 0 && uint64_t(index) < count, "Invalid OBJ reference");
    return static_cast<uint32_t>(index);
}

/**
 * @brief Decodes the declared OFF records without preallocating untrusted counts.
 * @param bytes Source text.
 * @param mesh Output polygons.
 */
void Off(Text bytes, Geometry& mesh) {
    auto header = Line(bytes);
    Check(Word(header) == "OFF", "Expected OFF header");
    if (header.find_first_not_of(" \t\r") == Text::npos) {
        header = Line(bytes);
    }
    const auto vertices = Number<uint32_t>(Word(header)), faces = Number<uint32_t>(Word(header));
    Check(vertices <= mesh.limits_.max_elements_ && faces <= mesh.limits_.max_elements_ / 3);
    for (size_t i = 0; i < vertices; ++i) {
        auto line = Line(bytes);
        mesh.Add(Vector(line));
    }
    for (size_t i = 0; i < faces; ++i) {
        auto       line = Line(bytes);
        const auto n    = Number<uint32_t>(Word(line));
        Check(n >= 3 && mesh.indices_.size() + n <= mesh.limits_.max_elements_);
        mesh.sizes_.push_back(n);
        for (size_t k = 0; k < n; ++k) {
            mesh.indices_.push_back(Number<uint32_t>(Word(line)));
        }
    }
}

/**
 * @brief Formats a position or normal with enough digits to recover all float bits.
 * @param p Three finite components.
 * @return One space-separated triple.
 */
std::string Triple(const glm::vec3& p) {
    return Decimal(p.x) + " " + Decimal(p.y) + " " + Decimal(p.z);
}

}

/**
 * @brief Reads polygons, UV seams, normals, vertex RGB and independent line elements.
 * @param bytes Complete text file.
 * @param format OFF or OBJ.
 * @param mesh Private model.
 */
void LoadText(Text bytes, SoupFormat format, Geometry& mesh) {
    if (format == SoupFormat::OFF) {
        Off(bytes, mesh);
        return;
    }
    std::vector<glm::vec2> uv;
    std::vector<glm::vec3> normals;
    bool                   hasNormals = false, hasUv = false, splitNormals = false;
    const auto             limit = mesh.limits_.max_elements_;
    while (!bytes.empty()) {
        auto       line = Line(bytes);
        const auto kind = Word(line);
        if (kind == "v") {
            mesh.Add(Vector(line));
            const auto extra = Word(line);
            if (!extra.empty() && line.find_first_not_of(" \t\r") != Text::npos) {
                mesh.colors_.push_back(
                    {Number<float>(extra), Number<float>(Word(line)), Number<float>(Word(line))});
            }
        } else if (kind == "vt") {
            Check(uv.size() < limit);
            uv.push_back({Number<float>(Word(line)), Number<float>(Word(line))});
        } else if (kind == "vn") {
            Check(normals.size() < limit);
            normals.push_back(Vector(line));
        } else if (kind == "l" || kind == "f") {
            const auto start    = mesh.indices_.size();
            uint32_t   previous = UINT32_MAX;
            size_t     count    = 0;
            while (true) {
                auto corner = Word(line);
                if (corner.empty()) {
                    break;
                }
                const auto v = Reference(Take(corner, '/'), mesh.points_.size());
                ++count;
                if (kind == "l") {
                    if (previous != UINT32_MAX) {
                        Check(mesh.lines_.size() + 2 <= limit);
                        mesh.lines_.insert(mesh.lines_.end(), {previous, v});
                    }
                    previous = v;
                    continue;
                }
                const auto t = Take(corner, '/');
                Check(mesh.indices_.size() < limit);
                if (!t.empty()) {
                    if (!hasUv) {
                        mesh.uv_.resize(mesh.indices_.size());
                        hasUv = true;
                    }
                    mesh.uv_.push_back(uv[Reference(t, uv.size())]);
                } else if (hasUv) {
                    mesh.uv_.emplace_back(0);
                }
                if (!corner.empty()) {
                    const auto normal = normals[Reference(corner, normals.size())];
                    mesh.normals_.resize(mesh.points_.size(), glm::vec3(0));
                    auto& current = mesh.normals_[v];
                    splitNormals |= current != glm::vec3(0) && current != normal;
                    current    = normal;
                    hasNormals = true;
                }
                mesh.indices_.push_back(v);
            }
            Check(count >= (kind == "f" ? 3u : 2u), "Incomplete OBJ element");
            if (kind == "f") {
                mesh.sizes_.push_back(mesh.indices_.size() - start);
            }
        } else {
            Check(
                kind.empty() || kind == "o" || kind == "g" || kind == "s" || kind == "usemtl" ||
                    kind == "mtllib" || kind == "p",
                "Unsupported OBJ record");
        }
    }
    /*
     * Split normals do not fit a per-vertex channel without changing topology.
     * Retain shared positions and let the renderer recompute normals in that case.
     */
    if (splitNormals) {
        mesh.normals_.clear();
    } else if (hasNormals) {
        mesh.normals_.resize(mesh.points_.size(), glm::vec3(0));
    }
}

/**
 * @brief Retains polygon degree, UV corner ownership and loose OBJ edges.
 * @param soup Input mesh.
 * @param format Destination text syntax.
 * @param triangles Unused for polygons.
 * @param bytes Destination string.
 */
void SaveText(const Soup& soup, SoupFormat format, Triangles triangles, std::string& bytes) {
    static_cast<void>(triangles);
    const bool obj = format == SoupFormat::OBJ;
    if (!obj) {
        bytes = "OFF\n" + Decimal(soup.VerticesCount()) + " " + Decimal(soup.FacesCount()) + " 0\n";
    }
    for (size_t i = 0; i < soup.VerticesCount(); ++i) {
        bytes += (obj ? "v " : "") + Triple(soup.Vertices()[i]);
        if (obj && !soup.VerticesColor().Empty()) {
            bytes += " " + Triple(soup.VerticesColor()[i]);
        }
        bytes += '\n';
    }
    const bool normals = obj && soup.HasVerticesNormal();
    const bool corners = obj && soup.HasFacesVerticesUV();
    const bool texture = corners || (obj && soup.HasVerticesUV());
    if (normals) {
        for (auto p : soup.VerticesNormal().View()) {
            bytes += "vn " + Triple(p) + "\n";
        }
    }
    if (texture) {
        for (auto p : (corners ? soup.FacesVerticesUv() : soup.VerticesUv()).View()) {
            bytes += "vt " + Decimal(p.x) + " " + Decimal(p.y) + "\n";
        }
    }
    const auto lines = soup.LooseEdgesIndices().View();
    for (size_t i = 0; i < lines.size(); i += 2) {
        bytes += "l " + Decimal(lines[i] + 1) + " " + Decimal(lines[i + 1] + 1) + "\n";
    }
    Faces(soup, [&](size_t start, uint32_t count) {
        bytes += obj ? "f" : Decimal(count);
        for (size_t j = start; j < start + count; ++j) {
            const auto id = soup.FacesIndices()[j];
            bytes += " " + Decimal(id + unsigned(obj));
            if (texture || normals) {
                bytes += '/';
                if (texture) {
                    bytes += Decimal((corners ? j : id) + 1);
                }
                if (normals) {
                    bytes += "/" + Decimal(id + 1);
                }
            }
        }
        bytes += '\n';
    });
}

}
