/**
 * @file
 * @brief Checks calibrated tubular supports against virtual work and emitted toolpaths.
 */

#include "fixtures.h"
#include "components/printer-slicer/gcode.h"
#include "components/printer-slicer/physics/tree-load-path.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>

#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Tests {

namespace {

/**
 * @brief Rejects any regression with its failed invariant.
 * @param condition Condition under test.
 * @param message Failure description.
 * @throws std::runtime_error When the condition is false.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Calculates the exact second moment of the reference annulus.
 * @param outer Outer radius in mm.
 * @return Inertia in mm to the fourth power for the 0.45 mm reference bead.
 */
[[nodiscard]] double Inertia(double outer) {
    return std::numbers::pi * (std::pow(outer, 4) - std::pow(outer - 0.45, 4)) / 4.0;
}

/**
 * @brief Checks an uneven fork with eccentric tips and an independent short root.
 * @details This synthetic beam graph isolates load transfer from geometric routing.
 */
void TestFork() {
    std::array<Layer, 3>        layers;
    const std::array<double, 4> levels{0.0, 0.20, 0.37, 0.61};
    for (std::size_t i = 0; i < layers.size(); ++i) {
        layers[i].bottom_z_ = levels[i];
        layers[i].top_z_    = levels[i + 1];
    }
    std::vector<std::vector<Detail::SupportBranch>> tree{
        {{{0.0, 0.0}, 0.54}, {{5.0, 0.0}, 0.54}},
        {{{-0.1, 0.0}, 0.54, 0}, {{0.1, 0.0}, 0.54, 0}},
        {{{0.1, 0.0}, 0.54, 1}}
    };
    for (auto& level : tree) {
        for (auto& section : level) {
            section.anchored_ = true;
        }
    }
    tree[0][1].tip_count_ = 1;
    tree[1][0].tip_count_ = tree[2][0].tip_count_ = 1;
    tree[1][0].tip_offset_ = tree[2][0].tip_offset_ = 0.04;
    SupportMechanics load{800.0, 8.0, 0.1, 0.015};
    load.maximum_radius_mm_ = 0.8;

    /*
     * Integrate M times the unit-load moment on the longer arm. Simpson's rule is
     * exact here because both moments are linear along each section. Coordinate x
     * is the distance below its upper end. Both inclined arms load the shared base.
     */
    const auto integral = [](double length, auto work) {
        return length * (work(0.0) + 4.0 * work(0.5 * length) + work(length)) / 6.0;
    };
    const double incline = std::hypot(0.17, 0.1);
    const double base    = integral(0.2, [&](double x) {
        return (0.015 * (2 * (x + incline) + 0.24) + 2 * 0.1 * 0.14) * (x + incline + 0.24);
    });
    const double arm     = integral(incline, [&](double x) {
        return (0.015 * (x + 0.24) + 0.1 * (0.04 + 0.1 * x / incline)) * (x + 0.24);
    });
    const double end     = integral(0.24, [](double x) { return (0.015 * x + 0.1 * 0.04) * x; });
    const auto   displacement = [&](double root, double middle, double tip) {
        return 2.0 / 800.0 * (base / Inertia(root) + arm / Inertia(middle) + end / Inertia(tip));
    };
    const double minimum = displacement(0.8, 0.8, 0.8);
    const auto   solve   = [&](double limit, StopToken stop = {}) {
        load.maximum_tip_deflection_mm_ = limit;
        return Detail::SizeLoadedTree(layers, load, 0.45, stop, tree).code_;
    };

    /*
     * Reject the impossible limit without publishing partial results. A repeated
     * solve must reuse the original tip counts even after trying other constraints.
     */
    Check(
        solve(minimum * 0.99999) == ErrorCode::SUPPORT_STABILITY_FAILED &&
            tree[0][0].radius_ == 0.54,
        "fork accepted an impossible displacement");
    for (const double ratio : {1.00001, 1.8, 1.00001}) {
        const double limit = minimum * ratio;
        Check(solve(limit) == ErrorCode::NONE, "feasible fork was rejected");
        const double measured =
            displacement(tree[0][0].radius_, tree[1][1].radius_, tree[2][0].radius_);
        Check(
            measured <= limit && measured >= minimum - 1e-14,
            "fork ignored shared rotation, lateral drift or offset loading");
        Check(
            tree[0][1].radius_ == 0.54 && tree[0][0].tip_count_ == 0,
            "fork changed another stem or mutated the sampled loads");
    }
    StopSource stop;
    stop.request_stop();
    Check(
        solve(minimum, stop.get_token()) == ErrorCode::CANCELLED, "tree cancellation was ignored");
    tree[2][0].parent_ = 100;
    Check(solve(1.0) == ErrorCode::SUPPORT_STABILITY_FAILED, "disconnected tip was accepted");
}

/**
 * @brief Exercises exact reuse and ensures small differences in adjacent roots remain local.
 */
void TestRepeatedRoots() {
    std::array<Layer, 1> layers;
    layers.front().top_z_ = 0.2;
    std::vector<std::vector<Detail::SupportBranch>> tree(1);
    for (int i = 0; i < 4; ++i) {
        auto& stem      = tree.front().emplace_back(glm::dvec2(i * 4.0, 0.0), 0.54);
        stem.anchored_  = true;
        stem.tip_count_ = 1;
    }
    auto& roots          = tree.front();
    roots[2].tip_count_  = 2;
    roots[3].tip_count_  = 2;
    roots[3].tip_offset_ = 0.01;
    SupportMechanics load{800.0, 8.0, 0.1, 0.015};
    load.maximum_tip_deflection_mm_ = 0.03 * std::pow(0.2, 3) / (3.0 * 800.0 * Inertia(0.65));
    const auto solve = [&]() { return Detail::SizeLoadedTree(layers, load, 0.45, {}, tree).code_; };
    Check(
        solve() == ErrorCode::NONE && std::abs(roots[0].radius_ - 0.65) < 1e-6 &&
            roots[1].radius_ == roots[0].radius_ && roots[2].radius_ > roots[1].radius_ &&
            roots[3].radius_ > roots[2].radius_,
        "adjacent roots shared different loads");

    /*
     * The second root now differs only in available clearance. The failed solve
     * must leave the previously committed profile intact, including the first root.
     */
    roots[1].radius_limit_ = 0.64;
    roots[0].radius_       = 0.54;
    Check(
        solve() == ErrorCode::SUPPORT_STABILITY_FAILED && roots[0].radius_ == 0.54,
        "reused a blocked root or partially published a failed solve");
}

/**
 * @brief Independently verifies all nine straight tubes from their printed wall coordinates.
 * @param layers Emitted paths for the tall cantilever.
 * @param load Applied load and displacement constraints.
 * @return Greatest calculated tip displacement in millimeters.
 */
[[nodiscard]] double CheckStems(std::span<const Layer> layers, const SupportMechanics& load) {
    std::array<double, 9>     displacement{}, previous{};
    std::array<glm::dvec2, 9> centers{};
    std::size_t               supported = 0;
    for (const auto& layer : layers) {
        std::array<double, 9> radii{};
        std::size_t           count = 0;
        for (const auto& path : layer.SupportPaths()) {
            Check(
                count < centers.size() && path.closed_ && path.points_.size() >= 12,
                "unexpected tree wall");
            glm::dvec2 center(0.0);
            for (const auto point : path.points_) {
                center += point;
            }
            center /= static_cast<double>(path.points_.size());
            const double radius = glm::length(path.points_.front() - center) + 0.5 * path.width_;
            Check(
                center.x - radius >= 3.35 - 1e-8 && radius <= load.maximum_radius_mm_ + 1e-8,
                "a tube violated model clearance or the radius cap");
            if (supported > 0) {
                Check(
                    glm::length(centers[count] - center) < 1e-8 &&
                        std::abs(previous[count] - radius) <= 0.85 * path.width_ + 1e-8,
                    "stem lost its vertical attachment");
            }
            for (std::size_t j = 0; j < count; ++j) {
                Check(
                    glm::length(centers[j] - center) >= radii[j] + radius - 1e-8,
                    "two solved support walls intersect");
            }

            /*
             * The 30 mm roof and 0.2 mm gap fix the free end. Integrate F(L-z)^2/EI
             * independently of the production rotation and displacement recurrence.
             */
            const double integral =
                (std::pow(29.8 - layer.bottom_z_, 3) - std::pow(29.8 - layer.top_z_, 3)) / 3.0;
            displacement[count] += 0.03 * integral / (800.0 * Inertia(radius));
            centers[count] = center;
            radii[count++] = radius;
        }
        if (layer.top_z_ <= 29.8 + 1e-8) {
            Check(count == 9, "missing support at a loaded contact");
            ++supported;
            previous = radii;
        } else {
            Check(count == 0, "tree crossed the roof separation");
        }
    }
    const double worst = std::ranges::max(displacement);
    Check(
        supported == 149 && worst <= *load.maximum_tip_deflection_mm_,
        "exported support exceeds its displacement limit");
    return worst;
}

/**
 * @brief Tests both sides of the exact cantilever boundary and clearance-limited reinforcement.
 * @param directory Optional destination for independent G-code replay.
 */
void TestCantilever(const std::filesystem::path& directory) {
    const std::array<glm::dvec2, 6> outline{
        {{0, 0}, {3, 0}, {3, 30}, {14, 30}, {14, 32}, {0, 32}}
    };
    const std::array<std::array<std::uint32_t, 3>, 4> cap{
        {{0, 1, 2}, {0, 2, 5}, {2, 3, 4}, {2, 4, 5}}
    };
    auto model = Prism(outline, cap, 10.0);
    for (auto& point : model.vertices_) {
        std::swap(point.y, point.z);
    }
    for (auto& face : model.triangles_) {
        std::swap(face[1], face[2]);
    }
    Pipeline pipeline;
    auto     profile   = SupportProfile::Automatic();
    profile.pattern_   = SupportPattern::TREE;
    profile.density_   = 0.12;
    profile.mechanics_ = SupportMechanics{800.0, 8.0, 0.1, 0.015};
    auto&      load    = *profile.mechanics_;
    const auto check   = [&](double limit, bool feasible, const char* name = nullptr) {
        load.maximum_tip_deflection_mm_ = limit;
        pipeline.SetSupportProfile(profile);
        if (!feasible) {
            std::ostringstream out;
            const auto         error = SliceToGcode(model.View(), out, pipeline);
            Check(
                error.code_ == ErrorCode::SUPPORT_STABILITY_FAILED && out.str().empty(),
                "infeasible tree produced machine instructions");
            return;
        }
        const auto result = Slice(model.View(), pipeline);
        if (const auto* error = std::get_if<SliceError>(&result)) {
            throw std::runtime_error(
                std::string(error->message_) + " @" + std::to_string(error->index_));
        }
        const auto&  layers = std::get<std::vector<Layer>>(result);
        const double worst  = CheckStems(layers, load);
        if (!name) {
            return;
        }
        const auto   material = MeasureSupportMaterial(layers);
        const double volume   = std::get<SupportMaterial>(material).volume_mm3_;
        const double time     = std::get<double>(EstimatePrintTime(layers));

        /*
         * The previous revision used 458.132 mm³ and 905.536 seconds at 0.438522 mm
         * actual displacement. The matched case tightens the limit to 0.438500 mm.
         */
        if (limit == 0.4385) {
            Check(volume < 458.13 && time < 905.53, "stiffness-matched tree regressed");
        }
        if (!directory.empty()) {
            std::ofstream file(directory / (std::string(name) + ".gcode"));
            const auto    status = WriteGcode(file, layers);
            file.close();
            Check(status.code_ == ErrorCode::NONE && file.good(), "tree G-code export failed");
            std::cout << std::setprecision(12) << "case=" << name << " support_mm3=" << volume
                      << " motion_s=" << time << " worst_mm=" << worst << " limit_mm=" << limit
                      << '\n';
        }
    };

    /*
     * Full-radius straight tubes attain the analytic minimum. A second case has
     * spare radius but leaves insufficient space between the last two rows.
     */
    for (const double radius : {1.0, 1.1, 1.2, 1.3, 1.4, 1.5}) {
        load.maximum_radius_mm_ = radius;
        const double minimum    = 0.03 * std::pow(29.8, 3) / (3.0 * 800.0 * Inertia(radius));
        check(minimum * 0.9999, false);
        check(minimum * 1.0001, true);
    }
    load.maximum_radius_mm_ = 1.4;
    check(0.16, true);
    check(0.2, true);
    check(0.3, true);
    check(0.4385, true, "tree-matched");
    check(0.5, true, "tree-nominal");
    load.maximum_radius_mm_ = 2.2;
    check(0.1, true, "tree-tight");
    check(0.09, false);
}

}

}

/**
 * @brief Runs the optional beam solver regressions and exports replay jobs on request.
 * @param argc Argument count.
 * @param argv Optional output directory for G-code.
 * @return Zero on success, including verified rejection in a geometry-only build.
 */
int main(int argc, char** argv) {
    using namespace XOS::PrinterSlicer;
    using namespace XOS::PrinterSlicer::Tests;
    try {
        if (!IsSupportPhysicsAvailable()) {
            const SupportMechanics                          load{800.0, 8.0, 0.1, 0.015};
            std::vector<std::vector<Detail::SupportBranch>> tree;
            const auto status = Detail::SizeLoadedTree({}, load, 0.45, {}, tree);
            Check(
                status.code_ == ErrorCode::PHYSICS_UNAVAILABLE && tree.empty(),
                "geometry-only build accepted a mechanical solve");
            return 0;
        }
        TestFork();
        TestRepeatedRoots();
        TestCantilever(argc > 1 ? argv[1] : "");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
