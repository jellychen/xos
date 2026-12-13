/**
 * @file volume-projection.cc
 * @brief Exercise volume depth, immutable submissions and projection invalidation on a real device.
 */

#include "../../components/nerion/adapter/volume-draw.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/renderable/volume.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/primitives.h"
#include "../../components/nerion/scene/scene.h"

#include <array>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::Nerion;

/**
 * @brief Test an interior pixel, away from triangle edges and subpixel sample positions.
 */
void CheckCenter(const Image& image, int channel) {
    const auto index =
        4 * ((image.size_.height_ / 2) * image.size_.width_ + image.size_.width_ / 2);
    for (int i = 0; i < 3; ++i) {
        if (image.pixels_.at(index + i) != (i == channel ? 255 : 0)) {
            throw std::runtime_error("Unexpected volume visibility or transfer color");
        }
    }
}

/**
 * @brief Check that mutable application data cannot alter a pending device packet.
 */
void CheckSnapshot(Volume& field) {
    const auto first = Detail::VolumeDraw::Prepare(field);
    if (!first || Detail::VolumeDraw::Prepare(field) != first) {
        throw std::runtime_error("Unedited placements rebuilt their submission");
    }
    /*
     * Reuse across devices must still honor the smaller texture limit.
     * A compact upload must reproduce the original scalar values exactly.
     */
    if (Detail::VolumeDraw::Prepare(field, 1) ||
        first->PackSamples() != std::vector<std::uint8_t>{0, 0, 0, 0, 255, 255, 255, 255}) {
        throw std::runtime_error("Incorrect volume extent check or normalized byte conversion");
    }
    constexpr std::array<float, 8> fractional{.5f};
    Volume                         precise(glm::ivec3(2), fractional);
    const auto                     packet = Detail::VolumeDraw::Prepare(precise);
    if (!packet || !packet->PackSamples().empty()) {
        throw std::runtime_error("Float volume silently lost precision");
    }
    field.SetSampling(Volume::Mode::MAXIMUM, .5f);
    const auto next = Detail::VolumeDraw::Prepare(field);
    if (!next || next == first || next->samples_ != first->samples_ ||
        first->settings_.x != unsigned(Volume::Mode::GRADIENT)) {
        throw std::runtime_error("A sampling edit overwrote a pending volume submission");
    }
}

/**
 * @brief Move unrelated opaque geometry across the cached hit, then change every projection input.
 */
void CheckProjection(Isolated& renderer, unsigned samples) {
    Scene scene;
    scene.SetMsaaSamples(samples);
    scene.background_ = Color{0, 0, 0, 1};
    PerspectiveCamera camera;
    camera.position_.Set(0, 0, 3);
    camera.LookAt(0, 0, 0);
    constexpr std::array<float, 8> data{0, 0, 0, 0, 1, 1, 1, 1};
    auto field = scene.CreateChild<Volume>(glm::ivec3(2), std::span<const float>(data));
    CheckSnapshot(*field);
    constexpr std::array red{
        Color{1, 0, 0, 1}
    };
    constexpr std::array green{
        Color{0, 1, 0, 1}
    };
    field->SetColorMap(red);
    auto box = scene.CreateChild<Mesh>(
        Geometry::Box(.5f, .5f, .2f),
        MeshBasicMaterial{
            .color_ = {0, 0, 1, 1}
    });
    box->position_.z_ = -1;

    PixelSize  size{80, 64};
    const auto verify = [&](int channel) {
        const auto first = renderer.RenderToImage(scene, camera, size);
        CheckCenter(first, channel);
        /*
         * The second draw may produce a retained projection. The third
         * exercises its completed writer without trusting a stale image.
         */
        for (int i = 0; i < 2; ++i) {
            if (renderer.RenderToImage(scene, camera, size).pixels_ != first.pixels_) {
                throw std::runtime_error("Volume depth or coverage changed after reuse");
            }
        }
    };
    verify(0);
    box->position_.z_ = 1;
    verify(2);
    box->position_.z_ = -1;
    verify(0);
    /*
     * Move the proxy through subpixel sample positions. The strip is only
     * a dispatch bound, so switching to a cached texture cannot change coverage.
     */
    for (float x : {.013f, .027f, .041f, .055f}) {
        field->position_.x_ = x;
        verify(0);
    }
    field->position_.x_ = 0;
    field->SetColorMap(green);
    verify(1);
    field->SetSampling(Volume::Mode::ISOSURFACE, 2.f);
    verify(2);
    field->SetSampling(Volume::Mode::MAXIMUM, .5f);
    field->SetBounds({2, 2, 2}, {3, 3, 3});
    verify(2);
    field->SetBounds(glm::vec3(-.5f), glm::vec3(.5f));
    size = {96, 96};
    verify(1);
    glm::mat4 placement{1};
    placement[3].x = 2;
    field->SetInstances(std::span{&placement, 1});
    verify(2);
    camera.position_.x_ = 2;
    camera.LookAt(2, 0, 0);
    verify(1);
    field->SetInstances({});
    verify(-1);
}

