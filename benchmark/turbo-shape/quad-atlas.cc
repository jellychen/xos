/**
 * @file quad-atlas.cc
 * @brief Exports diagnostic organic-field checkpoints without publishing a model to the editor.
 */

#include <tris/quad-atlas.h>

#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>

namespace {
using namespace XOS::TS::Detail::Grid;

/**
 * @brief Loads a triangle fixture with positive, absolute, position-only OBJ indices.
 * @param file Input path.
 * @param mesh Destination for a prepared field.
 * @return False for unreadable files or malformed primitives.
 */
bool Load(const char* file, Field& mesh) {
    std::ifstream input(file);
    std::string   line;
    while (std::getline(input, line)) {
        std::istringstream stream(line);
        std::string        tag;
        stream >> tag;
        if (tag == "v") {
            Vec p;
            if (!(stream >> p.x >> p.y >> p.z)) {
                return false;
            }
            mesh.points_.push_back(p);
        } else if (tag == "f") {
            for (int i = 0; i < 3; ++i) {
                Index v;
                if (!(stream >> v) || !v || v > mesh.points_.size()) {
                    return false;
                }
                mesh.corners_.push_back(v - 1);
            }
            if (stream >> tag && !tag.starts_with('#')) {
                return false;
            }
        }
    }
    return input.eof() && !mesh.corners_.empty() && mesh.Prepare(1, false, false, false);
}

/**
 * @brief Times a complete uncached diagnostic solve with file operations outside the interval.
 * @param mesh Prepared closed source field.
 * @param triangles Total sampling triangle count.
 * @return True after all components have been extracted.
 */
bool Measure(const Field& mesh, size_t triangles) {
    std::vector<Vec>                points;
    std::vector<std::vector<Index>> faces;
    size_t                          pointCount = 0, faceCount = 0;
    const auto                      start = std::chrono::steady_clock::now();
    const bool                      done  = Atlas::Solve(mesh, triangles, [&](const Atlas& atlas) {
        if (!atlas.Extract(points, faces)) {
            return false;
        }
        pointCount += points.size();
        faceCount += faces.size();
        return true;
    });
    const double                    ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (done) {
        std::cout << "total_ms " << ms << " " << pointCount << " " << faceCount << "\n";
    }
    return done;
}

/**
 * @brief Emits double precision vertex records in their actual internal order.
 * @param stream Target OBJ stream.
 * @param points Positions of the current component.
 */
void Vertices(std::ostream& stream, const std::vector<Vec>& points) {
    stream << std::setprecision(17);
    for (auto p : points) {
        stream << "v " << p.x << " " << p.y << " " << p.z << "\n";
    }
}
}

/**
 * @brief Produces raw reference checkpoints from a closed triangular OBJ.
 * @param argc Number of arguments including the executable.
 * @param argv Input file, density in triangle pairs, and output directory or --time.
 * @return Zero for a full export. A diagnostic export does not certify a valid solid.
 */
int main(int argc, char** argv) {
    if (argc != 4) {
        return 1;
    }
    size_t                 request = 0;
    const std::string_view arg(argv[2]);
    const auto [end, error] = std::from_chars(arg.data(), arg.data() + arg.size(), request);
    if (error != std::errc{} || end != arg.data() + arg.size() || !request ||
        request > UINT32_MAX / 6) {
        return 1;
    }
    Field mesh;
    if (!Load(argv[1], mesh)) {
        return 2;
    }
    if (std::string_view(argv[3]) == "--time") {
        return Measure(mesh, 2 * request) ? 0 : 3;
    }
    const std::filesystem::path root(argv[3]);
    std::filesystem::create_directories(root);
    std::ofstream iso(root / "iso.obj"), uv(root / "uv.txt"), layout(root / "layout.obj");
    uv << std::setprecision(17);
    size_t offset = 0, base = 0;
    bool   done = Atlas::Solve(mesh, 2 * request, [&](const Atlas& atlas) {
        Vertices(iso, atlas.mesh_.points_);
        const auto& ids = atlas.mesh_.corners_;
        for (size_t i = 0; i < ids.size(); i += 3) {
            iso << "f " << offset + 1 + ids[i] << " " << offset + 1 + ids[i + 1] << " "
                << offset + 1 + ids[i + 2] << "\n";
        }
        offset += atlas.mesh_.points_.size();
        for (const auto& p : atlas.uv_) {
            uv << p.x << " " << p.y << "\n";
        }
        std::vector<Vec>                points;
        std::vector<std::vector<Index>> faces;
        if (!atlas.Extract(points, faces)) {
            return false;
        }
        Vertices(layout, points);
        for (const auto& row : faces) {
            layout << "f";
            for (auto v : row) {
                layout << " " << base + v + 1;
            }
            layout << "\n";
        }
        base += points.size();
        std::cout << atlas.mesh_.normals_.size() << " " << atlas.defects_ << " "
                  << atlas.cones_.size() << " " << faces.size() << "\n";
        return true;
    });
    iso.close();
    uv.close();
    layout.close();
    return done && iso && uv && layout ? 0 : 3;
}
