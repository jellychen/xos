/**
 * @file
 * @brief Checks regional support selection, deposited contact coverage, loading and export.
 */

#include "fixtures.h"
#include "write-stl.h"
#include "components/printer-slicer/gcode.h"
#include "components/printer-slicer/geometry/segment-distance.h"
#include "components/printer-slicer/passes/supports/support-footprint.h"
#include "components/printer-slicer/passes/supports/support-route.h"
#include "components/printer-slicer/passes/supports/support-taper.h"
#include "components/printer-slicer/passes/supports/surface-contacts.h"

#include <algorithm>
#include <chrono>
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
 * @brief Fails a regression with the violated invariant.
 * @param success Checked condition.
 * @param message Failure detail.
 */
void Check(bool success, std::string_view message) {
    if (!success) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Builds one connected bracket with a broad platform and a thin cantilevered finger.
 * @param lip Thickness of the narrow finger along Y, in millimeters.
 * @param shelf Include a lower ledge between the two upper overhangs.
 * @return Closed indexed triangle mesh with both roof regions on the same layer.
 */
Fixture Bracket(double lip = 2.0, bool shelf = false) {
    const std::array<double, 3> xs{0, 3, 14};
    const std::array<double, 4> ys{0, 8, 12, 12 + lip};
    const std::array<double, 4> zs{0, 3, 6, 8};
    const auto                  filled = [shelf](int x, int y, int z) {
        return x >= 0 && x < 2 && y >= 0 && y < 3 && z >= 0 && z < 3 &&
               (x == 0 || (z == 2 && y != 1) || (shelf && z == 0 && y == 1));
    };
    Fixture model;
    // Emit only exposed faces. The supporting spine connects the two cantilevers in the mesh.
    for (int x = 0; x < 2; ++x) {
        for (int y = 0; y < 3; ++y) {
            for (int z = 0; z < 3; ++z) {
                if (!filled(x, y, z)) {
                    continue;
                }
                const auto offset = static_cast<std::uint32_t>(model.vertices_.size());
                for (unsigned corner = 0; corner < 8; ++corner) {
                    model.vertices_.emplace_back(
                        xs[x + (corner & 1)], ys[y + ((corner >> 1) & 1)], zs[z + (corner >> 2)]);
                }
                const auto face = [&](int dx, int dy, int dz, std::array<unsigned, 4> v) {
                    if (!filled(x + dx, y + dy, z + dz)) {
                        Quad(model, offset + v[0], offset + v[1], offset + v[2], offset + v[3]);
                    }
                };
                face(-1, 0, 0, {0, 4, 6, 2});
                face(1, 0, 0, {1, 3, 7, 5});
                face(0, -1, 0, {0, 1, 5, 4});
                face(0, 1, 0, {2, 6, 7, 3});
                face(0, 0, -1, {0, 2, 3, 1});
                face(0, 0, 1, {4, 5, 7, 6});
            }
        }
    }
    return model;
}

/**
 * @brief Requires a successful slice and reports structured routing failures with their layer.
 * @param model Input triangular fixture.
 * @param pipeline Process profile.
 * @return Complete layers passing G-code preflight.
 */
std::vector<Layer> SliceFixture(const Fixture& model, const Pipeline& pipeline) {
    auto result = Slice(model.View(), pipeline);
    if (const auto* error = std::get_if<SliceError>(&result)) {
        throw std::runtime_error(
            std::string(error->message_) + " @" + std::to_string(error->index_));
    }
    auto       layers = std::get<std::vector<Layer>>(std::move(result));
    const auto status = ValidateGcodePlan(layers);
    Check(status.code_ == ErrorCode::NONE, status.message_);
    return layers;
}

/**
 * @brief Measures centerline distance from an arbitrary point to the nearest deposited support.
 * @param layer Deposition layer to inspect.
 * @param point Point in input coordinates.
 * @return Minimum distance minus half bead width, or infinity for an empty support layer.
 */
double SupportClearance(const Layer& layer, glm::dvec2 point) {
    double result = std::numeric_limits<double>::infinity();
    for (const auto& path : layer.paths_) {
        if (path.support_form_ == SupportForm::NONE) {
            continue;
        }
        for (std::size_t j = 0; j < path.SegmentCount(); ++j) {
            const auto   a     = path.points_[j];
            const auto   delta = path.points_[(j + 1) % path.points_.size()] - a;
            const double t =
                glm::clamp(glm::dot(point - a, delta) / glm::dot(delta, delta), 0.0, 1.0);
            result =
                std::min(result, glm::length(point - a - t * delta) - 0.5 * path.SegmentWidth(j));
        }
    }
    return result;
}

/**
 * @brief Exercises support clearance where a fourth contact appears between bridge piers.
 * @param sweep Emit all 0.001 mm increments, or check the transition boundaries only.
 */
void TestBridgeClearance(bool sweep) {
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    pipeline.options_.workers_ = 1;
    constexpr std::array<std::array<std::uint32_t, 3>, 6> kCap{
        {{0, 1, 2}, {0, 2, 7}, {2, 3, 7}, {3, 6, 7}, {3, 4, 5}, {3, 5, 6}}
    };
    if (sweep) {
        std::cout << "span_mm,depth_mm,stage,code,index,contacts,support_mm3\n";
    }
    for (double depth : {4.0, 7.0, 9.0}) {
        for (int microns = 5500; microns <= 6100; ++microns) {
            if (!sweep && microns != 5800 && microns != 5801 && microns != 5840 &&
                microns != 5842 && microns != 5843) {
                continue;
            }
            const double                    span = microns * 0.001;
            const double                    w    = span + 4.8;
            const std::array<glm::dvec2, 8> shape{
                {{0, 0}, {2.4, 0}, {2.4, 3}, {w - 2.4, 3}, {w - 2.4, 0}, {w, 0}, {w, 4}, {0, 4}}
            };
            auto mesh = Prism(shape, kCap, depth);
            for (auto& p : mesh.vertices_) {
                std::swap(p.y, p.z);
                p = glm::dvec3(glm::vec3(p));
            }
            for (auto& face : mesh.triangles_) {
                std::swap(face[1], face[2]);
            }
            auto result = Slice(mesh.View(), pipeline);
            if (sweep) {
                std::cout << span << ',' << depth << ',';
            }
            if (const auto* failure = std::get_if<SliceError>(&result)) {
                Check(sweep, failure->message_);
                std::cout << "slice," << static_cast<int>(failure->code_) << ',' << failure->index_
                          << ",,\n";
                continue;
            }
            const auto& layers = std::get<std::vector<Layer>>(result);
            Check(!ValidateGcodePlan(layers), "bridge preflight failed");
            std::size_t contacts = 0;
            for (const auto& layer : layers) {
                for (const auto& contact : layer.support_contacts_) {
                    ++contacts;
                    Check(
                        glm::dvec2(contact.sampled_) == contact.position_ &&
                            SupportClearance(layers.at(contact.support_layer_), contact.position_) <
                                1e-8,
                        "bridge contact moved or lacks a deposited bead");
                }
                for (const auto& path : layer.paths_) {
                    if (IsSupport(path.role_)) {
                        const double clearance =
                            pipeline.options_.support_xy_gap_ + path.width_ * 0.5;
                        for (const auto& point : path.points_) {
                            Check(
                                point.x >= mesh.vertices_[1].x + clearance - 1e-8 &&
                                    point.x <= mesh.vertices_[3].x - clearance + 1e-8,
                                "support violates bridge pier clearance");
                        }
                    }
                }
            }
            const std::size_t rows = depth == 4.0 ? 3 : (depth == 7.0 ? 4 : 5);
            Check(contacts == rows * (microns <= 5800 ? 3 : 4), "bridge contact count changed");
            if (sweep) {
                const auto volume = std::get<SupportMaterial>(MeasureSupportMaterial(layers));
                std::cout << "ok,0,," << contacts << ',' << volume.volume_mm3_ << '\n';
            }
        }
    }
}

/**
 * @brief Verifies each real top contact against the actual toolpath below the specified air gap.
 * @param layers Sliced model.
 * @param gap Required support gap.
 * @return Number of independently verified roof contacts.
 */
std::size_t VerifyContacts(const std::vector<Layer>& layers, double gap) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        for (const auto& contact : layers[i].support_contacts_) {
            auto top = i;
            while (top && layers[top].top_z_ > layers[i].bottom_z_ - gap + 1e-9) {
                --top;
            }
            Check(
                SupportClearance(layers[top], contact.position_) < 1e-8,
                "automatic contact has no deposited bead under it");
            ++count;
        }
    }
    return count;
}

