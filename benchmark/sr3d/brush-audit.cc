/**
 * @file brush-audit.cc
 * @brief Replay every real Sr3D toolbar brush on the same grid as the Blender factory probe.
 */
#include "app/sr3d/model/sculpt.h"
#include "app/sr3d/model/sculpt-cache.h"
#include "app/sr3d/model/sculpt-catalog.h"
#include "app/sr3d/components/module/base/brush-profile.h"
#include "surface/mesh.h"
#include <cmath>
#include <utility>
#include <cstdio>
#include <stdexcept>
#include <string_view>

namespace {
using namespace XOS::Sr3d::Detail;
namespace S = XOS::TS::Surface;

/** @brief A centered, non-flat quad grid with a reproducible linear RGB gradient. */
std::shared_ptr<Cage> Grid(bool contrast) {
    auto grid = std::make_shared<Cage>();
    for (int j = -16; j <= 16; ++j) {
        for (int i = -16; i <= 16; ++i) {
            const double   x = i / 16., y = j / 16.;
            const uint32_t v = grid->points_.size();
            grid->points_.emplace_back(x, y, .09 * std::sin(7 * x) * std::sin(7 * y));
            if (i < 16 && j < 16) {
                grid->corners_.insert(grid->corners_.end(), {v, v + 1, v + 34, v + 33});
                grid->offsets_.push_back(grid->corners_.size());
            }
        }
    }
    auto mesh   = SculptSurface(*grid);
    auto paint  = mesh->AddVertexProperty<glm::vec3>("v:topo:color", glm::vec3(1));
    auto groups = mesh->AddFaceProperty<int>("f:sculpt:set", 1);
    for (auto v : mesh->Vertices()) {
        const auto& p = mesh->GetPosition(v);
        paint.Set(
            v, glm::vec3(.45 + .3 * p[0], .5 + .3 * p[1], contrast ? (p[0] < .125 ? .1 : .9) : .3));
    }
    if (!groups) {
        throw std::runtime_error("Cannot initialize face groups");
    }
    grid->channels_ = mesh;
    return grid;
}
}

/**
 * @brief Compare legacy spacing, identical sample counts or isolated contacts.
 * @param argc Argument count.
 * @param argv Optional --matched, --single, --inverse, --pressure or --defaults. --gesture requires
 * an actual edit for every tool.
 * @return Zero for a complete, valid replay.
 */
