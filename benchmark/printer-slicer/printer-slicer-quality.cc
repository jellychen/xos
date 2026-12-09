/**
 * @file
 * @brief Checks analytic geometry, transformations, and extrusion envelopes across a model corpus.
 */

#include "fixtures.h"
#include "components/printer-slicer/preview-mesh.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Tests {

namespace {

/**
 * @brief Allows for round-off and the tolerance used to join wall offset pieces, in millimeters.
 */
constexpr double kClearanceTolerance = 3e-6;

/**
 * @brief Fails the running case when an invariant does not hold.
 * @param valid Condition being checked.
 * @param detail Human-readable description of the invariant.
 */
void Require(bool valid, std::string_view detail) {
    if (!valid) {
        throw std::runtime_error(std::string(detail));
    }
}

/**
 * @brief Moves completed layers out of the slice result.
 * @param model Mesh to slice.
 * @param pipeline Options and phase handlers.
 * @return The successful layers.
 * @throws std::runtime_error If the engine reports an error.
 */
std::vector<Layer> SliceModel(const Fixture& model, const Pipeline& pipeline) {
    auto result = Slice(model.View(), pipeline);
    if (const auto* error = std::get_if<SliceError>(&result)) {
        throw std::runtime_error(
            std::string(error->message_) + " at " + std::to_string(error->index_));
    }
    return std::get<std::vector<Layer>>(std::move(result));
}

/**
 * @brief Calculates a 2D cross product using a local reference frame at the caller.
 * @param a First vector.
 * @param b Second vector.
 * @return Signed parallelogram area.
 */
double Cross(glm::dvec2 a, glm::dvec2 b) noexcept {
    return a.x * b.y - a.y * b.x;
}

/**
 * @brief Calculates the oriented area of a section ring.
 * @param ring Closed boundary with implicit closing edge.
 * @return Signed square millimeters.
 */
double SignedArea(const Contour& ring) {
    const auto& points    = ring.points_;
    const auto  reference = points.front();
    double      area      = 0.0;
    for (std::size_t i = 1; i + 1 < points.size(); ++i) {
        area += Cross(points[i] - reference, points[i + 1] - reference);
    }
    return area * 0.5;
}

/**
 * @brief Measures whether a sampled nozzle center and bead radius fit inside a model section.
 * @param point Point on an extrusion centerline in model coordinates.
 * @param rings Model boundaries.
 * @param radius Half the path's width in millimeters.
 * @return True when the bead is inside the section to the geometric tolerance.
 */
bool BeadFits(glm::dvec2 point, const std::vector<Contour>& rings, double radius) {
    bool         inside   = false;
    const double distance = std::max(0.0, radius - kClearanceTolerance);
    for (const auto& ring : rings) {
        const auto& points = ring.points_;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto a = points[i] - point;
            const auto b = points[(i + 1) % points.size()] - point;
            if ((a.y > 0.0) != (b.y > 0.0)) {
                const double crossing = a.x + (b.x - a.x) * (-a.y / (b.y - a.y));
                inside ^= crossing > 0.0;
            }
            const auto edge    = b - a;
            const auto t       = std::clamp(-glm::dot(a, edge) / glm::dot(edge, edge), 0.0, 1.0);
            const auto nearest = a + edge * t;
            if (glm::dot(nearest, nearest) < distance * distance) {
                return false;
            }
        }
    }
    return inside;
}

/**
 * @brief Verifies a complete prismatic slice against analytic section area and volume.
 * @param layers Ordered output layers.
 * @param ringCount Expected number of section rings.
 * @param sectionArea Expected solid XY area in square millimeters.
 * @param height Model height in millimeters.
 * @param checkedSegments Running count of extrusion segments verified.
 */