/**
 * @brief Integrates actual support extrusion using the exporter bead cross-section.
 * @param layers Slice result.
 * @return Deposited support material in cubic millimeters.
 */
double Material(const std::vector<Layer>& layers) {
    double total = 0.0;
    for (const auto& layer : layers) {
        const double h = layer.top_z_ - layer.bottom_z_;
        for (const auto& path : layer.paths_) {
            if (path.role_ != PathRole::SUPPORT && path.role_ != PathRole::SUPPORT_INTERFACE) {
                continue;
            }
            for (std::size_t i = 0; i < path.SegmentCount(); ++i) {
                const double length =
                    glm::length(path.points_[i] - path.points_[(i + 1) % path.points_.size()]);
                total += length * h * (path.SegmentWidth(i) - h * (1.0 - std::numbers::pi / 4.0));
            }
        }
    }
    return total;
}

/**
 * @brief Checks mixed output, load paths down to the bed, deterministic export, and contact edits.
 * @param directory Optional destination for two G-code files used in independent timing.
 */
void TestMixed(const std::filesystem::path& directory) {
    const auto model = Bracket();
    Pipeline   pipeline;
    pipeline.UseAutomaticSupports();
    const auto layers = SliceFixture(model, pipeline);
    const auto count  = VerifyContacts(layers, pipeline.options_.support_z_gap_);
    bool       mixed  = false;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        bool tree = false, fan = false;
        for (const auto& path : layers[i].paths_) {
            if (path.support_form_ == SupportForm::NONE) {
                continue;
            }
            Check(layers[i].top_z_ <= 5.8000001, "bracket support rises into the roof gap");
            tree |= path.support_form_ == SupportForm::TREE && path.points_.front().y < 8;
            fan |= path.support_form_ == SupportForm::FAN && path.points_.front().y > 12;
            for (int k = 0; k <= 20; ++k) {
                const auto point = path.points_.front() +
                                   (path.points_.back() - path.points_.front()) * (k / 20.0);
                Check(point.x - path.width_ * 0.5 >= 3.35 - 1e-8, "support crosses the model gap");
                if (i) {
                    Check(
                        SupportClearance(layers[i - 1], point) <= path.width_ * 0.35,
                        "unsupported deposited movement between consecutive layers");
                }
            }
        }
        mixed |= tree && fan;
    }
    Check(count >= 16 && mixed, "one connected part did not receive both tree and fan supports");
    auto manual                      = pipeline;
    manual.options_.support_pattern_ = SupportPattern::LINES;
    const auto  ribs                 = SliceFixture(model, manual);
    std::size_t ribContacts          = 0;
    for (const auto& layer : layers) {
        for (const auto& contact : layer.support_contacts_) {
            ribContacts += SupportClearance(ribs[contact.support_layer_], contact.position_) < 1e-8;
        }
    }
    Check(
        ribContacts == count, "material comparison requires both modes to cover the same contacts");
    const double automaticVolume = Material(layers);
    const double ribVolume       = Material(ribs);
    Check(
        automaticVolume > 0.0 && automaticVolume < ribVolume,
        "mixed support did not reduce material");
    std::ostringstream original, serial;
    Check(WriteGcode(original, layers).code_ == ErrorCode::NONE, "mixed export failed");
    pipeline.options_.workers_ = 1;
    Check(
        SliceToGcode(model.View(), serial, pipeline).code_ == ErrorCode::NONE &&
            serial.str() == original.str(),
        "regional selection depends on worker count");
    if (!directory.empty()) {
        Check(WriteStl(directory / "bracket.stl", model), "bracket STL export failed");
        std::ofstream a(directory / "automatic.gcode"), b(directory / "lines.gcode");
        Check(
            WriteGcode(a, layers).code_ == ErrorCode::NONE &&
                WriteGcode(b, ribs).code_ == ErrorCode::NONE,
            "benchmark G-code export failed");
        a.close();
        b.close();
        Check(a && b, "unable to finish bracket G-code files");
    }
    std::cout << "bracket contacts=" << count << " lines_contacts=" << ribContacts
              << " automatic_mm3=" << automaticVolume << " lines_mm3=" << ribVolume << '\n';

    const auto roof = std::find_if(layers.begin(), layers.end(), [](const Layer& layer) {
        return !layer.support_contacts_.empty();
    });
    auto       edit = roof->support_contacts_.at(2);
    edit.position_.y += 0.6;
    pipeline.options_.support_contact_edits_.push_back(edit);
    const auto edited = SliceFixture(model, pipeline);
    Check(
        VerifyContacts(edited, pipeline.options_.support_z_gap_) == count,
        "moving a single contact dropped another contact");
    const auto& editedRoof = edited[static_cast<std::size_t>(roof - layers.begin())];
    Check(editedRoof.support_contacts_.at(2).position_ == edit.position_, "contact move was lost");
    pipeline.SetSupportsEnabled(false);
    const auto disabled = SliceFixture(model, pipeline);
    const auto off      = std::get<SupportMaterial>(MeasureSupportMaterial(disabled));
    Check(
        !pipeline.SupportsEnabled() && off.volume_mm3_ == 0.0 && off.filament_mm_ == 0.0 &&
            std::ranges::all_of(
                disabled,
                [](const Layer& layer) {
                    return layer.support_contacts_.empty() &&
                           std::ranges::none_of(layer.paths_, [](const auto& path) {
                               return IsSupport(path.role_);
                           });
                }),
        "disabling a configured support pass left extrusion or contact metadata");
    pipeline.SetSupportsEnabled(true);
    const auto  enabled     = SliceFixture(model, pipeline);
    const auto& enabledRoof = enabled[static_cast<std::size_t>(roof - layers.begin())];
    const auto  on          = std::get<SupportMaterial>(MeasureSupportMaterial(enabled));
    Check(
        pipeline.SupportsEnabled() &&
            enabledRoof.support_contacts_.at(2).position_ == edit.position_ &&
            std::abs(on.volume_mm3_ - Material(edited)) < 1e-8,
        "re-enabling support lost the original profile or user edit");
    auto       missing = layers;
    const auto head    = edit.support_layer_;
    std::erase_if(missing[head].paths_, [](const Toolpath& path) {
        return path.support_form_ != SupportForm::NONE;
    });
    std::ostringstream noSupport;
    Check(
        WriteGcode(noSupport, missing).code_ == ErrorCode::INCOMPLETE_TOOLPATH &&
            noSupport.str().empty(),
        "export accepted a roof after its support beads were removed");
    pipeline.options_.support_contact_edits_.front().position_.x += 20;
    std::ostringstream rejected;
    Check(
        SliceToGcode(model.View(), rejected, pipeline).code_ == ErrorCode::INVALID_OPTIONS &&
            rejected.str().empty(),
        "an invalid edit exported partial G-code");
    pipeline.options_.support_contact_edits_ = {edit, edit};
    Check(
        std::get<SliceError>(Slice(model.View(), pipeline)).code_ == ErrorCode::INVALID_OPTIONS,
        "duplicate edits for one tip were accepted");
    pipeline.options_.support_contact_edits_.resize(1);
    pipeline.options_.support_contact_edits_.front().position_.y =
        std::numeric_limits<double>::quiet_NaN();
    Check(
        std::get<SliceError>(Slice(model.View(), pipeline)).code_ == ErrorCode::INVALID_OPTIONS,
        "nonfinite contact coordinates were accepted");
}

