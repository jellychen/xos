/**
 * @file tagged-body.cc
 * @brief Writes version-one 3MF face tags from caller-supplied double precision tessellations.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "tagged-body.h"
#include "text.h"
#include "base/io/mesh/package.h"

#include <unordered_map>
#include <unordered_set>
#include <glm/gtx/hash.hpp>

namespace XOS::TS::Solid {

namespace {
using Detail::Text;

/**
 * @brief Validates UTF-8 and escapes names in a double-quoted XML attribute.
 * @param text Candidate document.
 * @param name Borrowed name.
 * @return False for invalid XML characters and overlong encodings.
 */
bool Name(Text& text, std::string_view name) {
    if (name.size() > 4096) {
        return false;
    }
    for (std::size_t i = 0; i < name.size();) {
        const auto start = i;
        const auto c     = static_cast<unsigned char>(name[i++]);
        if (c < 32) {
            return false;
        }
        if (c == '&') {
            text.Add("&amp;");
        } else if (c == '"') {
            text.Add("&quot;");
        } else if (c == '<') {
            text.Add("&lt;");
        } else if (c == '>') {
            text.Add("&gt;");
        } else if (c < 128) {
            text.Add(name.substr(start, 1));
        } else {
            if (c < 194 || c > 244 || i == name.size()) {
                return false;
            }
            const auto next = static_cast<unsigned char>(name[i]);
            if ((c == 224 && next < 160) || (c == 237 && next >= 160) || (c == 240 && next < 144) ||
                (c == 244 && next >= 144)) {
                return false;
            }
            const auto length = c < 224 ? 2u : c < 240 ? 3u : 4u;
            if (length > name.size() - start) {
                return false;
            }
            for (unsigned j = 1; j < length; ++j) {
                if ((static_cast<unsigned char>(name[i++]) & 192) != 128) {
                    return false;
                }
            }
            if (c == 239 && next == 191 && static_cast<unsigned char>(name[i - 1]) >= 190) {
                return false;
            }
            text.Add(name.substr(start, length));
        }
    }
    return text.Valid();
}

/**
 * @brief Validates a closed oriented triangle complex with one cyclic link at every vertex.
 * @param body Source mesh with explicit face mapping.
 * @return True only if all corners and tags participate in the indicated body.
 */
