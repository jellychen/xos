/**
 * @file stl.cc
 * @brief Binary and text STL with exact shared-position recovery.
 */

#include "codec.h"

#include <unordered_map>
#include <glm/gtx/hash.hpp>

namespace XOS::TS::Detail::Model {

/**
 * @brief Matches binary length even when an arbitrary STL header starts with solid.
 * @param bytes Source records.
 * @param format Explicit ASCII or automatic STL flavor.
 * @param mesh Destination.
 */
void LoadStl(Text bytes, SoupFormat format, Geometry& mesh) {
    std::unordered_map<glm::vec3, uint32_t> ids;
    const auto                              index = [&](const glm::vec3& point) {
        const auto [it, added] = ids.try_emplace(point, mesh.points_.size());
        if (added) {
            mesh.Add(point);
        }
        return it->second;
    };
    const auto count = bytes.size() >= 84 ? Read<uint32_t>(bytes, 80) : 0;
    if (format != SoupFormat::STL_ASCII && bytes.size() == 84ull + 50ull * count) {
        Check(count <= mesh.limits_.max_elements_ / 3);
        mesh.indices_.reserve(3ull * count);
        mesh.sizes_.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const auto point = [&](size_t j) {
                const size_t p = 96 + 50 * i + 12 * j;
                return index(
                    {Read<float>(bytes, p), Read<float>(bytes, p + 4), Read<float>(bytes, p + 8)});
            };
            const auto a = point(0), b = point(1), c = point(2);
            mesh.Triangle(a, b, c);
        }
        return;
    }

    /*
     * Require complete facet and solid terminators. Partial downloads must
     * never be returned as a smaller mesh that appears to have loaded.
     */
    while (true) {
        const auto keyword = Word(bytes);
        if (keyword.empty()) {
            break;
        }
        Check(keyword == "solid", "Expected STL solid header");
        Take(bytes, '\n');
        while (true) {
            const auto keyword = Word(bytes);
            if (keyword == "endsolid") {
                Take(bytes, '\n');
                break;
            }
            Check(keyword == "facet" && Word(bytes) == "normal", "Expected STL facet");
            Vector(bytes);
            Check(Word(bytes) == "outer" && Word(bytes) == "loop");
            uint32_t corners[3];
            for (auto& v : corners) {
                Check(Word(bytes) == "vertex");
                v = index(Vector(bytes));
            }
            Check(Word(bytes) == "endloop" && Word(bytes) == "endfacet", "Truncated STL triangle");
            mesh.Triangle(corners[0], corners[1], corners[2]);
        }
    }
}

/**
 * @brief Recomputes facet normals in double precision from the final triangle winding.
 * @param soup Original coordinates.
 * @param format STL binary or ASCII.
 * @param triangles Validated triangle indices.
 * @param bytes Destination.
 */
void SaveStl(const Soup& soup, SoupFormat format, Triangles triangles, std::string& bytes) {
    const bool binary = format == SoupFormat::STL;
    if (binary) {
        bytes.reserve(84 + 50 * (triangles.size() / 3));
        bytes.resize(80, '\0');
        Put<uint32_t>(bytes, triangles.size() / 3);
    } else {
        bytes = "solid model\n";
    }
    const auto triple = [&](const glm::vec3& p) {
        if (binary) {
            Put(bytes, p.x);
            Put(bytes, p.y);
            Put(bytes, p.z);
        } else {
            bytes += Decimal(p.x) + " " + Decimal(p.y) + " " + Decimal(p.z) + "\n";
        }
    };
    for (size_t i = 0; i < triangles.size(); i += 3) {
        const glm::dvec3 a = soup.GetPosition(triangles[i]), b = soup.GetPosition(triangles[i + 1]),
                         c = soup.GetPosition(triangles[i + 2]);
        const auto normal  = glm::normalize(glm::cross(b - a, c - a));
        if (!binary) {
            bytes += "facet normal ";
        }
        triple(normal);
        if (!binary) {
            bytes += "outer loop\n";
        }
        for (size_t j = 0; j < 3; ++j) {
            if (!binary) {
                bytes += "vertex ";
            }
            triple(soup.GetPosition(triangles[i + j]));
        }
        if (binary) {
            Put<uint16_t>(bytes, 0);
        } else {
            bytes += "endloop\nendfacet\n";
        }
    }
    if (!binary) {
        bytes += "endsolid model\n";
    }
}

}