/**
 * @brief Cross-checks both support roles, a closed variable-width path, and a merged short move.
 */
void TestSupportMaterial() {
    Layer layer;
    layer.top_z_ = 0.2;
    layer.paths_ = {
        {{{2.0, 2.0}, {2.000009, 2.0}, {2.0, 4.0}},PathRole::SUPPORT,0.5, false,{0.25, 0.45}           },
        {     {{5.0, 5.0}, {8.0, 5.0}, {8.0, 9.0}},
         PathRole::SUPPORT_INTERFACE,
         0.5,  true,
         {0.3, 0.4, 0.5}}
    };
    const double correction = 0.2 * (1.0 - std::numbers::pi / 4.0);
    const double expected   = 0.2 * (2.0 * (0.45 - correction) + 3.0 * (0.3 - correction) +
                                   4.0 * (0.4 - correction) + 5.0 * (0.5 - correction));
    GcodeOptions options;
    options.filament_diameter_ = 2.85;
    const auto estimate =
        std::get<SupportMaterial>(MeasureSupportMaterial({&layer, 1}, options.filament_diameter_));
    Check(
        std::abs(estimate.volume_mm3_ - expected) < 1e-12,
        "support material differs from the analytic volume");
    std::ostringstream gcode;
    Check(
        WriteGcode(gcode, {&layer, 1}, options).code_ == ErrorCode::NONE,
        "support sample failed export");
    std::istringstream lines(gcode.str());
    std::string        line;
    double             printed = 0.0;
    while (std::getline(lines, line)) {
        const auto e = line.find(" E");
        if (line.starts_with("G1 X") && e != std::string::npos) {
            printed += std::stod(line.substr(e + 2));
        }
    }
    Check(
        std::abs(printed - estimate.filament_mm_) < 2e-7,
        "material estimate disagrees with emitted G-code");
    layer.paths_.push_back({
        {{1.0, 1.0}, {2.0, 3.0}},
        PathRole::SOLID_FILL, 0.45, false
    });
    Check(
        std::get<SupportMaterial>(MeasureSupportMaterial({&layer, 1}, 2.85)).volume_mm3_ ==
            estimate.volume_mm3_,
        "model paths were counted as support material");
    Check(
        std::get<SliceError>(MeasureSupportMaterial({&layer, 1}, 0)).code_ ==
            ErrorCode::INVALID_OPTIONS,
        "material estimate accepted an invalid filament diameter");
    layer.paths_[1].segment_widths_.pop_back();
    const auto malformed = std::get<SliceError>(MeasureSupportMaterial({&layer, 1}));
    Check(
        malformed.code_ == ErrorCode::INVALID_TOOLPATH && malformed.index_ == 0,
        "material estimate accepted missing interface width metadata");
}

/**
 * @brief Exports actual support beads and roof contacts as independently readable JSON lines.
 * @param file Preview data destination.
 * @param layers Sliced layers in original XY and bed-relative Z.
 */
void WriteSupportPreview(const std::filesystem::path& file, std::span<const Layer> layers) {
    std::ofstream output(file);
    output << std::setprecision(15);
    constexpr std::array<std::string_view, 6> kNames{
        "none", "rib", "grid", "tree", "fan", "gusset"};
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const auto& layer = layers[i];
        for (const auto& path : layer.paths_) {
            if (path.support_form_ == SupportForm::NONE) {
                continue;
            }
            for (std::size_t j = 0; j < path.SegmentCount(); ++j) {
                const auto a = path.points_[j], b = path.points_[(j + 1) % path.points_.size()];
                output << "{\"layer\":" << i << ",\"form\":\""
                       << kNames.at(static_cast<std::size_t>(path.support_form_))
                       << "\",\"bottom_z_mm\":" << layer.bottom_z_
                       << ",\"top_z_mm\":" << layer.top_z_
                       << ",\"width_mm\":" << path.SegmentWidth(j) << ",\"xy_mm\":[[" << a.x << ','
                       << a.y << "],[" << b.x << ',' << b.y << "]]}\n";
            }
        }
        for (const auto& tip : layer.support_contacts_) {
            output << "{\"layer\":" << i << ",\"support_layer\":" << tip.support_layer_
                   << ",\"underside_z_mm\":" << tip.sampled_.z << ",\"contact_xy_mm\":["
                   << tip.position_.x << ',' << tip.position_.y << "]}\n";
        }
    }
    output.close();
    Check(static_cast<bool>(output), "support preview export failed");
}

/**
 * @brief Tests concurrent regional shapes, narrow feature sampling, adaptive beads, and placement.
 * @param directory Optional destination for the reproducible mixed model, paths, and contacts.
 */
void TestRegionsAndScale(const std::filesystem::path& directory) {
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    pipeline.options_.support_placement_ = SupportPlacement::EVERYWHERE;
    const auto  model                    = Bracket(2.0, true);
    const auto  bracket                  = SliceFixture(model, pipeline);
    std::size_t shared                   = 0;
    for (const auto& layer : bracket) {
        bool tree = false, fan = false, gusset = false;
        for (std::size_t i = 0; i < layer.paths_.size(); ++i) {
            const auto& path = layer.paths_[i];
            if (path.support_form_ == SupportForm::NONE) {
                continue;
            }
            tree |= path.support_form_ == SupportForm::TREE;
            fan |= path.support_form_ == SupportForm::FAN;
            gusset |= path.support_form_ == SupportForm::GUSSET;
            for (std::size_t j = i + 1; j < layer.paths_.size(); ++j) {
                const auto& other = layer.paths_[j];
                if (other.support_form_ == SupportForm::NONE ||
                    other.support_form_ == path.support_form_) {
                    continue;
                }
                const double distance = 0.5 * (path.width_ + other.width_) - 1e-7;
                Check(
                    Detail::SegmentDistanceSquared(
                        path.points_.front(),
                        path.points_.back(),
                        other.points_.front(),
                        other.points_.back()) >= distance * distance,
                    "competing support structures intersect on a layer");
            }
        }
        shared += tree && fan && gusset;
    }
    const auto contacts = VerifyContacts(bracket, pipeline.options_.support_z_gap_);
    Check(shared > 0 && contacts >= 16, "no layer combined tree, fan and gusset on one bracket");
    std::cout << "shelved bracket three_form_layers=" << shared << " contacts=" << contacts << '\n';
    if (!directory.empty()) {
        Check(WriteStl(directory / "shelved.stl", model), "shelved bracket STL export failed");
        std::ofstream output(directory / "shelved.gcode");
        Check(WriteGcode(output, bracket).code_ == ErrorCode::NONE, "shelved G-code export failed");
        output.close();
        Check(static_cast<bool>(output), "unable to finish shelved G-code file");
        WriteSupportPreview(directory / "shelved-supports.ndjson", bracket);
    }

    auto narrow = Bracket(0.6);
    for (auto& point : narrow.vertices_) {
        point = {820.0 - point.y, point.x - 216.0, point.z + 44.0};
    }
    pipeline.options_.first_layer_height_ = 0.30;
    const auto  rotated                   = SliceFixture(narrow, pipeline);
    std::size_t fragile                   = 0;
    for (const auto& layer : rotated) {
        for (const auto& site : layer.support_contacts_) {
            fragile += 820.0 - site.position_.x > 12.0;
        }
        for (const auto& path : layer.paths_) {
            if (path.support_form_ != SupportForm::NONE) {
                Check(
                    path.width_ >= layer.top_z_ - layer.bottom_z_ &&
                        path.width_ <= pipeline.options_.line_width_ + 1e-9,
                    "adaptive support width is outside printable bounds");
            }
        }
    }
    Check(
        fragile > 0 && VerifyContacts(rotated, 0.20) >= fragile,
        "narrow connected finger between regular scan rows was skipped");
}

