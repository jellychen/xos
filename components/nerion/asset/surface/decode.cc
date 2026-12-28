/** @file decode.cc
 * @brief Parse exact exchange data and untrimmed Wavefront tensor patches.
 */
#include "surface-loader.h"
#include "solid/io/geometry.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <locale>
#include <sstream>

namespace XOS::Nerion {
namespace CAD = TS::Solid;

namespace {
bool PatchStatement(std::string_view line) {
    const auto start = line.find_first_not_of(" \t\r");
    if (start == line.npos) {
        return false;
    }
    line.remove_prefix(start);
    return line.starts_with("surf ") || line.starts_with("surf\t");
}

bool Wavefront(std::string_view text) {
    while (!text.empty()) {
        auto end = text.find('\n');
        if (PatchStatement(text.substr(0, end))) {
            return true;
        }
        if (end == text.npos) {
            break;
        }
        text.remove_prefix(end + 1);
    }
    return false;
}

bool Patches(std::string_view text, CAD::Geometry& out) {
    std::vector<glm::dvec4>            positions, net;
    std::array<std::vector<double>, 2> knots;
    std::array<unsigned, 2>            degree{};
    std::array<double, 4>              limits{};
    bool        rational = false, bezier = false, supported = false, inside = false;
    std::string logical;
    size_t      total = 0;
    while (!text.empty()) {
        auto end  = text.find('\n');
        auto line = text.substr(0, end);
        text.remove_prefix(end == text.npos ? text.size() : end + 1);
        line = line.substr(0, line.find('#'));
        line = line.substr(0, line.find_last_not_of(" \t\r") + 1);
        if (line.empty()) {
            continue;
        }
        if (line.ends_with('\\')) {
            logical.append(line.substr(0, line.size() - 1));
            logical += ' ';
            continue;
        }
        logical.append(line);
        std::istringstream row(std::move(logical));
        logical.clear();
        row.imbue(std::locale::classic());
        std::string key;
        if (!(row >> key)) {
            continue;
        }
        if (key == "v" && !inside) {
            glm::dvec4 p(1.);
            if (!(row >> p.x >> p.y >> p.z)) {
                return false;
            }
            if (!(row >> std::ws).eof() && !(row >> p.w)) {
                return false;
            }
            if (positions.size() >= 2000000 || !std::isfinite(glm::length(p))) {
                return false;
            }
            positions.push_back(p);
        } else if (key == "cstype" && !inside) {
            std::string type;
            row >> type;
            rational = type == "rat";
            if (rational) {
                row >> type;
            }
            bezier    = type == "bezier";
            supported = bezier || type == "bspline";
        } else if (key == "deg" && !inside) {
            if (!(row >> degree[0] >> degree[1]) || !degree[0] || !degree[1] || degree[0] > 16 ||
                degree[1] > 16) {
                return false;
            }
        } else if (key == "surf" && supported && !inside) {
            for (auto& v : limits) {
                if (!(row >> v)) {
                    return false;
                }
            }
            std::string ref;
            net.clear();
            knots = {};
            while (row >> ref) {
                const auto token = std::string_view(ref).substr(0, ref.find('/'));
                int        index = 0;
                auto [next, ec] = std::from_chars(token.data(), token.data() + token.size(), index);
                if (ec != std::errc{} || next != token.data() + token.size() || !index) {
                    return false;
                }
                if (index < 0) {
                    index += int(positions.size()) + 1;
                }
                if (index < 1 || size_t(index) > positions.size() || ++total > 2000000) {
                    return false;
                }
                auto p = positions[index - 1];
                if (!rational) {
                    p.w = 1.;
                }
                if (!(p.w > 0)) {
                    return false;
                }
                net.emplace_back(glm::dvec3(p) * p.w, p.w);
            }
            inside = true;
        } else if (key == "parm" && inside) {
            std::string axis;
            if (!(row >> axis) || (axis != "u" && axis != "v")) {
                return false;
            }
            auto& values = knots[axis == "v"];
            while (!(row >> std::ws).eof()) {
                double v;
                if (!(row >> v) || !std::isfinite(v) || values.size() >= CAD::Basis::MaxKnots()) {
                    return false;
                }
                values.push_back(v);
            }
        } else if (key == "end" && inside) {
            for (int i = 0; i < 2; ++i) {
                if (bezier && knots[i].size() == 2) {
                    const auto range = knots[i];
                    knots[i].assign(degree[i] + 1, range[0]);
                    knots[i].insert(knots[i].end(), degree[i] + 1, range[1]);
                }
            }
            auto u = CAD::Basis::Create(degree[0], knots[0]),
                 v = CAD::Basis::Create(degree[1], knots[1]);
            if (!u || !v || u->Range() != glm::dvec2(limits[0], limits[1]) ||
                v->Range() != glm::dvec2(limits[2], limits[3]) ||
                u->Count() * v->Count() != net.size()) {
                return false;
            }
            auto patch = CAD::Surface::Nurbs(*u, *v, net);
            if (!patch) {
                return false;
            }
            out.surfaces_.push_back(std::move(patch));
            inside = false;
        } else if (
            key != "vt" && key != "vn" && key != "o" && key != "g" && key != "s" &&
            key != "usemtl" && key != "mtllib" && key != "res" && key != "step") {
            // Do not silently drop polygonal, trimmed or otherwise unsupported geometry.
            return false;
        }
    }
    return !inside && logical.empty() && !out.surfaces_.empty();
}
}

bool SurfaceLoader::HasPatches(const std::filesystem::path& path) {
    std::error_code error;
    if (std::filesystem::file_size(path, error) > (64u << 20) || error) {
        return false;
    }
    std::ifstream file(path, std::ios::binary);
    std::string   line;
    while (std::getline(file, line)) {
        if (PatchStatement(line)) {
            return true;
        }
    }
    return false;
}

std::shared_ptr<const CAD::Geometry> SurfaceLoader::Decode(std::string_view bytes) {
    if (bytes.empty() || bytes.size() > (64u << 20)) {
        return {};
    }
    if (bytes.starts_with("\xef\xbb\xbf")) {
        bytes.remove_prefix(3);
    }
    auto result = std::make_shared<CAD::Geometry>();
    if (bytes.find("surf") != bytes.npos && Wavefront(bytes)) {
        if (!Patches(bytes, *result)) {
            return {};
        }
        result->status_ = CAD::ReadStatus::SUCCESS;
        result->format_ = CAD::GeometryFormat::OBJ;
    } else {
        *result = CAD::LoadGeometry(bytes);
    }
    if (!*result || (result->bodies_.empty() && result->surfaces_.empty() &&
                     result->circular_sheets_.empty() && result->curves_.empty())) {
        return {};
    }
    return result;
}
}
