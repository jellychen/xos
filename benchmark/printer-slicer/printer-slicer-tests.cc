/**
 * @file
 * @brief Verifies public slicing, pipeline replacement, supports, and machine export.
 */

#include "fixtures.h"
#include "components/printer-slicer/formats/motion-time.h"
#include "components/printer-slicer/formats/plan-gcode-paths.h"
#include "components/printer-slicer/gcode.h"
#include "components/printer-slicer/physics/tree-section-load.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <numbers>
#include <sstream>
#include <stdexcept>

#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Tests {

namespace {

/**
 * @brief Stops the test run with a descriptive failure.
 * @param condition Validated invariant.
 * @param message Failure description.
 */
void Require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Moves public result layers out or reports the library failure.
 * @param result Result to inspect and consume.
 * @return Successfully produced layers.
 */
std::vector<Layer> Layers(SliceResult&& result) {
    if (const auto* error = std::get_if<SliceError>(&result)) {
        throw std::runtime_error(
            std::string(error->message_) + " @" + std::to_string(error->index_));
    }
    return std::get<std::vector<Layer>>(std::move(result));
}

/**
 * @brief Checks binary32 mesh heights at and just above a regular layer boundary.
 */
void TestRoundedHeight() {
    Pipeline pipeline;
    pipeline.options_.max_layers_ = 12;
    const double rounded          = static_cast<double>(2.4f);
    const auto   mesh             = Box(8, 4, rounded);
    const auto   layers           = Layers(Slice(mesh.View(), pipeline));
    Require(
        layers.size() == 12 && layers.back().top_z_ == rounded,
        "binary32 rounding added a layer or changed the model height");
    Require(ValidateGcodePlan(layers).code_ == ErrorCode::NONE, "rounded layer is unprintable");

    const auto strip = Box(8, 0.2f, rounded);
    const auto walls = Layers(Slice(strip.View(), pipeline));
    Require(
        ValidateGcodePlan(walls).code_ == ErrorCode::NONE,
        "rounded final layer removed a nominally one-bead wall");
    Require(
        walls.back().paths_.front().width_ >= rounded - walls.back().bottom_z_,
        "rounded wall has insufficient bead width");
    const auto thin       = Box(8, 0.19999, rounded);
    const auto thinLayers = Layers(Slice(thin.View(), pipeline));
    Require(thinLayers.back().has_unresolved_walls_, "accepted genuinely sub-height wall");

    pipeline.options_.max_layers_ = 13;
    const auto higher             = Box(8, 4, 2.400001);
    Require(
        Layers(Slice(higher.View(), pipeline)).size() == 13,
        "discarded a genuine high-precision height difference");
    pipeline.options_.line_width_ = 0.2;
    const auto limited            = Layers(Slice(mesh.View(), pipeline));
    Require(
        limited.size() == 13 && limited.back().top_z_ == rounded,
        "rounding allowed a bead thinner than its layer");
}

/**
 * @brief Verifies bed-normalized Z, wall dimensions, and skin classification.
 */
void TestBox() {
    auto mesh = Box(20, 10, 2.0);
    for (auto& point : mesh.vertices_) {
        point += glm::dvec3(50.0, -100.0, 7.0);
    }
    const auto layers = Layers(Slice(mesh.View()));
    Require(layers.size() == 10, "incorrect layer count");
    Require(layers.front().bottom_z_ == 0.0 && layers.back().top_z_ == 2.0, "incorrect bed shift");
    for (const auto& layer : layers) {
        Require(layer.contours_.size() == 1, "box has multiple contours");
        Require(layer.contours_[0].points_.size() == 4, "box retains redundant edge points");
        Require(layer.paths_.size() > 2, "box missing toolpaths");
        Require(layer.paths_[0].closed_ && layer.paths_[1].closed_, "box wall is open");
        Require(!layer.has_unresolved_walls_, "clean box reported unresolved wall");
        for (const auto point : layer.paths_[0].points_) {
            Require(point.x >= 50.225 - 1e-7 && point.x <= 69.775 + 1e-7, "incorrect wall X");
            Require(point.y >= -99.775 - 1e-7 && point.y <= -90.225 + 1e-7, "incorrect wall Y");
        }
    }
    Require(
        std::any_of(
            layers.front().paths_.begin(),
            layers.front().paths_.end(),
            [](const auto& path) { return path.role_ == PathRole::SOLID_FILL; }),
        "missing bottom skin");
    Require(
        std::any_of(
            layers[4].paths_.begin(),
            layers[4].paths_.end(),
            [](const auto& path) { return path.role_ == PathRole::SPARSE_FILL; }),
        "missing sparse infill");
}

/**
 * @brief Verifies nested holes, clearance through fill segments, and parallel determinism.
 */
void TestHoleAndWorkers() {
    auto     mesh = Tube(72, 5, 4.0);
    Pipeline serial;
    serial.options_.workers_ = 1;
    auto     one             = Layers(Slice(mesh.View(), serial));
    Pipeline parallel;
    parallel.options_.workers_ = 4;
    const auto many            = Layers(Slice(mesh.View(), parallel));
    Require(one.size() == many.size(), "worker count changed layer count");
    for (std::size_t i = 0; i < one.size(); ++i) {
        const auto& a = one[i];
        const auto& b = many[i];
        Require(
            a.contours_.size() == 2 && a.paths_.size() == b.paths_.size(), "hole lost in slicing");
        Require(a.contours_[0].hole_ != a.contours_[1].hole_, "hole orientation incorrect");
        Require(!a.has_unresolved_walls_, "smooth tube has open wall paths");
        for (std::size_t j = 0; j < a.paths_.size(); ++j) {
            const auto& path  = a.paths_[j];
            const auto& other = b.paths_[j];
            Require(
                path.points_ == other.points_ && path.role_ == other.role_,
                "worker count changed path geometry");
            for (std::size_t k = 1; k < path.points_.size(); ++k) {
                const auto sample = (path.points_[k] + path.points_[k - 1]) * 0.5;
                Require(glm::length(sample - glm::dvec2(13.0)) > 5.1, "extrusion crossed a hole");
            }
        }
    }
}

/**
 * @brief Verifies deposition inside an isolated feature narrower than the default bead.
 */
void TestThinWall() {
    const auto model  = Box(12.0, 0.32, 1.0);
    const auto layers = Layers(Slice(model.View()));
    for (const auto& layer : layers) {
        Require(layer.paths_.size() == 1, "thin part should get exactly one extrusion");
        const auto& path = layer.paths_.front();
        Require(
            path.role_ == PathRole::THIN_WALL && std::abs(path.width_ - 0.32) < 1e-7,
            "thin feature did not receive a fitted width");
    }
}

/**
 * @brief Checks closed thin shells and per-segment extrusion through the public G-code API.
 */
void TestCurvedThinWall() {
    constexpr unsigned kSides       = 128;
    constexpr double   kCenter      = 13.0;
    constexpr double   kOuterRadius = 5.32;
    constexpr double   kInnerRadius = 5.0;
    for (const double offset : {0.0, 0.05}) {
        auto model = Tube(kSides, 1, 1.0);
        for (std::size_t i = 0; i < model.vertices_.size(); ++i) {
            auto& point = model.vertices_[i];
            if (i % (2 * kSides) < kSides) {
                point.x = kCenter + (point.x - kCenter) * (kOuterRadius / 12.0);
                point.y = kCenter + (point.y - kCenter) * (kOuterRadius / 12.0);
            } else {
                point.x += offset;
            }
        }

        auto layers = Layers(Slice(model.View()));
        Require(layers.size() == 5, "curved thin shell lost its deposition schedule");
        const GcodeOptions profile;
        const double       filamentArea =
            std::numbers::pi * profile.filament_diameter_ * profile.filament_diameter_ * 0.25;
        double expectedFilament = 0.0;
        for (const auto& layer : layers) {
            Require(
                layer.contours_.size() == 2 && layer.paths_.size() == 1 &&
                    !layer.has_unresolved_walls_,
                "curved thin shell lost its closed bead");
            const auto& path = layer.paths_.front();
            Require(
                path.closed_ && path.role_ == PathRole::THIN_WALL &&
                    path.SegmentCount() == path.segment_widths_.size(),
                "curved thin shell lacks segment widths");
            const auto [low, high] =
                std::minmax_element(path.segment_widths_.begin(), path.segment_widths_.end());
            if (offset == 0.0) {
                Require(*low > 0.318 && *high < 0.321, "concentric ring width drifted");
            } else {
                Require(
                    *low > 0.26 && *low < 0.28 && *high > 0.36 && *high < 0.38,
                    "eccentric ring was not locally fitted");
            }
            for (std::size_t i = 0; i < path.SegmentCount(); ++i) {
                const auto   a      = path.points_[i];
                const auto   b      = path.points_[(i + 1) % path.points_.size()];
                const double radius = path.SegmentWidth(i) * 0.5;
                const auto   sample = (a + b) * 0.5;
                Require(
                    glm::length(sample - glm::dvec2(kCenter)) + radius <= kOuterRadius + 1e-6 &&
                        glm::length(sample - glm::dvec2(kCenter + offset, kCenter)) - radius >=
                            kInnerRadius - 0.002,
                    "fitted bead violated annular clearance");
                const double height = layer.top_z_ - layer.bottom_z_;
                const double area =
                    height * (path.SegmentWidth(i) - height * (1.0 - std::numbers::pi / 4.0));
                expectedFilament += glm::length(b - a) * area / filamentArea;
            }
        }

        std::ostringstream output;
        Require(
            WriteGcode(output, layers, profile).code_ == ErrorCode::NONE,
            "G-code rejected a valid variable-width ring");
        std::istringstream commands(output.str());
        std::string        line;
        double             actualFilament = 0.0;
        while (std::getline(commands, line)) {
            const auto amount = line.find(" E");
            if (line.starts_with("G1 X") && amount != std::string::npos) {
                actualFilament += std::stod(line.substr(amount + 2));
            }
        }
        Require(
            std::abs(actualFilament - expectedFilament) < 1e-4,
            "G-code extrusion did not follow segment widths");

        layers.front().paths_.front().segment_widths_.pop_back();
        std::ostringstream rejected;
        Require(
            WriteGcode(rejected, layers, profile).code_ == ErrorCode::INVALID_TOOLPATH &&
                rejected.str().empty(),
            "G-code accepted incomplete segment widths");
    }
}

/**
 * @brief Retains thin annuli next to or surrounding another printable island.
 */
void TestMixedThinIslands() {
    for (const bool nested : {false, true}) {
        const auto model  = MixedThinIslands(nested);
        auto       layers = Layers(Slice(model.View()));
        Require(layers.size() == 10, "mixed model lost layers");
        for (const auto& layer : layers) {
            Require(layer.contours_.size() == 3, "mixed model lost a contour");
            const auto thin =
                std::count_if(layer.paths_.begin(), layer.paths_.end(), [](const auto& path) {
                    return path.role_ == PathRole::THIN_WALL && path.closed_ &&
                           !path.segment_widths_.empty();
                });
            Require(
                thin == 1 && !layer.has_unresolved_walls_,
                "mixed model lost its single closed thin wall");
            Require(
                std::any_of(
                    layer.paths_.begin(),
                    layer.paths_.end(),
                    [](const auto& path) { return path.role_ == PathRole::OUTER_WALL; }),
                "mixed model lost the conventional wall");
        }
        Require(
            ValidateGcodePlan(layers).code_ == ErrorCode::NONE,
            "preflight rejected complete mixed islands");

        // A layer still has conventional extrusion after the entire thin island is removed.
        constexpr std::size_t kFailedLayer = 4;
        std::erase_if(layers[kFailedLayer].paths_, [](const auto& path) {
            return path.role_ == PathRole::THIN_WALL;
        });
        std::ostringstream output;
        const auto         error = WriteGcode(output, layers);
        Require(
            error.code_ == ErrorCode::INCOMPLETE_TOOLPATH && error.index_ == kFailedLayer &&
                output.str().empty(),
            "export missed an unprinted thin island");
    }

    auto array = MixedThinIslands(false);
    for (int row = 1; row < 5; ++row) {
        auto model = MixedThinIslands(row % 2 != 0);
        for (auto& point : model.vertices_) {
            point.y += 22.0 * row;
        }
        Join(array, model);
    }
    const auto layers = Layers(Slice(array.View()));
    Require(layers.front().contours_.size() == 15, "indexed island array lost contours");
    Require(
        ValidateGcodePlan(layers).code_ == ErrorCode::NONE,
        "preflight missed a printable island in the indexed contour array");
}

/**
 * @brief Checks that hatch optimization reduces travel without changing deposited strokes.
 */
void TestHatchTravel() {
    Layer layer;
    layer.top_z_ = 0.2;
    for (const double y : {2.0, 16.0, 4.0, 18.0, 6.0, 20.0, 8.0, 22.0}) {
        layer.paths_.push_back({
            {{5.0, y}, {25.0, y}},
            PathRole::SPARSE_FILL, 0.45, false
        });
    }
    GcodeOptions settings;
    settings.center_on_bed_ = false;
    const auto emit         = [&](bool optimize) {
        const bool support                = IsSupport(layer.paths_.front().role_);
        settings.optimize_hatch_travel_   = !support && optimize;
        settings.optimize_support_travel_ = support && optimize;
        std::ostringstream output;
        Require(
            WriteGcode(output, {&layer, 1}, settings).code_ == ErrorCode::NONE,
            "hatch motion could not be exported");

        std::vector<std::array<double, 4>> strokes;
        double                             distance = 0.0;
        double                             filament = 0.0;
        glm::dvec2                         at(0.0);
        std::istringstream                 lines(output.str());
        for (std::string line; std::getline(lines, line);) {
            const bool travel = line.starts_with("G0 X");
            if (!travel && !line.starts_with("G1 X")) {
                continue;
            }
            const auto       y = line.find(" Y");
            const glm::dvec2 to{std::stod(line.substr(4)), std::stod(line.substr(y + 2))};
            if (travel) {
                distance += glm::length(to - at);
            } else {
                const auto low  = at.x <= to.x ? at : to;
                const auto high = at.x <= to.x ? to : at;
                strokes.push_back({low.x, low.y, high.x, high.y});
                filament += std::stod(line.substr(line.find(" E") + 2));
            }
            at = to;
        }
        std::sort(strokes.begin(), strokes.end());
        return std::make_tuple(strokes, filament, distance);
    };
    for (const auto role :
         {PathRole::SPARSE_FILL, PathRole::SUPPORT, PathRole::SUPPORT_INTERFACE}) {
        // Longer support runs exercise nearest-neighbor ordering and direction optimization.
        if (role == PathRole::SUPPORT) {
            for (double y : {10.0, 24.0, 12.0, 26.0}) {
                layer.paths_.push_back({
                    {{5.0, y}, {25.0, y}},
                    role, 0.45, false
                });
            }
        }
        for (auto& stroke : layer.paths_) {
            stroke.role_ = role;
        }
        const auto [original, originalFilament, originalTravel]    = emit(false);
        const auto [optimized, optimizedFilament, optimizedTravel] = emit(true);
        Require(
            optimized == original && std::abs(optimizedFilament - originalFilament) < 1e-8,
            "hatch travel changed the printed geometry or filament quantity");
        Require(optimizedTravel < originalTravel * 0.65, "hatch travel did not improve");
    }
}

/**
 * @brief Checks cooling time, speed floor, and protected bridge feeds in serialized G-code.
 */
void TestShortLayerCooling() {
    Layer layer;
    layer.top_z_ = 0.2;
    layer.paths_.push_back({
        {{1, 1}, {21, 1}},
        PathRole::SOLID_FILL, 0.45, false
    });
    GcodeOptions printer;
    printer.center_on_bed_ = false;
    printer.outer_speed_   = 20.0;
    const auto feed        = [&](double target) {
        printer.minimum_layer_seconds_ = target;
        std::ostringstream output;
        Require(
            WriteGcode(output, {&layer, 1}, printer).code_ == ErrorCode::NONE,
            "cooling test export failed");
        std::istringstream lines(output.str());
        for (std::string line; std::getline(lines, line);) {
            if (line.starts_with("G1 X")) {
                return std::stod(line.substr(line.rfind('F') + 1)) / 60;
            }
        }
        throw std::runtime_error("missing cooling test extrusion");
    };
    const double fixed = 0.2 / 15 + std::sqrt(2.0) / printer.travel_speed_;
    Require(feed(0) == 20 && feed(0.5) == 20, "long layers were unnecessarily slowed");
    Require(
        std::abs(fixed + 20 / feed(3.0) - 3.0) < 0.001,
        "short layer did not meet its reachable cooling time");
    Require(feed(100) == 4, "cooling reduced the print speed below its limit");
    layer.paths_.front().role_ = PathRole::BRIDGE;
    Require(feed(100) == printer.bridge_speed_, "cooling changed the tuned bridge feed");
    printer.cooling_speed_floor_ratio_ = 0.0;
    Require(
        ValidateGcodePlan({&layer, 1}, printer).code_ == ErrorCode::INVALID_OPTIONS,
        "unrepresentable cooling speed fraction passed preflight");
}

/**
 * @brief Preserves retraction across a hole while omitting it inside the same model wall.
 */
void TestEnclosedRetraction() {
    Layer layer;
    layer.top_z_    = 0.2;
    layer.contours_ = {
        {{{0, 0}, {20, 0}, {20, 20}, {0, 20}}, false},
        {{{8, 8}, {8, 12}, {12, 12}, {12, 8}},  true},
    };
    layer.paths_ = {
        {  {{2.0, 10.0}, {6.0, 10.0}}, PathRole::SPARSE_FILL, 0.45, false},
        {{{14.0, 10.0}, {17.0, 10.0}}, PathRole::SPARSE_FILL, 0.45, false},
        {{{17.0, 13.0}, {19.0, 13.0}}, PathRole::SPARSE_FILL, 0.45, false},
    };
    GcodeOptions settings;
    settings.optimize_hatch_travel_ = false;
    settings.center_on_bed_         = false;
    const auto verify               = [&](bool omit, std::size_t expected) {
        settings.omit_enclosed_infill_retractions_ = omit;
        std::ostringstream output;
        Require(
            WriteGcode(output, {&layer, 1}, settings).code_ == ErrorCode::NONE,
            "retraction fixture could not be exported");
        std::size_t        retractions        = 0;
        bool               retractsBeforeHole = false;
        std::istringstream commands(output.str());
        for (std::string line, previous; std::getline(commands, line); previous = line) {
            retractions += line.starts_with("G1 E-");
            if (line.starts_with("G0 X14.00000 Y10.00000")) {
                retractsBeforeHole = previous.starts_with("G1 E-");
            }
        }
        Require(
            retractions == expected && retractsBeforeHole,
            "retraction policy did not protect the hole crossing");
    };
    verify(false, 2);
    verify(true, 1);
}

/**
 * @brief Compares a small optimized fill group against every allowed order and orientation.
 */
void TestOptimalHatchWindow() {
    Layer layer;
    layer.paths_ = {
        {{{9.0, 11.0}, {10.0, 16.0}}, PathRole::SPARSE_FILL, 0.45, false},
        {   {{3.0, 1.3}, {5.0, 9.0}}, PathRole::SPARSE_FILL, 0.45, false},
        { {{15.0, 13.0}, {7.0, 6.0}}, PathRole::SPARSE_FILL, 0.45, false},
        { {{10.0, 3.0}, {10.0, 6.0}}, PathRole::SPARSE_FILL, 0.45, false},
        { {{2.0, 15.0}, {2.0, 16.0}}, PathRole::SPARSE_FILL, 0.45, false},
    };
    GcodeOptions options;
    options.omit_enclosed_infill_retractions_ = false;
    const glm::dvec2 entry{8.0, 7.0};
    const auto       measure = [&](std::span<const Detail::GcodePath> order) {
        auto   from = entry;
        double cost = 0.0;
        for (const auto& [path, reverse] : order) {
            const auto   target = path->points_[reverse];
            const double travel = glm::length(target - from);
            cost += travel / options.travel_speed_;
            if (travel >= 2.0) {
                cost += 2.0 * options.retraction_ / options.retract_speed_;
            }
            from = path->points_[!reverse];
        }
        return cost;
    };
    const auto actual = Detail::PlanGcodePaths(layer, entry, true, options);
    Require(
        actual.size() == 5 && actual.back() == Detail::GcodePath{&layer.paths_.back(), false},
        "hatch optimizer moved the exit stroke");

    std::array<unsigned, 4>          order{0, 1, 2, 3};
    std::array<Detail::GcodePath, 5> trial{};
    trial.back()   = actual.back();
    double optimum = std::numeric_limits<double>::infinity();
    do {
        for (unsigned orientations = 0; orientations < 16; ++orientations) {
            for (std::size_t i = 0; i < order.size(); ++i) {
                trial[i] = {&layer.paths_[order[i]], (orientations & (1u << i)) != 0};
            }
            optimum = std::min(optimum, measure(trial));
        }
    } while (std::next_permutation(order.begin(), order.end()));
    Require(std::abs(measure(actual) - optimum) < 1e-10, "hatch route was not optimal");
}

/**
 * @brief Checks dispatch order, stage replacement, failure handling, and disabled toolpaths.
 */
void TestChain() {
    const auto         model = Box(10, 10, 1);
    Pipeline           pipeline;
    std::vector<Stage> seen;
    pipeline.handlers_.emplace_back([&](Stage stage, const StageContext&) {
        seen.push_back(stage);
        return StageAction::PASS;
    });
    pipeline.handlers_.emplace_back([](Stage stage, const StageContext& context) -> StageResult {
        if (stage == Stage::PLAN_LAYERS) {
            for (int i = 0; i < 4; ++i) {
                auto& layer     = context.layers_.emplace_back();
                layer.bottom_z_ = context.model_height_ * i / 4.0;
                layer.top_z_    = context.model_height_ * (i + 1) / 4.0;
                layer.sample_z_ = (layer.bottom_z_ + layer.top_z_) * 0.5;
            }
            return StageAction::HANDLED;
        }
        if (stage == Stage::BUILD_WALLS) {
            return StageAction::HANDLED;
        }
        return StageAction::PASS;
    });
    pipeline.handlers_.emplace_back([](Stage stage, const StageContext&) -> StageResult {
        if (stage == Stage::PLAN_LAYERS || stage == Stage::BUILD_WALLS) {
            return SliceError{ErrorCode::HANDLER_FAILED, "Chain continued after HANDLED."};
        }
        return StageAction::PASS;
    });
    std::vector<Stage> completed;
    pipeline.observer_ = [&](Stage stage, std::span<const Layer> observed) {
        Require(observed.size() == 4, "observer received an incomplete schedule");
        completed.push_back(stage);
    };
    pipeline.AddHandler(Stage::BUILD_INFILL, [](const StageContext& context) {
        Require(!context.layers_.front().contours_.empty(), "targeted pass ran before contours");
        return StageAction::PASS;
    });
    const auto               layers = Layers(Slice(model.View(), pipeline));
    const std::vector<Stage> expected{
        Stage::PLAN_LAYERS, Stage::BUILD_CONTOURS, Stage::BUILD_WALLS, Stage::BUILD_INFILL};
    Require(
        seen == expected && completed == expected && layers.size() == 4,
        "custom planning was not respected");
    Require(
        !layers.front().paths_.empty() && layers.front().paths_[0].role_ == PathRole::SOLID_FILL,
        "wall replacement did not take");

    pipeline.options_.generate_toolpaths_ = false;
    seen.clear();
    const auto contours = Layers(Slice(model.View(), pipeline));
    Require(
        seen.size() == 2 && contours.front().paths_.empty(), "contours-only still emitted paths");
    pipeline.handlers_.insert(
        pipeline.handlers_.begin(),
        [](Stage, const StageContext&) -> StageResult { throw std::runtime_error("plugin"); });
    const auto error = std::get<SliceError>(Slice(model.View(), pipeline));
    Require(error.code_ == ErrorCode::HANDLER_FAILED, "plugin exception escaped structured result");
}

/**
 * @brief Checks invalid topology, nonfinite data, resource budgets, and cancellation.
 */
void TestErrors() {
    auto model = Box(10, 10, 1);
    model.triangles_.pop_back();
    Require(
        std::get<SliceError>(Slice(model.View())).code_ == ErrorCode::OPEN_MESH,
        "open mesh was accepted");
    model = Box(10, 10, 1);
    model.triangles_.push_back(model.triangles_.front());
    Require(
        std::get<SliceError>(Slice(model.View())).code_ == ErrorCode::NON_MANIFOLD_MESH,
        "nonmanifold mesh was accepted");
    model                = Box(10, 10, 1);
    model.vertices_[0].x = std::numeric_limits<double>::infinity();
    Require(
        std::get<SliceError>(Slice(model.View())).code_ == ErrorCode::INVALID_MESH,
        "nonfinite vertex was accepted");
    model = Box(10, 10, 1);
    Pipeline pipeline;
    pipeline.options_.max_layers_ = 2;
    Require(
        std::get<SliceError>(Slice(model.View(), pipeline)).code_ == ErrorCode::RESOURCE_LIMIT,
        "layer limit ignored");
    pipeline.options_.max_layers_ = 100;
    StopSource source;
    source.request_stop();
    pipeline.stop_ = source.get_token();
    Require(
        std::get<SliceError>(Slice(model.View(), pipeline)).code_ == ErrorCode::CANCELLED,
        "pre-cancellation ignored");
}

/**
 * @brief Integrates the bead volume of the tree walls along their deposited paths.
 * @param layers The sliced layers to measure.
 * @return Support extrusion volume in cubic millimeters.
 */
double TreeVolume(const std::vector<Layer>& layers) {
    double volume = 0.0;
    for (const auto& layer : layers) {
        const double height = layer.top_z_ - layer.bottom_z_;
        for (const auto& path : layer.paths_) {
            if (path.role_ == PathRole::SUPPORT && path.closed_) {
                const double area =
                    height * (path.width_ - height * (1.0 - std::numbers::pi / 4.0));
                auto previous = path.points_.back();
                for (const auto point : path.points_) {
                    volume += glm::length(point - previous) * area;
                    previous = point;
                }
            }
        }
    }
    return volume;
}

/**
 * @brief Verifies load aggregation, eccentricity sensitivity, and a tight material lower bound.
 */
void TestTreeSectionSizing() {
    const TreeSupportMechanics mechanics{800.0, 8.0, 0.1, 0.01};
    constexpr double           kWidth  = 0.45;
    constexpr double           kHeight = 30.0;
    constexpr double           kOffset = 0.5;
    const auto radius = Detail::RequiredTreeRadius(mechanics, kWidth, kHeight, kOffset, 4);
    Require(radius.has_value(), "reference load cannot be sized");
    Require(
        Detail::SupportsTreeLoad(mechanics, kWidth, *radius, kHeight, kOffset, 4),
        "sized tube does not carry the reference load");
    Require(
        !Detail::SupportsTreeLoad(mechanics, kWidth, *radius - 1e-6, kHeight, kOffset, 4),
        "tree sizing retained a larger radius than required");
    const auto doubled = Detail::RequiredTreeRadius(mechanics, kWidth, kHeight, kOffset, 8);
    Require(doubled && *doubled > *radius, "branch did not grow under more contacts");
    const auto eccentric = Detail::RequiredTreeRadius(mechanics, kWidth, kHeight, 25.0, 4);
    Require(eccentric && *eccentric > *radius, "branch ignored the eccentric load");
}

/**
 * @brief Verifies overhang projection and support ceiling clearance.
 */
void TestSupports() {
    const std::array<glm::dvec2, 6> profile{
        {{0, 0}, {3, 0}, {3, 4}, {14, 4}, {14, 6}, {0, 6}}
    };
    const std::array<std::array<std::uint32_t, 3>, 4> caps{
        {{0, 1, 2}, {0, 2, 5}, {2, 3, 4}, {2, 4, 5}}
    };
    auto model = Prism(profile, caps, 10.0);
    for (auto& point : model.vertices_) {
        std::swap(point.y, point.z);
    }
    Pipeline pipeline;
    pipeline.options_.generate_supports_ = true;
    pipeline.options_.support_z_gap_     = 0.20;
    for (const auto pattern : {SupportPattern::LINES, SupportPattern::GRID, SupportPattern::TREE}) {
        pipeline.options_.support_pattern_ = pattern;
        const auto  layers                 = Layers(Slice(model.View(), pipeline));
        std::size_t supports               = 0;
        std::size_t interfaces             = 0;
        std::size_t vertical               = 0;
        std::size_t horizontal             = 0;
        for (const auto& layer : layers) {
            for (const auto& path : layer.paths_) {
                if (path.role_ != PathRole::SUPPORT && path.role_ != PathRole::SUPPORT_INTERFACE) {
                    continue;
                }
                ++supports;
                interfaces += path.role_ == PathRole::SUPPORT_INTERFACE;
                if (pattern == SupportPattern::TREE) {
                    Require(path.closed_, "tree branch was not closed");
                } else {
                    const auto delta = path.points_.back() - path.points_.front();
                    vertical += std::abs(delta.y) > std::abs(delta.x);
                    horizontal += std::abs(delta.x) > std::abs(delta.y);
                }
                Require(layer.top_z_ <= 3.80000001, "support violated vertical separation");
                for (const auto point : path.points_) {
                    Require(point.x >= 3.35, "support collided with model footprint");
                }
            }
        }
        Require(supports > 0, "cantilever did not receive support");
        if (pattern != SupportPattern::TREE) {
            Require(interfaces > 0, "rectilinear support interface missing");
        }
        if (pattern == SupportPattern::GRID) {
            Require(vertical > 0 && horizontal > 0, "grid support did not alternate directions");
        }
    }

    if (!IsSupportPhysicsAvailable()) {
        return;
    }
    pipeline.options_.support_density_ = 0.12;
    const auto conventional            = Layers(Slice(model.View(), pipeline));
    pipeline.options_.tree_mechanics_  = TreeSupportMechanics{800.0, 8.0, 0.1, 0.01};
    const auto calibrated              = Layers(Slice(model.View(), pipeline));
    const auto contacts                = [](const Layer& layer) {
        return std::count_if(layer.paths_.begin(), layer.paths_.end(), [](const Toolpath& path) {
            return path.role_ == PathRole::SUPPORT;
        });
    };
    Require(calibrated.size() == conventional.size(), "tree sizing changed the layer schedule");
    for (std::size_t i = 0; i < calibrated.size(); ++i) {
        Require(contacts(calibrated[i]) == contacts(conventional[i]), "tree sizing lost support");
    }
    Require(
        TreeVolume(calibrated) < TreeVolume(conventional) * 0.85,
        "calibrated tree did not materially reduce support extrusion");
    Require(
        ValidateGcodePlan(calibrated).code_ == ErrorCode::NONE,
        "calibrated tree failed G-code preflight");

    auto tall = model;
    for (auto& point : tall.vertices_) {
        if (point.z > 0.0) {
            point.z += 26.0;
        }
    }
    pipeline.options_.tree_mechanics_ = TreeSupportMechanics{800.0, 8.0, 0.5, 0.015};
    const auto slender                = Layers(Slice(tall.View(), pipeline));
    Require(
        contacts(slender.front()) == contacts(calibrated.front()),
        "loaded high overhang lost stems");
    const auto diameter = [](const Layer& layer) {
        const auto tree =
            std::find_if(layer.paths_.begin(), layer.paths_.end(), [](const auto& path) {
                return path.role_ == PathRole::SUPPORT;
            });
        Require(tree != layer.paths_.end(), "expected a bed-anchored support wall");
        glm::dvec2 center(0.0);
        for (const auto point : tree->points_) {
            center += point;
        }
        center /= static_cast<double>(tree->points_.size());
        return 2.0 * glm::length(tree->points_.front() - center) + tree->width_;
    };
    Require(
        diameter(slender.front()) > diameter(calibrated.front()) + 0.50,
        "slender support root ignored the larger buckling load");
    const auto lastSupported = [&](const std::vector<Layer>& layers) -> const Layer& {
        const auto last = std::find_if(layers.rbegin(), layers.rend(), [&](const Layer& layer) {
            return contacts(layer) != 0;
        });
        Require(last != layers.rend(), "expected support below the overhang");
        return *last;
    };
    Require(
        std::abs(diameter(lastSupported(slender)) - diameter(lastSupported(calibrated))) < 1e-8,
        "tip thickened despite carrying the same minimum printable section");
    const double tipZ  = lastSupported(slender).top_z_;
    const double width = pipeline.options_.line_width_;

    /*
     * Independently integrate the conservative buckling bound on a printed stem.
     * Check the full height for both the free taper and the radius-limited solution.
     */
    const auto& mechanics     = *pipeline.options_.tree_mechanics_;
    const auto  checkBuckling = [&](const std::vector<Layer>& job) {
        double utilization = 0.0;
        for (const auto& layer : job) {
            if (layer.top_z_ > tipZ) {
                break;
            }
            Require(contacts(layer) == 9, "a loaded section failed to reach every contact");
            const double arm    = tipZ - 0.5 * (layer.top_z_ + layer.bottom_z_);
            const double radius = 0.5 * (diameter(layer) - width);
            Require(
                radius + width * 0.5 <= mechanics.maximum_radius_mm_ + 1e-8,
                "buckling solution exceeded its outer radius limit");
            const double inertia = std::numbers::pi * width * radius * radius * radius;
            utilization += (layer.top_z_ - layer.bottom_z_) * arm * mechanics.safety_factor_ *
                           mechanics.axial_load_per_tip_n_ / (mechanics.modulus_mpa_ * inertia);
        }
        Require(utilization <= 1.000001, "exported taper failed its whole-stem buckling bound");
    };
    checkBuckling(slender);
    Require(
        ValidateGcodePlan(slender).code_ == ErrorCode::NONE,
        "slender loaded tree failed G-code preflight");
    // Check a lateral-only load against the integral of F*(L-z)^2/(E*I(z)) on an emitted straight
    // stem.
    auto  constrained            = pipeline;
    auto& load                   = *constrained.options_.tree_mechanics_;
    load.axial_load_per_tip_n_   = 0.0;
    load.lateral_load_per_tip_n_ = 0.01;
    const auto free              = Layers(Slice(model.View(), constrained));
    const auto deflection        = [&](const std::vector<Layer>& job) {
        const double top          = lastSupported(job).top_z_;
        double       displacement = 0.0;
        for (const auto& layer : job) {
            if (layer.bottom_z_ >= top) {
                break;
            }
            const double outer = 0.5 * diameter(layer);
            const double inertia =
                std::numbers::pi / 4.0 * (std::pow(outer, 4) - std::pow(outer - width, 4));
            const double integral =
                (std::pow(top - layer.bottom_z_, 3) - std::pow(top - layer.top_z_, 3)) / 3.0;
            displacement += integral * load.lateral_load_per_tip_n_ * load.safety_factor_ /
                            (load.modulus_mpa_ * inertia);
        }
        return displacement;
    };
    load.maximum_tip_deflection_mm_ = 0.65 * deflection(free);
    const auto limited              = Layers(Slice(model.View(), constrained));
    Require(
        deflection(limited) <= *load.maximum_tip_deflection_mm_ &&
            TreeVolume(limited) > TreeVolume(free) &&
            contacts(limited.front()) == contacts(free.front()),
        "exported circular stems violated their end displacement or lost contacts");
    load.maximum_tip_deflection_mm_ = 1e-10;
    std::ostringstream infeasible;
    Require(
        SliceToGcode(model.View(), infeasible, constrained).code_ ==
                ErrorCode::SUPPORT_STABILITY_FAILED &&
            infeasible.str().empty(),
        "infeasible tree deflection produced machine output");

    pipeline.options_.tree_mechanics_->maximum_radius_mm_ = 1.0;
    checkBuckling(Layers(Slice(tall.View(), pipeline)));
    pipeline.options_.tree_mechanics_->maximum_radius_mm_ = 0.9;
    Require(
        Detail::SupportsTreeLoad(mechanics, width, 0.9, tipZ, 0.0, 1),
        "whole-tree failure fixture is already infeasible at the root");
    Require(
        std::get<SliceError>(Slice(tall.View(), pipeline)).code_ ==
            ErrorCode::SUPPORT_STABILITY_FAILED,
        "tree ignored a radius limit incompatible with the whole-stem buckling bound");

    pipeline.options_.tree_mechanics_->maximum_radius_mm_    = 0.60;
    pipeline.options_.tree_mechanics_->axial_load_per_tip_n_ = 100.0;
    std::ostringstream output;
    const auto         overloaded = SliceToGcode(model.View(), output, pipeline);
    Require(
        overloaded.code_ == ErrorCode::SUPPORT_STABILITY_FAILED && output.str().empty(),
        "overloaded support produced machine instructions");

    pipeline.options_.tree_mechanics_->modulus_mpa_ = 0.0;
    Require(
        std::get<SliceError>(Slice(model.View(), pipeline)).code_ == ErrorCode::INVALID_OPTIONS,
        "uncalibrated material was accepted");
}

/**
 * @brief Verifies bridge extrusion only when a gap is supported at both ends.
 */
void TestBridge() {
    const std::array<glm::dvec2, 8> outline{
        {{0, 0}, {3, 0}, {3, 3}, {9, 3}, {9, 0}, {12, 0}, {12, 5}, {0, 5}}
    };
    const std::array<std::array<std::uint32_t, 3>, 6> cap{
        {{0, 1, 2}, {0, 2, 7}, {2, 3, 7}, {3, 6, 7}, {3, 4, 5}, {3, 5, 6}}
    };
    auto model = Prism(outline, cap, 10.0);
    for (auto& point : model.vertices_) {
        std::swap(point.y, point.z);
    }
    Pipeline pipeline;
    pipeline.options_.wall_count_   = 1;
    pipeline.options_.infill_angle_ = 90.0;
    const auto  layers              = Layers(Slice(model.View(), pipeline));
    std::size_t bridges             = 0;
    for (const auto& layer : layers) {
        for (const auto& path : layer.paths_) {
            if (path.role_ == PathRole::BRIDGE) {
                const auto a = path.points_.front();
                const auto b = path.points_.back();
                Require(
                    std::min(a.x, b.x) < 3.0 && std::max(a.x, b.x) > 9.0,
                    "bridge lacks material at both ends");
                ++bridges;
            }
        }
    }
    Require(bridges > 0, "anchored bottom spans were not classified as bridges");
    auto perpendicular = model;
    for (auto& vertex : perpendicular.vertices_) {
        vertex = {30.0 - vertex.y, vertex.x, vertex.z};
    }
    Join(model, perpendicular);
    std::size_t horizontal = 0, vertical = 0;
    for (const auto& layer : Layers(Slice(model.View(), pipeline))) {
        for (const auto& path : layer.paths_) {
            if (path.role_ == PathRole::BRIDGE) {
                const auto d = path.points_.back() - path.points_.front();
                horizontal += path.points_.front().x < 15 && std::abs(d.y) < 1e-8;
                vertical += path.points_.front().x > 15 && std::abs(d.x) < 1e-8;
            }
        }
    }
    Require(horizontal && vertical, "two perpendicular bridges lost independent anchors");
}

/**
 * @brief Checks two independent bridge spans and their finite anchoring lengths under one roof.
 */
void TestSharedRoof() {
    auto model = Box(32, 20, 6);
    for (const bool turn : {false, true}) {
        auto cavity = Box(turn ? 4 : 10, turn ? 10 : 4, 2);
        for (auto& p : cavity.vertices_) {
            p += glm::dvec3(turn ? 23 : 3, 4, 2);
        }
        for (auto& face : cavity.triangles_) {
            std::swap(face[1], face[2]);
        }
        Join(model, cavity);
    }
    Pipeline pipeline;
    pipeline.options_.bridge_anchor_mm_ = 0.8;
    const auto  layers                  = Layers(Slice(model.View(), pipeline));
    std::size_t alongX = 0, alongY = 0;
    for (const auto& layer : layers) {
        for (const auto& path : layer.paths_) {
            if (path.role_ != PathRole::BRIDGE) {
                continue;
            }
            const auto start = path.points_.front(), delta = path.points_.back() - start;
            Require(
                std::abs(glm::length(delta) - 5.6) < 1e-7,
                "bridge used the wrong span or anchor extension");
            if (start.x < 17 && std::abs(delta.x) < 1e-8) {
                ++alongY;
            }
            if (start.x > 17 && std::abs(delta.y) < 1e-8) {
                ++alongX;
            }
        }
    }
    Require(alongX && alongY, "connected roof did not select distinct local bridge directions");
    pipeline.options_.bridge_anchor_mm_ = 25.0;
    for (const auto& layer : Layers(Slice(model.View(), pipeline))) {
        Require(
            std::ranges::none_of(
                layer.paths_, [](const Toolpath& path) { return path.role_ == PathRole::BRIDGE; }),
            "bridge claimed an anchor longer than the available ledge");
    }
}

/**
 * @brief Checks a tapered strip, optional exposed-skin finishing, and the shared motion estimator.
 */
void TestFinishingAndMotion() {
    const std::array<glm::dvec2, 4> outline{
        {{0, 0}, {10, 0}, {10, 0.42}, {0, 0.26}}
    };
    const std::array<std::array<std::uint32_t, 3>, 2> cap{
        {{0, 1, 2}, {0, 2, 3}}
    };
    const auto strip = Layers(Slice(Prism(outline, cap, 1).View()));
    Require(ValidateGcodePlan(strip).code_ == ErrorCode::NONE, "tapered strip cannot be exported");
    for (const auto& layer : strip) {
        Require(
            layer.paths_.size() == 1 && layer.paths_[0].role_ == PathRole::THIN_WALL &&
                !layer.paths_[0].segment_widths_.empty() &&
                std::abs(
                    layer.paths_[0].segment_widths_.front() -
                    layer.paths_[0].segment_widths_.back()) > 0.08,
            "tapered wall lost its width gradient");
    }
    Pipeline pipeline;
    pipeline.options_.iron_top_surfaces_ = true;
    const auto  layers                   = Layers(Slice(Box(12, 10, 1).View(), pipeline));
    std::size_t iron = 0, skin = 0;
    for (const auto& layer : layers) {
        for (const auto& path : layer.paths_) {
            if (path.role_ == PathRole::TOP_SURFACE || path.role_ == PathRole::IRONING) {
                Require(&layer == &layers.back(), "surface finishing below exposed skin");
                iron += path.role_ == PathRole::IRONING;
                skin += path.role_ == PathRole::TOP_SURFACE;
            }
        }
    }
    Require(iron > skin && skin > 0, "missing fine top finishing raster");
    GcodeOptions machine;
    machine.top_fan_percent_ = 40;
    std::ostringstream output;
    Require(
        WriteGcode(output, layers, machine).code_ == ErrorCode::NONE &&
            output.str().find("M106 S102") != std::string::npos,
        "missing surface fan command");
    const MotionProfile profile{100, 100, 100, 0.0};
    Detail::MotionTime  straight(profile), reverse(profile);
    straight.Add({5, 0, 0, 0}, 100, false);
    straight.Add({5, 0, 0, 0}, 100, false);
    reverse.Add({5, 0, 0, 0}, 100, false);
    reverse.Add({-5, 0, 0, 0}, 100, false);
    Require(
        std::abs(straight.Seconds() - 2 * std::sqrt(10.0 / 100)) < 1e-9 &&
            std::abs(reverse.Seconds() - 4 * std::sqrt(5.0 / 100)) < 1e-9,
        "junction lookahead violates acceleration limits");
    Detail::MotionTime cruise(profile);
    cruise.Add({20, 0, 0, 0}, 10, false);
    Require(
        std::abs(cruise.Seconds() - 2.1) < 1e-9, "constant-speed portion of a long move was lost");
    const MotionProfile cornerProfile{100, 100, 100, 0.1};
    Detail::MotionTime  corner(cornerProfile);
    corner.Add({10, 0, 0, 0}, 100, false);
    corner.Add({0, 10, 0, 0}, 100, false);
    const double junctionSquared = 10 * (1 + std::sqrt(2.0));
    const double expectedCorner =
        (4 * std::sqrt(1000 + junctionSquared / 2) - 2 * std::sqrt(junctionSquared)) / 100;
    Require(
        std::abs(corner.Seconds() - expectedCorner) < 1e-9,
        "corner entry exceeded junction deviation");
    const auto slow = EstimatePrintTime(layers, machine, profile),
               fast = EstimatePrintTime(layers, machine);
    Require(
        std::get<double>(slow) > std::get<double>(fast), "public estimator ignored acceleration");
    Require(
        std::get<SliceError>(EstimatePrintTime(layers, machine, {0, 100, 100, 0})).code_ ==
            ErrorCode::INVALID_OPTIONS,
        "invalid machine acceleration accepted");
}

/**
 * @brief Tests adaptive layer choices and two independent inset components at a narrow neck.
 */
void TestAdaptiveAndSplit() {
    auto wedge = Box(12.0, 8.0, 1.0);
    for (auto& point : wedge.vertices_) {
        if (point.z > 0) {
            point.z += point.x * 0.17;
        }
    }
    Pipeline adaptive;
    adaptive.options_.cusp_tolerance_     = 0.06;
    adaptive.options_.generate_toolpaths_ = false;
    const auto detailed                   = Layers(Slice(wedge.View(), adaptive));
    adaptive.options_.cusp_tolerance_     = 0;
    const auto fixed                      = Layers(Slice(wedge.View(), adaptive));
    Require(
        detailed.size() > fixed.size() && detailed.back().top_z_ == fixed.back().top_z_,
        "adaptive layers did not refine a shallow ramp");

    const std::array<glm::dvec2, 12> outline{
        {{0, 0},
         {4, 0},
         {4, 1.8},
         {8, 1.8},
         {8, 0},
         {12, 0},
         {12, 4},
         {8, 4},
         {8, 2.2},
         {4, 2.2},
         {4, 4},
         {0, 4}}
    };
    const std::array<std::array<std::uint32_t, 3>, 10> faces{
        {{0, 1, 2},
         {0, 2, 9},
         {0, 9, 10},
         {0, 10, 11},
         {2, 3, 8},
         {2, 8, 9},
         {3, 4, 5},
         {3, 5, 8},
         {5, 6, 8},
         {6, 7, 8}}
    };
    const auto neck   = Prism(outline, faces, 1.0);
    auto       layers = Layers(Slice(neck.View()));
    for (const auto& layer : layers) {
        const auto walls =
            std::count_if(layer.paths_.begin(), layer.paths_.end(), [](const auto& path) {
                return path.role_ == PathRole::OUTER_WALL && path.closed_;
            });
        Require(walls == 2, "offset narrow neck did not split cleanly into two walls");
        Require(
            std::any_of(
                layer.paths_.begin(),
                layer.paths_.end(),
                [](const auto& path) { return path.role_ == PathRole::THIN_WALL; }),
            "narrow connecting neck lost its extrusion");
    }
}

/**
 * @brief Runs direct triangles and indexed mesh data through both public entry points.
 */
void TestMeshAndGcode() {
    const auto            model = Box(14, 10, 2);
    std::vector<Triangle> faces;
    for (const auto& triangle : model.triangles_) {
        faces.push_back({
            {model.vertices_[triangle[0]],
             model.vertices_[triangle[1]],
             model.vertices_[triangle[2]]}
        });
    }
    const auto direct = Layers(Slice(faces));
    Require(direct.size() == 10 && direct.front().paths_[0].closed_, "direct face input failed");
    std::ostringstream output;
    const auto         error = SliceToGcode(faces, output);
    Require(error.code_ == ErrorCode::NONE, error.message_);
    const auto gcode = output.str();
    Require(
        gcode.find("\nM83\n") != std::string::npos && gcode.find("\nG1 X") != std::string::npos &&
            gcode.find("\nM104 S0\n") != std::string::npos,
        "missing extrusion, modal setup, or shutdown");

    const auto   layers = Layers(Slice(model.View()));
    GcodeOptions tiny;
    tiny.build_size_ = {5.0, 5.0, 5.0};
    std::ostringstream rejected;
    Require(
        WriteGcode(rejected, layers, tiny).code_ == ErrorCode::INVALID_OPTIONS &&
            rejected.str().empty(),
        "invalid placement wrote part of a G-code stream");
}

/**
 * @brief Rejects incomplete layers before emitting any machine instructions.
 */
void TestPrintReadiness() {
    const auto            model  = Box(14, 10, 2);
    const auto            valid  = Layers(Slice(model.View()));
    constexpr std::size_t kLayer = 2;
    const auto expectRejected    = [&](const std::vector<Layer>& layers, std::string_view message) {
        std::ostringstream output;
        output << "existing content";
        const auto error     = WriteGcode(output, layers);
        const auto preflight = ValidateGcodePlan(layers);
        Require(
            error.code_ == ErrorCode::INCOMPLETE_TOOLPATH && error.index_ == kLayer &&
                preflight.code_ == error.code_ && preflight.index_ == error.index_ &&
                output.str() == "existing content",
            message);
    };

    auto missing = valid;
    missing[kLayer].paths_.clear();
    expectRejected(missing, "export accepted a model layer with missing extrusion");

    auto supportOnly = valid;
    for (auto& path : supportOnly[kLayer].paths_) {
        path.role_ = PathRole::SUPPORT;
    }
    expectRejected(supportOnly, "support extrusion was counted as model coverage");

    auto unresolved                          = valid;
    unresolved[kLayer].has_unresolved_walls_ = true;
    expectRejected(unresolved, "export accepted a layer with unresolved walls");

    auto collapsed           = valid;
    collapsed[kLayer].paths_ = {
        {{{1.0, 1.0}, {1.0, 1.0}}, PathRole::OUTER_WALL, 0.45, false}
    };
    expectRejected(collapsed, "export accepted a path without any emitted extrusion");

    auto missingBead = valid;
    missingBead[1].paths_.push_back({
        {{2.0, 2.0}, {2.000009, 2.0}, {2.0, 4.0}},
        PathRole::SUPPORT, 0.45, false
    });
    const glm::dvec2 tip(2.225005, 2.0);
    missingBead[kLayer].support_contacts_.push_back(
        {glm::dvec3(tip, missingBead[kLayer].bottom_z_), tip, 1});
    expectRejected(
        missingBead, "export credited a support segment shorter than its emission limit");

    auto airGap = valid;
    airGap[kLayer].contours_.clear();
    airGap[kLayer].paths_.clear();
    expectRejected(airGap, "export accepted extrusion above a completely empty layer");

    auto supportedStart = valid;
    supportedStart.front().contours_.clear();
    for (auto& path : supportedStart.front().paths_) {
        path.role_ = PathRole::SUPPORT;
    }
    Layer trailing;
    trailing.bottom_z_ = supportedStart.back().top_z_;
    trailing.top_z_    = trailing.bottom_z_ + 0.2;
    supportedStart.push_back(std::move(trailing));
    std::ostringstream output;
    Require(
        ValidateGcodePlan(supportedStart).code_ == ErrorCode::NONE &&
            WriteGcode(output, supportedStart).code_ == ErrorCode::NONE &&
            output.str().find("G1 X") != std::string::npos,
        "export rejected a valid support-only base or an empty trailing section");
}

}

}

/**
 * @brief Runs the slicer regression suite.
 * @return Process result for the test runner.
 */
int main() {
    using namespace XOS::PrinterSlicer::Tests;
    try {
        TestBox();
        TestRoundedHeight();
        TestHoleAndWorkers();
        TestThinWall();
        TestCurvedThinWall();
        TestMixedThinIslands();
        TestHatchTravel();
        TestShortLayerCooling();
        TestEnclosedRetraction();
        TestOptimalHatchWindow();
        TestChain();
        TestErrors();
        if (XOS::PrinterSlicer::IsSupportPhysicsAvailable()) {
            TestTreeSectionSizing();
        }
        TestSupports();
        TestBridge();
        TestSharedRoof();
        TestFinishingAndMotion();
        TestAdaptiveAndSplit();
        TestMeshAndGcode();
        TestPrintReadiness();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