/**
 * @brief Verifies that rotating either overhang about Z preserves contacts and material.
 */
void TestOrientation() {
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    for (const double lip : {0.6, 2.0}) {
        const auto   reference = SliceFixture(Bracket(lip), pipeline);
        const auto   contacts  = VerifyContacts(reference, pipeline.options_.support_z_gap_);
        const double volume    = Material(reference);
        for (const double degrees : {5.0, 21.0, 45.0, 67.0, 90.0}) {
            auto             model = Bracket(lip);
            const double     angle = degrees * std::numbers::pi / 180.0;
            const glm::dvec2 tangent{std::cos(angle), std::sin(angle)};
            for (auto& p : model.vertices_) {
                const auto xy = glm::dvec2(11, 23) + tangent * p.x + Detail::Left(tangent) * p.y;
                p             = {xy, p.z};
            }
            const auto layers = SliceFixture(model, pipeline);
            Check(
                VerifyContacts(layers, pipeline.options_.support_z_gap_) == contacts &&
                    std::abs(Material(layers) - volume) < 1e-7,
                "support coverage or volume depends on bed-axis alignment");
        }
    }
}

/**
 * @brief Checks the complete analytical contact grid of the bracket's two rectangular roofs.
 * @param layers Planned deposition.
 * @param lip Depth of the narrow roof in millimeters.
 * @param pipeline Profile used to sample the bracket.
 */
void VerifyBracketGrid(const std::vector<Layer>& layers, double lip, const Pipeline& pipeline) {
    const auto roof = std::find_if(layers.begin(), layers.end(), [](const Layer& layer) {
        return !layer.support_contacts_.empty();
    });
    Check(roof != layers.end() && roof != layers.begin(), "missing bracket roof");
    const auto&  sites    = roof->support_contacts_;
    const double spacing  = pipeline.options_.line_width_ / pipeline.options_.support_density_;
    const double left     = 3.0 + roof->sample_z_ - std::prev(roof)->sample_z_;
    const auto   columns  = static_cast<std::size_t>(std::ceil((14.0 - left) / spacing - 1e-12));
    std::size_t  expected = 0;
    for (const auto region : {
             glm::dvec2{ 0.0, 8.0},
             glm::dvec2{12.0, lip}
    }) {
        const auto rows = static_cast<std::size_t>(std::ceil(region.y / spacing - 1e-12));
        for (std::size_t j = 0; j < rows; ++j) {
            for (std::size_t i = 0; i < columns; ++i) {
                const glm::dvec2 point{
                    left + (i + 0.5) * (14.0 - left) / columns,
                    region.x + (j + 0.5) * region.y / rows};
                Check(
                    std::any_of(
                        sites.begin(),
                        sites.end(),
                        [&](const auto& site) {
                            return glm::length(point - site.position_) < 1e-7;
                        }),
                    "regional routing lost or displaced a prescribed contact");
                ++expected;
            }
        }
    }
    Check(
        expected == VerifyContacts(layers, pipeline.options_.support_z_gap_),
        "unexpected bracket contact or missing roof bead");
}

/**
 * @brief Checks that all extruded supports clear the known rectangular obstacle.
 * @param a First endpoint of a support bead.
 * @param b Last endpoint of a support bead.
 * @param low Lower XY bound of the obstacle.
 * @param high Upper XY bound of the obstacle.
 * @param clearance Required centerline separation including the bead radius.
 */
void VerifyRectangleGap(
    glm::dvec2 a,
    glm::dvec2 b,
    glm::dvec2 low,
    glm::dvec2 high,
    double     clearance) {
    const std::array<glm::dvec2, 4> corners{
        low, glm::dvec2{high.x,  low.y},
         high, glm::dvec2{ low.x, high.y}
    };
    Check(
        !(glm::all(glm::greaterThanEqual(a, low)) && glm::all(glm::lessThanEqual(a, high))),
        "support lies inside the bracket");
    for (std::size_t side = 0; side < corners.size(); ++side) {
        const double squared = Detail::SegmentDistanceSquared(
            a, b, corners[side], corners[(side + 1) % corners.size()]);
        Check(
            squared >= (clearance - 1e-8) * (clearance - 1e-8),
            "support crosses the model clearance");
    }
}

/**
 * @brief Exercises joint row routing across height, resolution, footing, and roof width.
 */
void TestTallBrackets() {
    for (const bool shelf : {false, true}) {
        for (const double lip : {0.6, 1.0, 2.0, 3.0}) {
            for (const double scale : {1.0, 2.0, 3.0, 5.0}) {
                auto model = Bracket(lip, shelf);
                for (auto& vertex : model.vertices_) {
                    vertex.z *= scale;
                }
                Pipeline pipeline;
                pipeline.UseAutomaticSupports();
                if (shelf) {
                    pipeline.options_.support_placement_ = SupportPlacement::EVERYWHERE;
                }
                for (const double height : {0.16, 0.20, 0.28}) {
                    pipeline.options_.layer_height_ = height;
                    const auto layers               = SliceFixture(model, pipeline);
                    VerifyBracketGrid(layers, lip, pipeline);
                    for (const auto& layer : layers) {
                        for (const auto& path : layer.paths_) {
                            if (!IsSupport(path.role_)) {
                                continue;
                            }
                            const auto   a = path.points_.front(), b = path.points_.back();
                            const double gap =
                                pipeline.options_.support_xy_gap_ + 0.5 * path.width_;
                            VerifyRectangleGap(a, b, {0, 0}, {3, 12 + lip}, gap);
                            if (shelf && layer.sample_z_ < 3 * scale) {
                                VerifyRectangleGap(a, b, {3, 8}, {14, 12}, gap);
                            }
                        }
                    }
                }
            }
        }
    }
}

/**
 * @brief Checks layer-to-layer bearing on a tall loaded support, including shelf landings.
 * @param layers Planned support and model paths.
 */
void VerifyTallFootings(const std::vector<Layer>& layers) {
    for (std::size_t i = 1; i < layers.size(); ++i) {
        for (const auto& path : layers[i].paths_) {
            if (!IsSupport(path.role_)) {
                continue;
            }
            const auto a = path.points_.front(), b = path.points_.back();
            if (Detail::HasDepositedFooting(layers[i - 1], a, b)) {
                continue;
            }
            for (const double t : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                Check(
                    SupportClearance(layers[i - 1], a + t * (b - a)) <= path.width_ * 0.35,
                    "a shared web lost support between deposition layers");
            }
        }
    }
}

/**
 * @brief Loads a tall shelf bracket and checks reinforcement and rejection under a size limit.
 */
void TestLoadedBracket() {
    auto model = Bracket(2.0, true);
    for (auto& point : model.vertices_) {
        point.z *= 3.0;
    }
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    pipeline.options_.support_placement_ = SupportPlacement::EVERYWHERE;
    pipeline.options_.tree_mechanics_    = TreeSupportMechanics{800.0, 8.0, 0.1, 0.002};
    const auto light                     = SliceFixture(model, pipeline);
    VerifyBracketGrid(light, 2.0, pipeline);
    pipeline.options_.tree_mechanics_->lateral_load_per_tip_n_ = 0.02;
    const auto reinforced                                      = SliceFixture(model, pipeline);
    VerifyBracketGrid(reinforced, 2.0, pipeline);
    VerifyTallFootings(reinforced);
    Check(
        Material(reinforced) > Material(light), "increased contact load received no reinforcement");
    std::ostringstream output;
    Check(
        WriteGcode(output, reinforced).code_ == ErrorCode::NONE && !output.str().empty(),
        "qualified shared support could not be exported");
    pipeline.options_.tree_mechanics_->maximum_radius_mm_    = 0.60;
    pipeline.options_.tree_mechanics_->axial_load_per_tip_n_ = 100.0;
    std::ostringstream rejected;
    const auto         failure = SliceToGcode(model.View(), rejected, pipeline);
    Check(
        failure.code_ == ErrorCode::SUPPORT_STABILITY_FAILED && rejected.str().empty(),
        "regional retries bypassed a load or section limit");
}