/**
 * @brief Exercise retained color separately from hit depth, including a single Z slice.
 * @param renderer Device reused between independent scene lifetimes.
 * @param samples Requested raster sample count.
 */
void CheckIsolatedLayer(Isolated& renderer, unsigned samples) {
    Scene scene;
    scene.SetMsaaSamples(samples);
    scene.background_ = Color{0, 0, 0, 1};
    PerspectiveCamera camera;
    camera.position_.Set(0, 0, 3);
    camera.LookAt(0, 0, 0);
    constexpr std::array<float, 4> data{.5f, .5f, .5f, .5f};
    auto field = scene.CreateChild<Volume>(glm::ivec3(2, 2, 1), std::span<const float>(data));
    field->SetSampling(Volume::Mode::MAXIMUM, .2f, 1);
    constexpr std::array red{
        Color{1, 0, 0, 1}
    };
    constexpr std::array blue{
        Color{0, 0, 1, 1}
    };
    field->SetColorMap(red);
    const auto verify = [&](int channel, int green) {
        const auto first = renderer.RenderToImage(scene, camera, {80, 64});
        CheckCenter(first, channel);
        /*
         * The first pixel is outside the proxy. Changing only clear color
         * must invalidate the whole layer even when all hits are unchanged.
         */
        if (first.pixels_.at(1) != green) {
            throw std::runtime_error("Stale volume background");
        }
        for (int i = 0; i < 2; ++i) {
            if (renderer.RenderToImage(scene, camera, {80, 64}).pixels_ != first.pixels_) {
                throw std::runtime_error("Retaining an isolated field changed its pixels");
            }
        }
    };
    verify(0, 0);
    scene.background_ = Color{0, 1, 0, 1};
    verify(0, 255);
    field->SetColorMap(blue);
    verify(2, 255);
    camera.position_.x_ = 2;
    camera.LookAt(2, 0, 0);
    verify(1, 255);
    camera.position_.x_ = 0;
    camera.LookAt(0, 0, 0);
    verify(2, 255);
    field->visible_ = false;
    verify(1, 255);
    field->visible_ = true;
    verify(2, 255);
}

}  // namespace

/**
 * @brief Exercise a single device across scene lifetimes without a presentation loop.
 * @param argc Argument count including the executable name.
 * @param argv Use --backend=gles --angle-dir=PATH --stress to repeat on one ANGLE context.
 * @return Nonzero for unavailable devices, unknown flags or incorrect frames.
 */
int main(int argc, char** argv) {
    try {
        IsolatedOptions options;
        int             cycles = 1;
        for (int i = 1; i < argc; ++i) {
            const std::string_view argument{argv[i]};
            if (argument == "--stress") {
                cycles = 32;
            } else if (argument == "--backend=metal") {
                options.backend_ = Backend::METAL;
            } else if (argument == "--backend=gles") {
                options.backend_ = Backend::GLES;
            } else if (argument == "--backend=vulkan") {
                options.backend_ = Backend::VULKAN;
            } else if (argument == "--backend=d3d12") {
                options.backend_ = Backend::D3D12;
            } else if (argument.starts_with("--angle-dir=")) {
                options.angle_library_directory_ = argument.substr(12);
            } else {
                throw std::invalid_argument("Unknown volume test option");
            }
        }
        /*
         * Keep the device alive across destruction and replacement of all nodes.
         * Repeated allocations can reuse addresses and expose stale cache keys.
         */
        Isolated renderer(options);
        for (int i = 0; i < cycles; ++i) {
            CheckProjection(renderer, 1);
            CheckProjection(renderer, 4);
            CheckIsolatedLayer(renderer, 1);
            CheckIsolatedLayer(renderer, 4);
        }
        std::cout << "Volume projection checks passed (" << cycles << " cycles)\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