void CheckPrism(
    const std::vector<Layer>& layers,
    std::size_t               ringCount,
    double                    sectionArea,
    double                    height,
    std::size_t&              checkedSegments) {
    Require(
        !layers.empty() && std::abs(layers.back().top_z_ - height) < 1e-8,
        "incorrect model height");
    double previous = 0.0;
    double volume   = 0.0;
    for (const auto& layer : layers) {
        Require(
            layer.bottom_z_ == previous && layer.sample_z_ > previous &&
                layer.sample_z_ < layer.top_z_,
            "noncontiguous or zero-thickness layer");
        previous = layer.top_z_;
        Require(layer.contours_.size() == ringCount, "unexpected closed-ring count");
        Require(
            !layer.paths_.empty() && !layer.has_unresolved_walls_, "missing or unresolved wall");
        double area = 0.0;
        for (const auto& ring : layer.contours_) {
            Require(ring.points_.size() >= 3, "degenerate contour");
            const double signedArea = SignedArea(ring);
            Require(
                (signedArea < 0.0) == ring.hole_, "ring orientation disagrees with containment");
            area += signedArea;
        }
        Require(
            std::abs(area - sectionArea) < 1e-7 * std::max(1.0, sectionArea),
            "section area deviates from analytic geometry");
        volume += area * (layer.top_z_ - layer.bottom_z_);

        for (const auto& path : layer.paths_) {
            Require(path.SegmentCount() > 0, "empty extrusion path");
            for (std::size_t i = 0; i < path.SegmentCount(); ++i) {
                ++checkedSegments;
                const auto   a     = path.points_[i];
                const auto   b     = path.points_[(i + 1) % path.points_.size()];
                const double width = path.SegmentWidth(i);
                Require(glm::length(b - a) > 1e-8, "zero or unstable extrusion segment");
                Require(width >= layer.top_z_ - layer.bottom_z_ - 1e-10, "line below layer height");
                // Samples at the ends and in the interior detect both protrusions and crossed
                // holes.
                for (const double t : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                    Require(
                        BeadFits(a + (b - a) * t, layer.contours_, width * 0.5),
                        "extrusion envelope crossed the model boundary");
                }
            }
        }
    }
    Require(
        std::abs(volume - sectionArea * height) < 1e-7 * std::max(1.0, sectionArea * height),
        "deposition intervals do not reproduce the analytic volume");

    PreviewOptions previewOptions;
    previewOptions.layer_count_ = 1;
    const auto preview          = std::get<PreviewMesh>(BuildPreviewMesh(layers, previewOptions));
    double     capArea          = 0.0;
    for (std::size_t i = 0; i < preview.indices_.size(); i += 3) {
        const auto a = preview.indices_[i];
        if (preview.normals_.at(a).z > 0.0f) {
            const auto first  = preview.positions_.at(a);
            const auto second = preview.positions_.at(preview.indices_[i + 1]);
            const auto third  = preview.positions_.at(preview.indices_[i + 2]);
            capArea += glm::cross(second - first, third - first).z * 0.5;
        }
    }
    Require(
        std::abs(capArea - sectionArea) < 1e-7 * std::max(1.0, sectionArea),
        "rendered section cap deviates from analytic geometry");
}

/**
 * @brief Rotates and translates a fixture and changes its face order and winding.
 * @param model Mesh to transform in place.
 * @param angle Counterclockwise angle in radians.
 * @param shift Translation vector in millimeters.
 * @param variant Determines a repeatable permutation and winding pattern.
 */
void Transform(Fixture& model, double angle, glm::dvec3 shift, std::size_t variant) {
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    for (auto& point : model.vertices_) {
        point = glm::dvec3{point.x * c - point.y * s, point.x * s + point.y * c, point.z} + shift;
    }
    const auto pivot = variant % model.triangles_.size();
    std::rotate(model.triangles_.begin(), model.triangles_.begin() + pivot, model.triangles_.end());
    for (std::size_t i = 0; i < model.triangles_.size(); ++i) {
        if ((i + variant) % 3 == 0) {
            std::swap(model.triangles_[i][1], model.triangles_[i][2]);
        }
    }
}

/**
 * @brief Runs families of boxes, hollow cylinders, and disconnected islands.
 * @return Number of extrusion segments inspected across all cases.
 */
std::size_t CheckCorpus() {
    Pipeline pipeline;
    pipeline.options_.workers_ = 1;
    std::size_t segments       = 0;
    for (std::size_t i = 0; i < 24; ++i) {
        const double width                    = 9.0 + 0.5 * static_cast<double>(i % 4);
        const double depth                    = 7.0 + 0.6 * static_cast<double>(i % 5);
        const double height                   = 1.61 + 0.13 * static_cast<double>(i % 6);
        pipeline.options_.first_layer_height_ = i % 2 == 0 ? 0.0 : 0.23;
        auto mesh                             = Box(width, depth, height);
        Transform(mesh, 0.17 * i, {100.0 * i, -50.0 * i, 1.125 * i}, i);
        try {
            CheckPrism(SliceModel(mesh, pipeline), 1, width * depth, height, segments);
        } catch (const std::exception& e) {
            throw std::runtime_error("box corpus " + std::to_string(i) + ": " + e.what());
        }
    }

    for (std::uint32_t i = 0; i < 18; ++i) {
        const std::uint32_t sides  = 24 + 4 * (i % 6);
        const std::uint32_t bands  = 1 + i % 5;
        const double        height = 1.8 + 0.13 * (i % 3);
        const double        area =
            0.5 * sides * std::sin(2.0 * std::numbers::pi / sides) * (12 * 12 - 5 * 5);
        pipeline.options_.first_layer_height_ = 0.0;
        auto mesh                             = Tube(sides, bands, height);
        Transform(mesh, 0.29 * i, {-1.5 * i, 10.0 * i, 0.25 * i}, i);
        try {
            CheckPrism(SliceModel(mesh, pipeline), 2, area, height, segments);
        } catch (const std::exception& e) {
            throw std::runtime_error("tube corpus " + std::to_string(i) + ": " + e.what());
        }
    }

    for (std::size_t i = 0; i < 6; ++i) {
        const double height = 1.63 + 0.17 * i;
        auto         first  = Box(12.0, 8.0, height);
        auto         second = Box(4.0, 6.0, height);
        Transform(second, 0.37 * i, {25.0, 3.0, 0.0}, i);
        Join(first, second);
        try {
            CheckPrism(SliceModel(first, pipeline), 2, 12 * 8 + 4 * 6, height, segments);
        } catch (const std::exception& e) {
            throw std::runtime_error("island corpus " + std::to_string(i) + ": " + e.what());
        }
    }
    return segments;
}

