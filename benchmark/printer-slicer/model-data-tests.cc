/**
 * @file
 * @brief Verifies owned model data, independent binary layers and support geometry extraction.
 */

#include "fixtures.h"
#include "components/printer-slicer/gcode.h"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>

#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Tests {

namespace {

/**
 * @brief Fails a regression with the violated invariant.
 * @param ok Test result.
 * @param message Failure message.
 */
void Check(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Builds a cantilever with an offset original coordinate frame.
 * @return Closed connected mesh with a printable roof at bed-relative Z four.
 */
Fixture Cantilever() {
    const std::array<glm::dvec2, 6> ring{
        {{0, 0}, {3, 0}, {3, 4}, {14, 4}, {14, 6}, {0, 6}}
    };
    const std::array<std::array<std::uint32_t, 3>, 4> cap{
        {{0, 1, 2}, {0, 2, 5}, {2, 3, 4}, {2, 4, 5}}
    };
    auto mesh = Prism(ring, cap, 8.0);
    for (auto& point : mesh.vertices_) {
        point = glm::dvec3(point.x, -point.z, point.y) + glm::dvec3(-20.125, 14.75, 32.5);
    }
    return mesh;
}

/**
 * @brief Verifies retention of every original triangle and corner across both input
 * representations.
 * @param mesh Source fixture including an unused vertex.
 * @param result Owned slicing result.
 */
void CheckOriginal(const Fixture& mesh, const SlicedModel& result) {
    const auto original = result.original_.View();
    Check(
        result.original_.bed_z_ == 32.5 && original.triangles_.size() == mesh.triangles_.size(),
        "lost the input frame or original faces");
    for (std::size_t i = 0; i < mesh.triangles_.size(); ++i) {
        for (unsigned j = 0; j < 3; ++j) {
            Check(
                original.vertices_[original.triangles_[i][j]] ==
                    mesh.vertices_[mesh.triangles_[i][j]],
                "source face order, winding or exact input position changed");
        }
    }
    Check(
        result.layers_.front().bottom_z_ == 0.0 && result.layers_.back().top_z_ == 6.0,
        "layer geometry did not land on the bed");
}

/**
 * @brief Constructs independent layer records and compares original and reconstructed machine
 * output.
 */
void TestOwnedResult() {
    auto mesh = Cantilever();
    mesh.vertices_.emplace_back(0, 0, -400);
    Pipeline pipeline;
    auto     profile = SupportProfile::Automatic();
    profile.density_ = 0.22;
    pipeline.SetSupportProfile(profile);
    auto result = std::get<SlicedModel>(SliceModel(mesh.View(), pipeline));
    CheckOriginal(mesh, result);
    std::vector<Triangle> soup;
    for (const auto t : mesh.triangles_) {
        soup.push_back({
            {mesh.vertices_[t[0]], mesh.vertices_[t[1]], mesh.vertices_[t[2]]}
        });
    }
    const auto fromFaces = std::get<SlicedModel>(SliceModel(soup, pipeline));
    soup.clear();
    CheckOriginal(mesh, fromFaces);
    const auto supports = std::get<PreviewMesh>(result.SupportMesh());
    const auto solids   = std::get<PreviewMesh>(result.ModelMesh());
    Check(
        !supports.indices_.empty() && !solids.indices_.empty(),
        "missing model or support triangles");
    std::vector<Layer> recovered(result.layers_.size());
    std::size_t        supportPaths = 0, contacts = 0;
    // Each stream contains one record. Reload backwards with no earlier record available.
    for (std::size_t i = recovered.size(); i-- > 0;) {
        const auto&       layer = result.layers_[i];
        std::stringstream whole, model, support;
        Check(
            result.WriteLayer(whole, i).code_ == ErrorCode::NONE &&
                result.WriteLayer(model, i, LayerPart::MODEL).code_ == ErrorCode::NONE &&
                result.WriteLayer(support, i, LayerPart::SUPPORT).code_ == ErrorCode::NONE,
            "layer write failed");
        auto       all = std::get<LayerRecord>(ReadLayer(whole));
        const auto a   = std::get<LayerRecord>(ReadLayer(model));
        const auto b   = std::get<LayerRecord>(ReadLayer(support));
        Check(
            all.index_ == i && a.index_ == i && b.index_ == i && a.part_ == LayerPart::MODEL &&
                b.part_ == LayerPart::SUPPORT && b.layer_.contours_.empty() &&
                a.layer_.support_contacts_.empty() &&
                a.layer_.contours_.size() == layer.contours_.size() &&
                b.layer_.support_contacts_.size() == layer.support_contacts_.size(),
            "incorrect layer partition");
        Check(
            b.layer_.paths_.size() ==
                    static_cast<std::size_t>(std::ranges::distance(layer.SupportPaths())) &&
                a.layer_.paths_.size() ==
                    static_cast<std::size_t>(std::ranges::distance(layer.ModelPaths())) &&
                a.layer_.paths_.size() + b.layer_.paths_.size() == layer.paths_.size(),
            "path partition lost extrusion");
        const auto one = std::get<PreviewMesh>(
            result.SupportMesh({.first_layer_ = i, .layer_count_ = 1, .stop_ = {}}));
        const auto read = std::get<PreviewMesh>(BuildSupportMesh(std::span(&b.layer_, 1)));
        Check(
            one.layers_.size() == 1 && one.layers_.front().layer_index_ == i &&
                one.indices_ == read.indices_ && one.positions_ == read.positions_ &&
                supports.layers_[i].index_count_ == one.indices_.size(),
            "independent support geometry differs");
        const auto solid = std::get<PreviewMesh>(BuildPreviewMesh(std::span(&a.layer_, 1)));
        Check(
            solids.layers_[i].index_count_ == solid.indices_.size(),
            "independent solid geometry differs");
        supportPaths += b.layer_.paths_.size();
        contacts += b.layer_.support_contacts_.size();
        recovered[i] = std::move(all.layer_);
    }
    Check(supportPaths && contacts, "missing automatic support data");
    std::ostringstream before, after;
    Check(
        WriteGcode(before, result.layers_).code_ == ErrorCode::NONE &&
            WriteGcode(after, recovered).code_ == ErrorCode::NONE && after.str() == before.str(),
        "independently restored layers changed G-code");
    Check(
        result.WriteLayer(after, result.layers_.size()).code_ == ErrorCode::INVALID_OPTIONS,
        "invalid layer index accepted");
    pipeline.SetSupportsEnabled(false);
    auto disabled = std::get<SlicedModel>(SliceModel(mesh.View(), pipeline));
    Check(
        std::get<PreviewMesh>(disabled.SupportMesh()).indices_.empty(),
        "disabled support produced geometry");
    StopSource stopped;
    stopped.request_stop();
    pipeline.stop_ = stopped.get_token();
    Check(
        std::get<SliceError>(SliceModel(mesh.View(), pipeline)).code_ == ErrorCode::CANCELLED,
        "cancelled job published data");
}

/**
 * @brief Checks exact variable widths, closure, caps, normals, shell flags, and archive framing.
 */
void TestRecordAndStrokes() {
    Layer layer;
    layer.bottom_z_             = 1;
    layer.top_z_                = 1.25;
    layer.sample_z_             = 1.125;
    layer.has_unresolved_walls_ = true;
    layer.contours_.push_back({
        {{0, 0}, {0, 3}, {5, 0}},
        true, 218, true
    });
    layer.paths_.push_back({
        {{0, 0}, {5, 0}, {0, 3}},
        PathRole::SUPPORT_INTERFACE,
        1.0,
        true,
        {   0.6,    0.8,    1.0},
        SupportForm::TREE
    });
    layer.support_contacts_.push_back({
        {9, 8, 7},
        {6, 5},
        1
    });
    std::stringstream storage;
    for (auto part : {LayerPart::ALL, LayerPart::SUPPORT}) {
        Check(WriteLayer(storage, layer, 17, part).code_ == ErrorCode::NONE, "record not encoded");
    }
    const auto  bytes   = storage.str();
    const auto  all     = std::get<LayerRecord>(ReadLayer(storage));
    const auto  subset  = std::get<LayerRecord>(ReadLayer(storage));
    const auto& path    = all.layer_.paths_.front();
    const auto& contour = all.layer_.contours_.front();
    Check(
        all.layer_.has_unresolved_walls_ && !subset.layer_.has_unresolved_walls_ && contour.hole_ &&
            contour.sealed_void_ && contour.shell_ == 218 &&
            contour.points_ == layer.contours_.front().points_ && path.closed_ &&
            path.role_ == PathRole::SUPPORT_INTERFACE && path.support_form_ == SupportForm::TREE &&
            path.points_ == layer.paths_.front().points_ &&
            path.segment_widths_ == layer.paths_.front().segment_widths_ &&
            subset.layer_.support_contacts_.front().sampled_ == glm::dvec3(9, 8, 7) &&
            subset.layer_.support_contacts_.front().position_ == glm::dvec2(6, 5) &&
            subset.layer_.support_contacts_.front().support_layer_ == 1,
        "record lost geometry or provenance");
    const auto input   = std::span(&layer, 1);
    const auto support = std::get<PreviewMesh>(BuildSupportMesh(input));
    Check(
        support.indices_.size() == 3 * 36 * 3 &&
            support.normals_.size() == support.positions_.size(),
        "closed support does not have three complete stroke solids");
    for (std::size_t i = 0; i < support.indices_.size(); i += 3) {
        const auto a = support.indices_[i], b = support.indices_[i + 1],
                   c = support.indices_[i + 2];
        const auto n = glm::cross(
            support.positions_.at(b) - support.positions_.at(a),
            support.positions_.at(c) - support.positions_.at(a));
        Check(
            glm::dot(n, glm::dvec3(support.normals_.at(a))) > 0,
            "inverted or degenerate support triangle");
    }
    const auto point = std::ranges::min_element(support.positions_, {}, &glm::dvec3::x);
    Check(point->x == -0.5, "closing segment lost its own extrusion width");
    PreviewOptions options;
    options.triangle_limit_ = 107;
    Check(
        std::get<SliceError>(BuildSupportMesh(input, options)).code_ == ErrorCode::RESOURCE_LIMIT,
        "support mesh exceeded triangle budget");
    options.triangle_limit_ = 108;
    Check(
        std::holds_alternative<PreviewMesh>(BuildSupportMesh(input, options)),
        "exact triangle budget rejected");
    StopSource stop;
    stop.request_stop();
    options.stop_ = stop.get_token();
    Check(
        std::get<SliceError>(BuildSupportMesh(input, options)).code_ == ErrorCode::CANCELLED,
        "cancelled geometry was returned");
    auto corrupt = bytes;
    corrupt[18] ^= 4;
    const auto readError = [](std::string data) {
        std::istringstream input(std::move(data));
        return std::get<SliceError>(ReadLayer(input)).code_;
    };
    Check(
        readError(corrupt) == ErrorCode::INVALID_LAYER_DATA &&
            readError(bytes.substr(0, 23)) == ErrorCode::INVALID_LAYER_DATA,
        "corruption or truncation went undetected");
    corrupt    = bytes;
    corrupt[4] = 2;
    Check(readError(corrupt) == ErrorCode::INVALID_LAYER_DATA, "unsupported version accepted");
    corrupt = bytes.substr(0, 16);
    std::fill_n(corrupt.begin() + 8, 4, char(0xff));
    Check(readError(corrupt) == ErrorCode::RESOURCE_LIMIT, "oversized record accepted");
    // A self-consistent checksum must still leave malformed lengths subject to payload bounds.
    std::stringstream single;
    Check(
        WriteLayer(single, layer, 17).code_ == ErrorCode::NONE,
        "could not produce corruption fixture");
    corrupt = single.str();
    std::fill_n(corrupt.begin() + 50, 4, char(0xff));
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 16; i < corrupt.size(); ++i) {
        crc ^= static_cast<unsigned char>(corrupt[i]);
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = crc & 1u ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
        }
    }
    crc = ~crc;
    for (unsigned i = 0; i < 4; ++i) {
        corrupt[12 + i] = static_cast<char>(crc >> (8 * i));
    }
    Check(
        readError(corrupt) == ErrorCode::INVALID_LAYER_DATA,
        "impossible contour count passed a valid checksum");
    std::ostringstream broken;
    broken.setstate(std::ios::badbit);
    Check(WriteLayer(broken, layer, 0).code_ == ErrorCode::IO_ERROR, "output failure ignored");
    layer.paths_.front().segment_widths_.pop_back();
    std::ostringstream invalid;
    Check(
        WriteLayer(invalid, layer, 0).code_ == ErrorCode::INVALID_LAYER_DATA &&
            invalid.str().empty(),
        "malformed widths produced a partial record");
}

}

}

/**
 * @brief Runs owned geometry, per-layer data and archive integrity regressions.
 * @return Standard test exit status.
 */
int main() {
    try {
        XOS::PrinterSlicer::Tests::TestOwnedResult();
        XOS::PrinterSlicer::Tests::TestRecordAndStrokes();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
