/**
 * @file headless-smoke.cc
 * @brief Checks headless initialization, configured-size readback and disabled features.
 */

#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/tracer/tracer.h"

#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::Nerion;

/**
 * @brief Verify a condition in a release build.
 * @param condition Assertion result.
 * @param message Diagnostic on failure.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Translate the backend name supplied to the smoke test.
 * @param name Backend command-line argument.
 * @return Explicit device policy.
 */
Backend ParseBackend(std::string_view name) {
    if (name == "metal") {
        return Backend::METAL;
    }
    if (name == "gles") {
        return Backend::GLES;
    }
    if (name == "vulkan") {
        return Backend::VULKAN;
    }
    if (name == "d3d12") {
        return Backend::D3D12;
    }
    throw std::invalid_argument("Expected metal, gles, vulkan or d3d12");
}

/**
 * @brief Verify that optional import entry points still diagnose disabled codecs.
 */
void VerifyDisabledFeatures() {
#if defined(NXR_DISABLE_OBJ)
    try {
        static_cast<void>(ModelLoader{}.Load("missing.obj"));
        throw std::logic_error("Disabled OBJ loader unexpectedly returned");
    } catch (const std::runtime_error& error) {
        Require(std::string_view{error.what()}.find("OBJ loading is disabled") != std::string_view::npos,
                "Disabled OBJ loader did not report its build configuration");
    }
#endif
#if defined(NXR_DISABLE_PATH_TRACING)
    const auto tracing = Tracer::CheckBackend(TraceBackend::AUTO);
    Require(!tracing.compiled_ && !tracing.available_ && !tracing.reason_.empty(),
            "Disabled tracing reported a usable device");
#endif
}

}  // namespace

/**
 * @brief Exercise a real GPU without supplying any operating-system surface.
 * @param argc Argument count.
 * @param argv Optional backend, PNG output path and ANGLE library directory.
 * @return Process status.
 */
int main(int argc, char** argv) {
    try {
        // Invalid dimensions must be rejected before a graphics backend is probed.
        try {
            Isolated invalid{0, 32};
            throw std::logic_error("Headless initialization accepted an empty extent");
        } catch (const std::invalid_argument&) {
        }
        const auto options = IsolatedOptions{
            .backend_ = argc > 1 ? ParseBackend(argv[1]) : Backend::AUTOMATIC,
            .angle_library_directory_ = argc > 3 ? argv[3] : ""
        };
        Isolated renderer{53, 37, options};
        Require(!renderer.GetDriverName().empty() || renderer.GetBackend() == Backend::METAL,
                "Headless initialization did not open the selected device");

        Scene scene;
        [[maybe_unused]] const auto cube =
            scene.CreateChild<Mesh>(Geometry::Box(), MeshBasicMaterial{{1, 0, 0, 1}});
        PerspectiveCamera camera;
        camera.position_.z_ = 4;
        const auto image    = renderer.RenderToImage(scene, camera);
        const auto explicitImage = renderer.RenderToImage(scene, camera, {53, 37});
        Require(image.size_ == PixelSize{53, 37} && image.pixels_ == explicitImage.pixels_,
                "Configured-size capture differs from explicit capture");
        const auto center = 4 * (18 * 53 + 26);
        Require(image.pixels_[center] == 255 && image.pixels_[center + 1] == 0,
                "The headless frame did not contain the mesh");

        renderer.Add(SceneView{scene, camera});
        Require(renderer.RenderToImage().pixels_ == image.pixels_,
                "Headless View Tree and standalone captures differ");
        renderer.Resize({29, 23});
        Require(renderer.RenderToImage().size_ == PixelSize{29, 23},
                "Changing the headless framebuffer did not update the default extent");
        if (argc > 2) {
            // The configured-size export must produce a valid PNG signature.
            renderer.SavePng(scene, camera, argv[2]);
            std::ifstream png{argv[2], std::ios::binary};
            constexpr std::array<unsigned char, 8> kPng{137, 80, 78, 71, 13, 10, 26, 10};
            std::array<unsigned char, kPng.size()> signature{};
            png.read(reinterpret_cast<char*>(signature.data()), signature.size());
            Require(signature == kPng, "Headless PNG export did not write a PNG");
        }
        VerifyDisabledFeatures();
        std::cout << "Headless initialization, View Tree, image resize and feature gates passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