/**
 * @brief Verifies selected-layer geometry, oriented caps, preserved holes, and cancellation.
 */
void CheckPreview() {
    constexpr std::uint32_t kSides = 48;
    const auto              model  = Tube(kSides, 3, 1.2);
    Pipeline                pipeline;
    pipeline.options_.generate_toolpaths_ = false;
    const auto     layers                 = SliceModel(model, pipeline);
    PreviewOptions options;
    options.first_layer_ = 1;
    options.layer_count_ = 2;
    const auto mesh      = std::get<PreviewMesh>(BuildPreviewMesh(layers, options));
    Require(
        mesh.layers_.size() == 2 && mesh.positions_.size() == mesh.normals_.size(),
        "preview lost selected ranges or normals");

    const double intendedArea =
        0.5 * kSides * std::sin(2.0 * std::numbers::pi / kSides) * (12 * 12 - 5 * 5);
    const double holeRadius = 5.0 * std::cos(std::numbers::pi / kSides);
    std::size_t  next       = 0;
    for (std::size_t i = 0; i < mesh.layers_.size(); ++i) {
        const auto& range = mesh.layers_[i];
        const auto& layer = layers[i + options.first_layer_];
        Require(
            range.layer_index_ == i + options.first_layer_ && range.first_index_ == next &&
                range.index_count_ > 0 && range.index_count_ % 3 == 0,
            "invalid preview draw range");
        next += range.index_count_;
        double topArea    = 0.0;
        double bottomArea = 0.0;
        for (std::size_t j = range.first_index_; j < next; j += 3) {
            const auto a     = mesh.positions_.at(mesh.indices_.at(j));
            const auto b     = mesh.positions_.at(mesh.indices_.at(j + 1));
            const auto c     = mesh.positions_.at(mesh.indices_.at(j + 2));
            const auto n     = glm::dvec3(mesh.normals_.at(mesh.indices_.at(j)));
            const auto cross = glm::cross(b - a, c - a);
            Require(
                a.z >= layer.bottom_z_ && a.z <= layer.top_z_ && b.z >= layer.bottom_z_ &&
                    b.z <= layer.top_z_ && c.z >= layer.bottom_z_ && c.z <= layer.top_z_,
                "preview triangle belongs to the wrong layer");
            Require(
                glm::dot(cross, n) > 0.0 && std::abs(glm::length(n) - 1.0) < 1e-6,
                "preview triangle is degenerate or back-facing");
            if (n.z != 0.0) {
                const auto center = glm::dvec2(a + b + c) / 3.0;
                Require(
                    glm::length(center - glm::dvec2(13.0)) >= holeRadius - 1e-8,
                    "preview cap covered a through-hole");
                if (n.z > 0.0) {
                    topArea += cross.z * 0.5;
                } else {
                    bottomArea -= cross.z * 0.5;
                }
            }
        }
        Require(
            std::abs(topArea - intendedArea) < 1e-8 && std::abs(bottomArea - intendedArea) < 1e-8,
            "preview cap area is incorrect");
    }
    Require(next == mesh.indices_.size(), "preview omitted indexed faces from its draw ranges");

    options.triangle_limit_ = 1;
    Require(
        std::get<SliceError>(BuildPreviewMesh(layers, options)).code_ == ErrorCode::RESOURCE_LIMIT,
        "preview ignored triangle budget");
    std::stop_source stop;
    stop.request_stop();
    options.stop_ = stop.get_token();
    Require(
        std::get<SliceError>(BuildPreviewMesh(layers, options)).code_ == ErrorCode::CANCELLED,
        "preview ignored cancellation");
}

}

}

/**
 * @brief Runs the model corpus and reports how many extrusion segments were checked.
 * @return Process status for CTest and xmake.
 */
int main() {
    try {
        const auto segments = XOS::PrinterSlicer::Tests::CheckCorpus();
        XOS::PrinterSlicer::Tests::CheckPreview();
        std::cout << "48 analytic models and " << segments << " extrusion segments checked.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