int main(int argc, char** argv) {
    const std::string_view mode    = argc > 1 ? argv[1] : "";
    const bool             gesture = mode == "--gesture";
    const bool             factory = mode == "--defaults" || gesture;
    const int count = (mode == "--single" || mode == "--pressure" || mode == "--inverse") ? 1 : 5;
    if (argc > 2 || (count == 5 && !mode.empty() && !factory && mode != "--matched")) {
        return 3;
    }
    const float    pressure = mode == "--pressure" ? .5f : 1.f;
    const auto     normal = Grid(false), contrast = Grid(true);
    constexpr auto profiles = DefaultBrushProfiles();
    for (size_t i = 0; i < kBrushes.size(); ++i) {
        const auto& defaults = profiles[i];
        const auto& preset   = XOS::TS::Sculpter::Presets()[size_t(kBrushes[i])];
        /*
         * Factory comparisons measure each engine preset independently of the shared UI slider.
         */
        const int factoryStrength = static_cast<int>(preset.strength_ * 100.0 + 0.5);
        if (preset.tool_ != kBrushes[i]) {
            return 1;
        }
        auto         grid       = (i == 22 || i == 23 || (i >= 40 && i <= 44)) ? contrast : normal;
        const bool   silhouette = gesture && kBrushes[i] == SculptTool::GRAB_SILHOUETTE;
        const bool   twist      = gesture && kBrushes[i] == SculptTool::TWIST;
        const double y          = preset.name_.find("Boundary") != std::string_view::npos ? -.875
                                  : silhouette                                            ? .1875
                                                                                          : 0.;
        // Displacement brushes need a displaced surface with the original rest positions.
        SculptCache  cache;
        SculptResult seed;
        if (gesture && (kBrushes[i] == SculptTool::ERASE_DISPLACEMENT ||
                        kBrushes[i] == SculptTool::SMEAR_DISPLACEMENT)) {
            seed = Sculpt(
                grid,
                {},
                SculptSettings{.brush_ = 6},
                [first = true]() mutable -> std::optional<SculptRay> {
                    if (!std::exchange(first, false)) {
                        return {};
                    }
                    return SculptRay{
                        {  0, 0,  3},
                        {  0, 0, -1},
                        {.33, 0,  0}
                    };
                },
                {},
                {},
                &cache);
            if (!seed) {
                return 4;
            }
        }
        const auto result = Sculpt(
            seed ? seed->cage_ : grid,
            seed,
            SculptSettings{
                .brush_    = int(i),
                .strength_ = factory ? factoryStrength : 50,
                .spacing_  = factory               ? double(defaults.spacing_)
                             : mode == "--matched" ? 12.5
                                                   : 25.,
                .invert_   = mode == "--inverse",
                .color_    = 0xff0000,
                .group_    = 2,
                .pressure_strength_ =
                    factory || mode == "--pressure" ? defaults.pressure_strength_ : true,
                .pressure_radius_ = factory && defaults.pressure_radius_},
            [n = 0, y, count, pressure, twist]() mutable -> std::optional<SculptRay> {
                if (n == count) {
                    return {};
                }
                if (twist) {
                    double angle = n++ * .21;
                    return SculptRay{
                        {.22 * std::cos(angle), .22 * std::sin(angle),  3},
                        {                    0,                     0, -1},
                        {                   .5,                     0,  0},
                        false,
                        pressure,
                        0,
                        angle
                    };
                }
                return SculptRay{
                    {n++ / 16., y,  3},
                    {        0, 0, -1},
                    {       .5, 0,  0},
                    false, pressure
                };
            },
            {},
            {},
            seed ? &cache : nullptr);
        const auto surface = result ? result->sculpt_ : grid->channels_;
        if (!surface || !surface->IsManifoldSurface()) {
            return 2;
        }
        const auto& mesh = *surface;
        if (gesture && (!result || result == seed)) {
            std::fprintf(
                stderr, "No edit for %zu %.*s\n", i, int(preset.name_.size()), preset.name_.data());
            return 5;
        }
        std::printf(
            "B,%zu,%.*s,%.*s,%.9g,%d,%d,%d,%zu,%zu\n",
            i,
            int(preset.name_.size()),
            preset.name_.data(),
            int(preset.family_.size()),
            preset.family_.data(),
            preset.strength_,
            factoryStrength,
            defaults.spacing_,
            int(bool(result)),
            size_t(mesh.VerticesCount()),
            size_t(mesh.FacesCount()));
        // A new version alone is insufficient. Check the channel the tool is meant to touch.
        const auto& source        = seed ? *seed->sculpt_ : *grid->channels_;
        auto        originalPaint = source.GetVertexProperty<glm::vec3>("v:topo:color");
        bool        changed       = source.VerticesCount() != mesh.VerticesCount() ||
                       source.FacesCount() != mesh.FacesCount();
        auto mask   = mesh.GetVertexProperty<float>("v:sculpt:mask");
        auto paint  = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
        auto groups = mesh.GetFaceProperty<int>("f:sculpt:set");
        for (auto v : mesh.Vertices()) {
            const auto& p = mesh.GetPosition(v);
            const auto  c = paint ? paint[v] : glm::vec3(1);
            if (gesture && !changed) {
                if (i == 37) {
                    changed = mask && mask[v] > 0.f;
                } else if (i == 22 || i == 23 || (i >= 39 && i <= 49)) {
                    changed = paint && originalPaint && c != originalPaint[v];
                } else if (i != 38) {
                    changed = p != source.GetPosition(v);
                }
            }
            if (!std::isfinite(p[0] + p[1] + p[2]) || !std::isfinite(c.r + c.g + c.b) ||
                (mask && !(mask[v] >= 0 && mask[v] <= 1))) {
                return 6;
            }
            std::printf(
                "%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n",
                p[0],
                p[1],
                p[2],
                c.r,
                c.g,
                c.b,
                mask ? mask[v] : 0.);
        }
        for (auto f : mesh.Faces()) {
            if (i == 38 && groups && groups[f] == 2) {
                changed = true;
            }
            std::printf("%d\n", groups ? groups[f] : 1);
        }
        if (gesture && !changed) {
            std::fprintf(stderr, "No channel delta for %zu\n", i);
            return 7;
        }
    }
}