/**
 * @brief Requires a real foundation for an underside inside a closed cavity.
 */
void TestCavityPlacement() {
    auto model  = Box(12, 10, 12);
    auto cavity = Box(8, 6, 6);
    for (auto& point : cavity.vertices_) {
        point += glm::dvec3(2, 2, 3);
    }
    for (auto& face : cavity.triangles_) {
        std::swap(face[1], face[2]);
    }
    Join(model, cavity);
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    std::ostringstream rejected;
    const auto         error = SliceToGcode(model.View(), rejected, pipeline);
    Check(
        error.code_ == ErrorCode::SUPPORT_STABILITY_FAILED && rejected.str().empty(),
        "bed-only support penetrated a sealed floor");
    pipeline.options_.support_placement_ = SupportPlacement::EVERYWHERE;
    const auto  result                   = Slice(model.View(), pipeline);
    const auto& layers                   = std::get<std::vector<Layer>>(result);
    Check(
        VerifyContacts(layers, pipeline.options_.support_z_gap_) > 0,
        "cavity ceiling lost contacts");
    VerifyTallFootings(layers);
    Check(
        WriteGcode(rejected, layers).code_ == ErrorCode::ENCLOSED_SUPPORT && rejected.str().empty(),
        "trapped breakaway support passed export");
    auto crossed = layers;
    for (auto& layer : crossed) {
        std::erase_if(layer.paths_, [](const Toolpath& p) { return IsSupport(p.role_); });
        layer.support_contacts_.clear();
    }
    crossed[20].paths_.push_back({
        {{1, 5}, {11, 5}},
        PathRole::SUPPORT, 0.45, false
    });
    Check(
        ValidateGcodePlan(crossed).code_ == ErrorCode::ENCLOSED_SUPPORT,
        "support crossing the cavity with both endpoints outside escaped preflight");

    auto tube     = Tube(24, 1, 5.0);
    auto separate = Box(3, 3, 5);
    for (auto& p : separate.vertices_) {
        p.x += 35.0;
    }
    Join(tube, separate);
    auto bore = SliceFixture(tube, Pipeline{});
    bore.front().paths_.push_back({
        {{12, 13}, {14, 13}},
        PathRole::SUPPORT, 0.45, false
    });
    Check(
        ValidateGcodePlan(bore).code_ == ErrorCode::NONE,
        "a through-hole beside an independent shell was classified as enclosed");

    GcodeOptions intentional;
    intentional.allow_enclosed_supports_ = true;
    Check(
        WriteGcode(rejected, layers, intentional).code_ == ErrorCode::NONE,
        "explicit permanent internal support could not be exported");
    pipeline.options_.cavity_bridge_span_mm_ = 4.0;
    Check(
        ValidateGcodePlan(std::get<std::vector<Layer>>(Slice(model.View(), pipeline))).code_ ==
            ErrorCode::ENCLOSED_SUPPORT,
        "cavity exceeded the material's calibrated span");
    pipeline.options_.cavity_bridge_span_mm_ = 9.0;
    pipeline.options_.infill_angle_          = 0.0;
    const auto bridged                       = SliceFixture(model, pipeline);
    Check(
        Material(bridged) == 0.0 &&
            std::ranges::any_of(
                bridged,
                [](const Layer& l) {
                    return std::ranges::any_of(
                        l.paths_, [](const Toolpath& p) { return p.role_ == PathRole::BRIDGE; });
                }),
        "qualified bridge left breakaway material inside the cavity");
}

/**
 * @brief Checks an asymmetric inverted pyramid against its mesh minimum independently of sampling.
 */
void TestPointMinimum() {
    auto    model = Box(2, 2, 4);
    Fixture pyramid;
    pyramid.vertices_ = {
        { 8,  5,   3},
        { 7,  4, 3.3},
        {19,  4, 3.3},
        {19, 16, 3.3},
        { 7, 16, 3.3}
    };
    pyramid.triangles_ = {
        {0, 2, 1},
        {0, 3, 2},
        {0, 4, 3},
        {0, 1, 4},
        {1, 2, 3},
        {1, 3, 4}
    };
    Join(model, pyramid);
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    const auto  layers = SliceFixture(model, pipeline);
    const auto& sites  = layers[15].support_contacts_;
    Check(
        std::any_of(
            sites.begin(),
            sites.end(),
            [&](const SupportContact& site) {
                return glm::length(site.position_ - glm::dvec2(8, 5)) < 1e-8 &&
                       SupportClearance(layers[site.support_layer_], site.position_) <= 1e-8;
            }),
        "mesh minimum lacks an actual support bead");
}

/**
 * @brief Verifies a sharp hanging ridge independently of scan-row phase.
 */
void TestRidgeMinimum() {
    const std::array<glm::dvec2, 3> section{
        {{9.35, 3}, {17, 3.4}, {8, 3.4}}
    };
    const std::array<std::array<std::uint32_t, 3>, 1> cap{{{0, 1, 2}}};
    auto                                              ridge = Prism(section, cap, 7.0);
    for (auto& p : ridge.vertices_) {
        std::swap(p.y, p.z);
    }
    auto model = Box(2, 2, 4);
    Join(model, ridge);
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    const auto layers = SliceFixture(model, pipeline);
    for (std::size_t i = 0; i < 4; ++i) {
        const glm::dvec2 site(9.35, 7.0 * (i + 0.5) / 4);
        Check(
            std::ranges::any_of(
                layers[15].support_contacts_,
                [&](const SupportContact& p) {
                    return glm::length(p.position_ - site) < 1e-8 &&
                           SupportClearance(layers[p.support_layer_], site) <= 1e-8;
                }),
            "sharp hanging ridge has a missing required contact");
    }
}

/**
 * @brief Checks exposed sloping surfaces against an independent sampling of their exact plane.
 */
void TestSlopingRoofs() {
    constexpr std::array<std::array<std::uint32_t, 3>, 4> kCap{
        {{0, 1, 2}, {0, 2, 5}, {2, 3, 4}, {2, 4, 5}}
    };
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    const double spacing = pipeline.options_.line_width_ / pipeline.options_.support_density_;
    for (const double rise : {1.0, 3.0, 5.0, 8.0}) {
        const std::array<glm::dvec2, 6> profile{
            {{0, 0}, {3, 0}, {3, 4}, {14, 4 + rise}, {14, 6 + rise}, {0, 6 + rise}}
        };
        auto model = Prism(profile, kCap, 10);
        for (auto& point : model.vertices_) {
            std::swap(point.y, point.z);
        }
        for (auto& face : model.triangles_) {
            std::swap(face[1], face[2]);
        }
        const auto layers = SliceFixture(model, pipeline);
        Check(
            VerifyContacts(layers, pipeline.options_.support_z_gap_) > 0,
            "sloped roof received no support");
        const auto              height = [rise](double x) { return 4.0 + (x - 3.0) * rise / 11.0; };
        std::vector<glm::dvec3> tips;
        for (const auto& layer : layers) {
            for (const auto& site : layer.support_contacts_) {
                Check(
                    std::abs(height(site.position_.x) - site.sampled_.z) <= 0.101,
                    "slope contact does not belong to the actual underside");
                tips.emplace_back(site.position_, height(site.position_.x));
            }
        }
        double maximum = 0.0;
        for (int x = 0; x <= 55; ++x) {
            for (int y = 0; y <= 50; ++y) {
                const double     px = 3.0 + x * 0.2;
                const glm::dvec3 probe(px, y * 0.2, height(px));
                double           distance = glm::length(probe - glm::dvec3(3.0, probe.y, 4.0));
                for (const auto tip : tips) {
                    distance = std::min(distance, glm::length(probe - tip));
                }
                maximum = std::max(maximum, distance);
            }
        }
        Check(
            maximum <= 1.5 * spacing,
            "sloped underside has a gap larger than its sampling tolerance");
    }
}

