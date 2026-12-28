/**
 * @file solid-stored-compare.cc
 * @brief Exchanges SCBREP05 solids with the original SolidCraft loopback backend.
 */

#include "solid/held/held-kernel.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace {

using namespace XOS::TS::Solid;
namespace Fs = std::filesystem;

/**
 * @brief Requires a property even when release assertions are disabled.
 * @param ok Property checked.
 * @param reason Diagnostic on failure.
 */
void Require(bool ok, const char* reason) {
    if (!ok) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Loads only a named test fixture.
 * @param path Fixture filename.
 * @return Original binary bytes with the matching upstream version.
 */
StoredBody Load(const Fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    Require(static_cast<bool>(file), "open fixture");
    return {
        std::string(StoredBody::Version()), std::string(std::istreambuf_iterator<char>(file), {})};
}

/**
 * @brief Builds the matching original box at exact binary dimensions.
 * @param i Independent input index.
 * @return A checked box in local numbering.
 */
HeldBody BoxCase(int i) {
    const glm::dvec3 origin{i % 7 - 3., i % 13 - 6., i % 11 - 5.};
    const glm::dvec3 size{(i % 17 + 1) / 8., (i % 19 + 3) / 4., (i % 23 + 5) / 2.};
    const auto       body = HeldKernel::Hold(Box(size, origin));
    Require(body.has_value(), "fixture");
    return *body;
}

/**
 * @brief Verifies the shape independently of construction order.
 * @param a Original checked body.
 * @param b Restored body.
 */
void SameShape(const Body& a, const Body& b) {
    Require(
        b.Check().status_ == CheckStatus::SUCCESS && b.Shell().IsClosedManifold(), "inspection");
    Require(
        a.Shell().faces_.size() == b.Shell().faces_.size() &&
            a.Shell().edges_.size() == b.Shell().edges_.size(),
        "incidence counts");
    auto       source   = a.Shell().vertices_;
    auto       restored = b.Shell().vertices_;
    const auto point    = [](const auto& p) { return std::tuple{p.x, p.y, p.z}; };
    std::ranges::sort(source, {}, point);
    std::ranges::sort(restored, {}, point);
    Require(source == restored, "vertices");
    Require(
        std::abs(a.Volume() - b.Volume()) <= 1.e-12 * std::max(1., a.Volume()) &&
            std::abs(a.Area() - b.Area()) <= 1.e-12 * std::max(1., a.Area()),
        "mass");
}

/**
 * @brief Checks every index, trim, support and local tolerance after a mapped cache hit.
 * @param source Original immutable solid.
 * @return A wire-compatible shape payload and the caller's local numbering.
 */
StoredBody Local(const HeldBody& source) {
    auto entry = source.Store();
    Require(entry.has_value(), "local store");
    const auto restored = HeldKernel::Restore(*entry);
    Require(restored.has_value(), "local restore");
    SameShape(source.Native(), restored->Native());
    const auto& a = source.Native().Shell();
    const auto& b = restored->Native().Shell();
    Require(
        a.vertices_ == b.vertices_ && a.edges_ == b.edges_ && a.uses_.size() == b.uses_.size() &&
            a.loops_.size() == b.loops_.size(),
        "local indices");
    for (std::size_t i = 0; i < a.vertices_.size(); ++i) {
        Require(source.VertexTolerance(i) == restored->VertexTolerance(i), "tolerance");
    }
    for (std::size_t i = 0; i < a.uses_.size(); ++i) {
        const auto& x = a.uses_[i];
        const auto& y = b.uses_[i];
        Require(
            x.vertex_ == y.vertex_ && x.edge_ == y.edge_ && x.twin_ == y.twin_ &&
                x.next_ == y.next_ && x.loop_ == y.loop_ && x.uv_ == y.uv_,
            "trim");
    }
    for (std::size_t i = 0; i < a.faces_.size(); ++i) {
        const auto& x = a.faces_[i];
        const auto& y = b.faces_[i];
        Require(
            x.first_ == y.first_ && x.size_ == y.size_ && x.plane_.origin_ == y.plane_.origin_ &&
                x.plane_.du_ == y.plane_.du_ && x.plane_.dv_ == y.plane_.dv_,
            "chart");
    }
    const auto repeated = restored->Store();
    Require(repeated && repeated->bytes_ == entry->bytes_, "local byte stability");
    return std::move(*entry);
}

/**
 * @brief Rejects broken framing and invalid selection maps without retaining a partial result.
 * @param entry Valid local payload.
 */
void Damage(StoredBody entry) {
    auto bad = entry;
    bad.version_.push_back('X');
    Require(!HeldKernel::Restore(bad), "foreign version");
    bad = entry;
    bad.bytes_.push_back(0);
    Require(!HeldKernel::Restore(bad), "trailing bytes");
    bad           = entry;
    bad.bytes_[0] = 'Z';
    Require(!HeldKernel::Restore(bad), "invalid magic");
    bad                = entry;
    bad.vertex_ids_[0] = bad.vertex_ids_[1];
    Require(!HeldKernel::Restore(bad), "duplicate index");
    bad              = entry;
    bad.edge_ids_[0] = UINT32_MAX;
    Require(!HeldKernel::Restore(bad), "edge index");
    bad                 = entry;
    bad.placement_zone_ = std::numeric_limits<double>::quiet_NaN();
    Require(!HeldKernel::Restore(bad), "invalid zone");

    /*
     * Walk every byte boundary. A partial prefix must never publish a closed shell.
     * A bit change can leave valid data, so independently inspect any accepted edit.
     */
    bad = entry;
    while (!bad.bytes_.empty()) {
        bad.bytes_.pop_back();
        Require(!HeldKernel::Restore(bad), "truncated record");
    }
    bad = entry;
    for (std::size_t i = 0; i < bad.bytes_.size(); ++i) {
        const auto old = bad.bytes_[i];
        bad.bytes_[i] ^= static_cast<char>(1u << (i % 8));
        const auto candidate = HeldKernel::Restore(bad);
        if (candidate) {
            Require(
                candidate->Native().Shell().IsClosedManifold() &&
                    candidate->Native().Check().status_ == CheckStatus::SUCCESS,
                "unsafe mutation");
        }
        bad.bytes_[i] = old;
    }
}

/**
 * @brief Exercises two through holes, changed vertex tolerances and cancelled work.
 */
void Extra() {
    Region profile;
    profile.outer_ = {
        { 0.,  0.},
        {12.,  0.},
        {12., 10.},
        { 0., 10.}
    };
    profile.holes_ = {
        {{1., 1.}, {2., 1.}, {2., 2.}, {1., 2.}},
        {{6., 5.}, {9., 5.}, {9., 7.}, {6., 7.}}
    };
    const auto solid = HeldKernel::Hold(Extrude(profile, 2.));
    Require(solid.has_value(), "profile");
    Local(*solid);
    auto record                       = solid->Export();
    record.vertex_tolerances_.front() = 3.e-5;
    const auto imported               = HeldKernel::Import(record);
    Require(imported.has_value(), "custom tolerances");
    const auto entry  = Local(imported->body_);
    const auto curved = HeldKernel::Hold(Cylinder(1., 3.));
    Require(curved && !curved->Store(), "unsupported curve");
    const CancelToken token;
    const WorkScope   scope(token);
    token.Cancel();
    Require(!solid->Store() && !HeldKernel::Restore(entry), "cancellation");
}

/**
 * @brief Checks Rust to C++ and C++ to Rust transfer with independent local safety checks.
 * @param directory Directory of temporary native records.
 * @param write True to publish local entries for the Rust reader.
 */
void Exchange(const Fs::path& directory, bool write) {
    if (write) {
        Fs::create_directories(directory);
        Extra();
        Damage(Local(BoxCase(0)));
    } else {
        Require(!HeldKernel::Restore(Load(directory / "off-edge")), "inconsistent line");
    }
    for (int i = 0; i < 128; ++i) {
        const auto original = BoxCase(i);
        const auto path     = directory / std::to_string(i);
        if (write) {
            const auto    entry = Local(original);
            std::ofstream file(path, std::ios::binary);
            file << entry.bytes_;
            file.close();
            Require(static_cast<bool>(file), "write");
        } else {
            const auto entry    = Load(path);
            const auto restored = HeldKernel::Restore(entry);
            Require(restored.has_value(), "native restore");
            SameShape(original.Native(), restored->Native());
            const auto emitted = restored->Store();
            Require(emitted && emitted->bytes_ == entry.bytes_, "native byte stability");
        }
    }
    std::cout << StoredBody::Version() << " 128\n";
}

}

/**
 * @brief Exchanges a batch of native records with the independent reference.
 * @param argc Command argument count.
 * @param argv Direction and a temporary fixture directory.
 * @return Zero when every required case passed.
 */
int main(int argc, char** argv) {
    if (argc != 3) {
        return 2;
    }
    try {
        const std::string_view mode = argv[1];
        Require(mode == "read" || mode == "write", "mode");
        Exchange(argv[2], mode == "write");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