bool Closed(const TaggedBody& body) {
    const auto vertices = body.positions_.size(), triangles = body.triangles_.size();
    if (!body.face_count_ || vertices < 4 || triangles < 4 || triangles % 2 ||
        body.face_ids_.size() != triangles || triangles > Detail::kMaxBytes / 46 ||
        vertices > Detail::kMaxBytes / 29 || vertices > triangles) {
        return false;
    }
    {
        std::unordered_set<glm::dvec3> unique;
        unique.reserve(vertices);
        for (const auto& p : body.positions_) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
                !unique.insert(p).second) {
                return false;
            }
        }
    }
    const auto key = [](std::uint32_t center, std::uint32_t next) {
        return (std::uint64_t(center) << 32) | next;
    };
    std::unordered_map<std::uint64_t, std::uint32_t> links;
    std::vector<std::uint32_t>                       start(vertices), degree(vertices);
    links.reserve(3 * triangles);
    double     volume = 0., correction = 0.;
    const auto origin = body.positions_[0];
    for (std::size_t i = 0; i < triangles; ++i) {
        const auto& t = body.triangles_[i];
        if (t.x >= vertices || t.y >= vertices || t.z >= vertices ||
            body.face_ids_[i] >= body.face_count_) {
            return false;
        }
        const auto& p      = body.positions_[t.x];
        const auto  normal = glm::cross(body.positions_[t.y] - p, body.positions_[t.z] - p);
        if (normal == glm::dvec3(0.)) {
            return false;
        }
        const auto term = glm::dot(p - origin, normal) - correction;
        const auto sum  = volume + term;
        correction      = (sum - volume) - term;
        volume          = sum;
        for (int j = 0; j < 3; ++j) {
            const auto center = t[j], next = t[(j + 1) % 3];
            if (!links.emplace(key(center, next), t[(j + 2) % 3]).second) {
                return false;
            }
            start[center] = next;
            ++degree[center];
        }
    }
    if (!std::isfinite(volume) || volume <= 0.) {
        return false;
    }

    /*
     * Each link must be a permutation with a single cycle. A bow-tie vertex
     * can pass pairwise edge checks but will return to its start too early.
     */
    for (std::uint32_t i = 0; i < vertices; ++i) {
        if (degree[i] < 3) {
            return false;
        }
        auto next = start[i];
        for (std::uint32_t k = 0; k < degree[i]; ++k) {
            const auto edge = links.find(key(i, next));
            if (edge == links.end()) {
                return false;
            }
            next = edge->second;
            if ((next == start[i]) != (k + 1 == degree[i])) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Writes a body in its original vertex and triangle order.
 * @param text Model part being assembled.
 * @param id Positive object identifier.
 * @param body Validated body.
 * @return False for invalid text or output overflow.
 */
bool Object(Text& text, std::size_t id, const TaggedBody& body) {
    text.Add("<object id=\"");
    text.Index(id);
    text.Add("\" type=\"model\" name=\"");
    if (!Name(text, body.name_)) {
        return false;
    }
    text.Add("\" ft:faces=\"");
    text.Index(body.face_count_);
    text.Add("\"><mesh><vertices>");
    for (const auto& p : body.positions_) {
        text.Add("<vertex x=\"");
        text.Real(p.x);
        text.Add("\" y=\"");
        text.Real(p.y);
        text.Add("\" z=\"");
        text.Real(p.z);
        text.Add("\"/>");
        if (!text.Valid()) {
            return false;
        }
    }
    text.Add("</vertices><triangles>");
    for (std::size_t i = 0; i < body.triangles_.size(); ++i) {
        const auto& t = body.triangles_[i];
        text.Add("<triangle v1=\"");
        text.Index(t.x);
        text.Add("\" v2=\"");
        text.Index(t.y);
        text.Add("\" v3=\"");
        text.Index(t.z);
        text.Add("\" ft:face=\"");
        text.Index(body.face_ids_[i]);
        text.Add("\"/>");
        if (!text.Valid()) {
            return false;
        }
    }
    text.Add("</triangles></mesh></object>");
    return text.Valid();
}
}

/**
 * @brief Serializes optional face-tag extension attributes on standard 3MF objects.
 * @param bodies Immutable body sequence, one package object per body.
 * @param output Receives the complete archive on success.
 * @return True when every body was exported with all of its tags.
 */
bool SaveTagged3mf(std::span<const TaggedBody> bodies, std::string& output) {
    if (bodies.empty() || bodies.size() > Detail::kMaxRecords) {
        return false;
    }
    Text text;
    text.Add(
        R"(<?xml version="1.0" encoding="UTF-8"?><model unit="millimeter" xml:lang="en-US" )"
        R"(xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02" )"
        R"(xmlns:ft="https://github.com/bherbruck/solidcraft/formats/3mf-face-tags/2026/10"><resources>)");
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        if (!Closed(bodies[i]) || !Object(text, i + 1, bodies[i])) {
            return false;
        }
    }
    text.Add("</resources><build>");
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        text.Add("<item objectid=\"");
        text.Index(i + 1);
        text.Add("\"/>");
    }
    text.Add("</build></model>");
    std::string xml, package;
    if (!text.Finish(xml)) {
        return false;
    }
    XOS::TS::Detail::Model::Pack(xml, package);
    if (package.size() > Detail::kMaxBytes) {
        return false;
    }
    output.swap(package);
    return true;
}

/**
 * @brief Applies the same checks before publishing a tagged package to disk.
 * @param bodies Source body sequence.
 * @param path Destination filename.
 * @return True if the complete archive replaced the destination.
 */
bool SaveTagged3mfFile(std::span<const TaggedBody> bodies, const std::filesystem::path& path) {
    std::string bytes;
    return SaveTagged3mf(bodies, bytes) && Detail::Publish(bytes, path);
}

}