/**
 * @brief Ensures proximity across air cannot substitute for a connected roof surface.
 */
void TestSurfaceContinuity() {
    Pipeline                       pipeline;
    auto                           layers = SliceFixture(Box(4, 4, 1), pipeline);
    std::vector<Detail::EdgeIndex> sections(layers.size());
    for (std::size_t i = 0; i < layers.size(); ++i) {
        Check(
            Detail::IndexContours(layers[i], {0, 0}, {}, sections[i]).code_ == ErrorCode::NONE,
            "unable to index reference roof sections");
    }
    Detail::SurfaceContacts contacts;
    contacts.Add({1, 1}, 1, 1.8);
    Check(
        contacts.Samples({1.4, 1.4}, 3, 1.8, sections, layers, {}),
        "continuous adjacent sections lost their surface contact");
    sections[2] = {};
    Check(
        !contacts.Samples({1.4, 1.4}, 3, 1.8, sections, layers, {}),
        "disconnected surfaces shared a contact through an air gap");
}

/**
 * @brief Checks sparse elevated footings, empty demand, obsolete edits and resource limits.
 */
void TestFootingAndLimits() {
    Layer lower;
    lower.paths_ = {
        {{{0, 0}, {1, 0}}, PathRole::SOLID_FILL, 0.4, false},
        {{{2, 0}, {3, 0}}, PathRole::SOLID_FILL, 0.4, false}
    };
    Check(
        !Detail::HasDepositedFooting(lower, {0, 0}, {3, 0}),
        "a hole between two model beads was credited as a continuous footing");
    lower.paths_.push_back({
        {{1, 0}, {2, 0}},
        PathRole::SOLID_FILL, 0.4, false
    });
    Check(Detail::HasDepositedFooting(lower, {0, 0}, {3, 0}), "a continuous footing was rejected");
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    const auto box  = Box(8, 7, 3);
    const auto flat = SliceFixture(box, pipeline);
    Check(
        Material(flat) == 0 && VerifyContacts(flat, 0.20) == 0,
        "automatic planner added material where there is no overhang");
    auto lowRoof = Bracket();
    for (auto& vertex : lowRoof.vertices_) {
        if (vertex.z <= 6.0) {
            vertex.z /= 30.0;
        } else {
            vertex.z -= 5.8;
        }
    }
    auto        lowResult = Slice(lowRoof.View(), pipeline);
    const auto* clearance = std::get_if<SliceError>(&lowResult);
    Check(
        clearance && clearance->code_ == ErrorCode::SUPPORT_STABILITY_FAILED &&
            clearance->index_ == 1,
        "a near-bed roof with no room for support was silently left unsupported");
    pipeline.options_.support_z_gap_ = 0.0;
    Check(
        VerifyContacts(SliceFixture(lowRoof, pipeline), 0.0) > 0,
        "an admissible support touching the low roof was rejected");
    pipeline.options_.support_z_gap_ = 0.20;
    pipeline.options_.support_contact_edits_.push_back({
        {1, 2, 2},
        {1, 2}
    });
    Check(
        std::get<SliceError>(Slice(box.View(), pipeline)).code_ == ErrorCode::INVALID_OPTIONS,
        "stale contact edit was silently ignored");
    pipeline.options_.support_contact_edits_.clear();
    pipeline.options_.max_support_search_steps_ = 5;
    auto limited                                = Slice(Bracket().View(), pipeline);
    Check(
        std::get<SliceError>(limited).code_ == ErrorCode::RESOURCE_LIMIT,
        "automatic candidate search ignored the caller's work budget");
    pipeline.options_.max_support_search_steps_ = SliceOptions{}.max_support_search_steps_;
    pipeline.options_.max_paths_per_layer_      = 1;
    std::ostringstream rejected;
    Check(
        SliceToGcode(Bracket().View(), rejected, pipeline).code_ == ErrorCode::RESOURCE_LIMIT &&
            rejected.str().empty(),
        "path budget failure wrote partial output");
}

/**
 * @brief Checks a straight one-lane column just below and above its independent Euler load.
 */
void TestBucklingThreshold() {
    constexpr double   kHeight  = 4.0;
    constexpr double   kPitch   = 0.4;
    constexpr double   kModulus = 800.0;
    std::vector<Layer> layers(20);
    for (std::size_t i = 0; i < layers.size(); ++i) {
        layers[i].bottom_z_ = kHeight * i / layers.size();
        layers[i].top_z_    = kHeight * (i + 1) / layers.size();
    }
    Detail::SupportRoute column;
    column.form_            = SupportForm::TREE;
    column.top_             = layers.size() - 1;
    column.pitch_           = kPitch;
    column.contacts_        = 1;
    const double inertia    = 1.5 * kPitch * std::pow(kPitch, 3) / 12.0;
    const double designLoad = std::numbers::pi * std::numbers::pi * kModulus * inertia /
                              (std::pow(2.0 * kHeight, 2) * 2.0);
    SliceOptions options;
    options.tree_mechanics_ = TreeSupportMechanics{kModulus, 8, 0.995 * designLoad, 0};
    Check(
        column.Size(options, layers) && column.lanes_ == 1,
        "a single lane below its design buckling load was rejected");
    options.tree_mechanics_->axial_load_per_tip_n_ = 1.005 * designLoad;
    Check(
        column.Size(options, layers) && column.lanes_ > 1,
        "a single lane above its design buckling load was accepted");
}

/**
 * @brief Checks the analytical transverse end-load displacement threshold and parameter validation.
 */
void TestWebDeflection() {
    std::vector<Layer> layers(20);
    for (std::size_t i = 0; i < layers.size(); ++i) {
        layers[i].bottom_z_ = 0.2 * i;
        layers[i].top_z_    = 0.2 * (i + 1);
    }
    Detail::SupportRoute route;
    route.form_     = SupportForm::TREE;
    route.top_      = layers.size() - 1;
    route.contacts_ = 1;
    route.pitch_    = 0.4;
    SliceOptions options;
    options.tree_mechanics_         = TreeSupportMechanics{800, 8, 0, 0.001};
    auto&        load               = *options.tree_mechanics_;
    const double inertia            = 0.6 * std::pow(0.4, 3) / 12.0;
    const double deflection         = 2.0 * 0.001 * std::pow(4.0, 3) / (3.0 * 800.0 * inertia);
    load.maximum_tip_deflection_mm_ = deflection * 1.001;
    Check(
        route.Size(options, layers) && route.lanes_ == 1,
        "feasible one-lane cantilever was rejected");
    load.maximum_tip_deflection_mm_ = deflection * 0.999;
    Check(
        route.Size(options, layers) && route.lanes_ > 1,
        "tip displacement limit did not reinforce the web");

    Pipeline pipeline;
    auto     profile            = SupportProfile::Automatic(SupportPlacement::EVERYWHERE);
    profile.mechanics_          = load;
    profile.overhang_angle_deg_ = 47.0;
    profile.density_            = 0.19;
    profile.interface_layers_   = 4;
    profile.xy_gap_mm_          = 0.4;
    profile.z_gap_mm_           = 0.25;
    Check(
        profile.Validate(0.45).code_ == ErrorCode::NONE,
        "valid profile failed standalone validation");
    pipeline.SetSupportProfile(profile);
    pipeline.SetSupportsEnabled(false);
    pipeline.SetSupportsEnabled(true);
    pipeline.options_.support_density_ = 0.24;
    const auto captured                = pipeline.GetSupportProfile();
    Check(
        captured.enabled_ && captured.pattern_ == SupportPattern::AUTO &&
            captured.placement_ == SupportPlacement::EVERYWHERE &&
            captured.overhang_angle_deg_ == 47.0 && captured.interface_layers_ == 4 &&
            captured.xy_gap_mm_ == 0.4 && captured.z_gap_mm_ == 0.25 && captured.density_ == 0.24 &&
            captured.mechanics_->maximum_tip_deflection_mm_ == load.maximum_tip_deflection_mm_,
        "profile or job override was not preserved");
    auto invalid          = captured;
    invalid.z_gap_mm_     = -0.1;
    const auto invalidGap = invalid.Validate(0.45);
    Check(
        invalidGap.code_ == ErrorCode::INVALID_OPTIONS &&
            invalidGap.message_.find("Z gap") != std::string_view::npos,
        "invalid control did not identify the field");
    pipeline.support_timing_.motion_.print_acceleration_ = -1.0;
    Check(
        std::get<SliceError>(Slice(Bracket().View(), pipeline)).code_ == ErrorCode::INVALID_OPTIONS,
        "invalid comparison machine was accepted");
    pipeline.support_timing_ = {};
    for (double value :
         {0.0,
          -0.1,
          std::numeric_limits<double>::quiet_NaN(),
          std::numeric_limits<double>::infinity()}) {
        pipeline.options_.tree_mechanics_->maximum_tip_deflection_mm_ = value;
        Check(
            std::get<SliceError>(Slice(Bracket().View(), pipeline)).code_ ==
                ErrorCode::INVALID_OPTIONS,
            "invalid displacement accepted");
    }
}

/**
 * @brief Replays matched full/compact motion and checks that quality, material and time pass
 * together.
 * @param directory Optional destination for the independent G-code replay fixtures.
 */
void TestBalancedTaper(const std::filesystem::path& directory) {
    for (int scale : {1, 3}) {
        auto mesh = Bracket(2.0, true);
        for (auto& p : mesh.vertices_) {
            p.z *= scale;
        }
        Pipeline pipeline;
        auto     profile                = SupportProfile::Automatic(SupportPlacement::EVERYWHERE);
        profile.mechanics_              = TreeSupportMechanics{800, 8, 0.1, 0.002};
        profile.mechanics_->web_sizing_ = SupportWebSizing::FULL;
        pipeline.SetSupportProfile(profile);
        const auto full                 = SliceFixture(mesh, pipeline);
        profile.mechanics_->web_sizing_ = SupportWebSizing::BALANCED;
        pipeline.SetSupportProfile(profile);
        const auto balanced = SliceFixture(mesh, pipeline);
        VerifyBracketGrid(balanced, 2.0, pipeline);
        VerifyTallFootings(balanced);
        const auto fullTime     = std::get<double>(EstimatePrintTime(full));
        const auto balancedTime = std::get<double>(EstimatePrintTime(balanced));
        Check(
            VerifyContacts(balanced, profile.z_gap_mm_) ==
                    VerifyContacts(full, profile.z_gap_mm_) &&
                Material(balanced) < Material(full) && balancedTime <= fullTime,
            "balanced taper lost contacts, material or time");
        if (scale == 3) {
            Check(
                Material(balanced) < Material(full) * 0.95 && balancedTime < fullTime - 5.0,
                "tall bracket lost its material and motion improvement");
        }
        if (!directory.empty()) {
            for (bool tapered : {false, true}) {
                const auto name =
                    std::string(tapered ? "balanced-" : "full-") + std::to_string(scale) + ".gcode";
                std::ofstream output(directory / name);
                Check(
                    WriteGcode(output, tapered ? balanced : full).code_ == ErrorCode::NONE,
                    "cannot export taper replay");
            }
        }
        std::cout << std::setprecision(12) << "bracket_scale=" << scale
                  << " full_mm3=" << Material(full) << " balanced_mm3=" << Material(balanced)
                  << " full_s=" << fullTime << " balanced_s=" << balancedTime << '\n';
    }

    // A 1.9 mm exit crosses the retraction threshold when the stroke is shortened.
    Layer layer;
    layer.top_z_    = 0.2;
    layer.sample_z_ = 0.1;
    layer.paths_.push_back({
        {{1, 5}, {9, 5}},
        PathRole::SUPPORT, 0.45, false
    });
    layer.paths_.push_back({
        {{10.9, 5}, {15, 5}},
        PathRole::OUTER_WALL, 0.45, false
    });
    Detail::SupportTaper change{
        0, 0, {2, 5},
          {8, 5}
    };
    SupportTiming timing;
    timing.gcode_.center_on_bed_ = false;
    timing.gcode_.retraction_    = 4;
    timing.gcode_.retract_speed_ = 2;
    Check(
        Detail::SelectSupportTaper(std::span(&layer, 1), std::span(&change, 1), timing, {}).code_ ==
                ErrorCode::NONE &&
            layer.paths_.front().points_.back().x == 9,
        "slower material-saving plan was selected");
    timing.gcode_.retraction_ = 0;
    Check(
        Detail::SelectSupportTaper(std::span(&layer, 1), std::span(&change, 1), timing, {}).code_ ==
                ErrorCode::NONE &&
            layer.paths_.front().points_.back().x == 8,
        "motion improvement was rejected");
}

/**
 * @brief Checks an inclined landing on a shelf outside the contact's vertical projection.
 */
void TestLanding() {
    auto model = Box(5, 5, 4);
    auto pad   = Box(1.6, 1.6, 1.0);
    for (auto& point : pad.vertices_) {
        point += glm::dvec3(5.5, 1.7, 8);
    }
    Join(model, pad);
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    const auto bed                       = SliceFixture(model, pipeline);
    pipeline.options_.support_placement_ = SupportPlacement::EVERYWHERE;
    const auto shelf                     = SliceFixture(model, pipeline);
    Check(VerifyContacts(shelf, 0.2) == 1, "offset pad lost its contact");
    Check(Material(shelf) < Material(bed) * 0.65, "model footing did not shorten the structure");
    bool found = false;
    for (const auto& layer : shelf) {
        for (const auto& path : layer.paths_) {
            if (path.support_form_ == SupportForm::NONE) {
                continue;
            }
            Check(
                path.support_form_ == SupportForm::GUSSET && layer.bottom_z_ >= 4.0 - 1e-8,
                "inclined support missed the available ledge");
            if (std::abs(layer.bottom_z_ - 4.0) < 1e-8) {
                for (const auto point : path.points_) {
                    Check(
                        point.x + path.width_ * 0.5 <= 5.0 && point.x > 0.0 && point.y > 0.0 &&
                            point.y < 5.0,
                        "gusset base is not on model material");
                }
                found = true;
            }
        }
    }
    Check(found, "missing gusset footing");
    auto       missing = shelf;
    const auto roof    = std::find_if(missing.begin(), missing.end(), [](const Layer& layer) {
        return !layer.support_contacts_.empty();
    });
    roof->support_contacts_.front().support_layer_ = 0;
    Check(
        ValidateGcodePlan(missing).code_ == ErrorCode::INCOMPLETE_TOOLPATH,
        "export accepted a stale height for a deliberate support roof gap");
    std::cout << "ledge bed_mm3=" << Material(bed) << " model_foot_mm3=" << Material(shelf) << '\n';

    if (!IsSupportPhysicsAvailable()) {
        return;
    }
    pipeline.options_.tree_mechanics_ = TreeSupportMechanics{800, 8, 0.10, 0.01};
    const auto light                  = SliceFixture(model, pipeline);
    pipeline.options_.tree_mechanics_->lateral_load_per_tip_n_ = 0.50;
    const auto strong                                          = SliceFixture(model, pipeline);
    Check(Material(strong) > Material(light), "increased lateral load did not reinforce support");
    Check(VerifyContacts(strong, 0.2) == 1, "load sizing lost its tip");
    pipeline.options_.tree_mechanics_->maximum_radius_mm_    = 0.60;
    pipeline.options_.tree_mechanics_->axial_load_per_tip_n_ = 100;
    std::ostringstream output;
    const auto         error = SliceToGcode(model.View(), output, pipeline);
    Check(
        error.code_ == ErrorCode::SUPPORT_STABILITY_FAILED && output.str().empty(),
        "infeasible calibrated structure generated machine instructions");
}

/**
 * @brief Checks runtime bypass, persistent calibration, independent support generation and
 * build-time omission.
 */
void TestPhysicsSwitch() {
    const auto mesh = Bracket();
    for (const auto pattern : {SupportPattern::AUTO, SupportPattern::TREE}) {
        Pipeline pipeline;
        auto     profile = SupportProfile::Automatic();
        profile.pattern_ = pattern;
        pipeline.SetSupportProfile(profile);
        Check(!pipeline.SupportPhysicsEnabled(), "physics defaulted to an uncalibrated material");
        std::ostringstream geometry;
        Check(
            SliceToGcode(mesh.View(), geometry, pipeline).code_ == ErrorCode::NONE,
            "geometric support failed");
        pipeline.SetSupportPhysicsEnabled(true);
        const auto missing = IsSupportPhysicsAvailable() ? ErrorCode::INVALID_OPTIONS
                                                         : ErrorCode::PHYSICS_UNAVAILABLE;
        Check(
            std::get<SliceError>(Slice(mesh.View(), pipeline)).code_ == missing,
            "explicit physics request silently fell back");
        profile.mechanics_                             = SupportMechanics{800, 8, 0.1, 0.002};
        profile.mechanics_->maximum_tip_deflection_mm_ = 1e-12;
        pipeline.SetSupportProfile(profile);
        pipeline.SetSupportPhysicsEnabled(false);
        pipeline.support_timing_.motion_.travel_acceleration_ = -1;
        std::ostringstream bypass;
        Check(
            !pipeline.SupportPhysicsEnabled() && pipeline.SupportsEnabled() &&
                pipeline.GetSupportProfile().mechanics_ &&
                SliceToGcode(mesh.View(), bypass, pipeline).code_ == ErrorCode::NONE &&
                bypass.str() == geometry.str(),
            "physics bypass changed geometric support, emitted G-code, or saved calibration");
        auto     saved = pipeline.GetSupportProfile();
        Pipeline next;
        next.SetSupportProfile(saved);
        Check(
            !next.SupportPhysicsEnabled() && saved.mechanics_->maximum_tip_deflection_mm_ == 1e-12,
            "saved profile lost the user's switch or displacement limit");
        next.SetSupportPhysicsEnabled(true);
        next.SetSupportsEnabled(false);
        Check(
            std::holds_alternative<std::vector<Layer>>(Slice(mesh.View(), next)) &&
                next.SupportPhysicsEnabled(),
            "support generation switch overwrote physics configuration");
        next.SetSupportsEnabled(true);
        const auto failure = IsSupportPhysicsAvailable() ? ErrorCode::SUPPORT_STABILITY_FAILED
                                                         : ErrorCode::PHYSICS_UNAVAILABLE;
        std::ostringstream rejected;
        Check(
            SliceToGcode(mesh.View(), rejected, next).code_ == failure && rejected.str().empty(),
            "re-enabled physics ignored the saved limit or generated partial G-code");
    }
}

/**
 * @brief Exercises the public triangle-soup API on a million-facet connected bracket with supports.
 * @param retainModel Measure the owning result, source geometry and calibrated automatic support.
 */
void MeasureMillionFacets(bool retainModel) {
    const auto model = Bracket(2.0, true);
    const auto divisions =
        static_cast<unsigned>(std::ceil(std::sqrt(1000000.0 / model.triangles_.size())));
    std::vector<Triangle> triangles;
    triangles.reserve(model.triangles_.size() * divisions * divisions);
    for (const auto& face : model.triangles_) {
        const auto a = model.vertices_[face[0]], b = model.vertices_[face[1]],
                   c = model.vertices_[face[2]];
        // Integer-weighted barycentric sums give identical shared vertices on opposite faces.
        const auto vertex = [&](unsigned i, unsigned j) {
            return (a * static_cast<double>(divisions - i - j) + b * static_cast<double>(i) +
                    c * static_cast<double>(j)) /
                   static_cast<double>(divisions);
        };
        for (unsigned i = 0; i < divisions; ++i) {
            for (unsigned j = 0; j < divisions - i; ++j) {
                const auto right = vertex(i + 1, j), above = vertex(i, j + 1);
                triangles.push_back({
                    {vertex(i, j), right, above}
                });
                if (i + j + 1 < divisions) {
                    triangles.push_back({
                        {right, vertex(i + 1, j + 1), above}
                    });
                }
            }
        }
    }
    Pipeline pipeline;
    pipeline.UseAutomaticSupports();
    pipeline.options_.support_placement_ = SupportPlacement::EVERYWHERE;
    if (retainModel) {
        pipeline.options_.tree_mechanics_ = TreeSupportMechanics{800, 8, 0.1, 0.002};
        pipeline.options_.tree_mechanics_->maximum_tip_deflection_mm_ = 0.3;
    }
    const auto reference                 = SliceFixture(model, pipeline);
    const auto count  = VerifyContacts(reference, pipeline.options_.support_z_gap_);
    const auto start  = std::chrono::steady_clock::now();
    const auto result = [&]() -> SliceResult {
        if (!retainModel) {
            return Slice(triangles, pipeline);
        }
        auto owned = SliceModel(triangles, pipeline);
        if (const auto* error = std::get_if<SliceError>(&owned)) {
            return *error;
        }
        auto& job = std::get<SlicedModel>(owned);
        Check(
            job.original_.triangles_.size() == triangles.size(),
            "lost source triangles in the owning result");
        return std::move(job.layers_);
    }();
    const auto end    = std::chrono::steady_clock::now();
    if (const auto* error = std::get_if<SliceError>(&result)) {
        throw std::runtime_error(std::string(error->message_));
    }
    const auto& layers = std::get<std::vector<Layer>>(result);
    Check(
        ValidateGcodePlan(layers).code_ == ErrorCode::NONE &&
            VerifyContacts(layers, pipeline.options_.support_z_gap_) == count &&
            std::abs(Material(layers) - Material(reference)) < 1e-5,
        "dense mesh changed support coverage, volume, or exportability");
    std::cout << "facets=" << triangles.size() << " layers=" << layers.size()
              << " contacts=" << count << " support_mm3=" << Material(layers)
              << " slice_ms=" << std::chrono::duration<double, std::milli>(end - start).count()
              << '\n';
}
}

}

/**
 * @brief Runs mixed support regressions, optionally retaining examples or measuring a dense mesh.
 * @param argc Optional output directory argument count.
 * @param argv Command-line arguments.
 * @return Standard test exit status.
 */
int main(int argc, char** argv) {
    using namespace XOS::PrinterSlicer::Tests;
    try {
        if (argc == 3 && std::string_view(argv[1]) == "--taper-replay") {
            TestBalancedTaper(std::filesystem::path(argv[2]));
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--bridge-sweep") {
            TestBridgeClearance(true);
            return 0;
        }
        if (argc == 2 && (std::string_view(argv[1]) == "--million" ||
                          std::string_view(argv[1]) == "--million-model")) {
            MeasureMillionFacets(std::string_view(argv[1]) == "--million-model");
            return 0;
        }
        const auto directory = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
        TestMixed(directory);
        TestSupportMaterial();
        TestRegionsAndScale(directory);
        TestOrientation();
        TestBridgeClearance(false);
        TestTallBrackets();
        TestPhysicsSwitch();
        TestCavityPlacement();
        TestPointMinimum();
        TestRidgeMinimum();
        TestSlopingRoofs();
        TestSurfaceContinuity();
        TestFootingAndLimits();
        if (XOS::PrinterSlicer::IsSupportPhysicsAvailable()) {
            TestLoadedBracket();
            TestBucklingThreshold();
            TestWebDeflection();
            TestBalancedTaper(directory);
        }
        TestLanding();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
