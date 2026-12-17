/**
 * @file environment-rotation.cc
 * @brief Capture the direction-coded panorama used by environment-rotation.mjs.
 * @details Run nerion_environment_tests BACKEND OUTPUT [ANGLE_DIRECTORY] after generating
 * the pose file. Each pose changes an existing Scene without replacing its materials or atlas.
 */

#include "official-frame-sequence.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/ibl/environment.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/utils/write-png.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string_view>

namespace XOS::Nerion::test {

/**
 * @brief Encode world XYZ in linear RGB so a wrong sign changes the observed color.
 * @return A single panorama shared by all poses and both lighting and background.
 */
std::shared_ptr<const Environment> DirectionMap() {
    constexpr PixelSize kSize{512, 256};
    constexpr float     kPi = std::numbers::pi_v<float>;
    std::vector<float>  pixels;
    pixels.reserve(kSize.width_ * kSize.height_ * 3);
    /*
     * Nerion receives top-down rows. The browser fixture flips the same rows
     * at upload so that the north pole is positive Y for both renderers.
     */
    for (int y = 0; y < kSize.height_; ++y) {
        const float theta = kPi * (y + 0.5f) / kSize.height_;
        for (int x = 0; x < kSize.width_; ++x) {
            const float phi = 2 * kPi * ((x + 0.5f) / kSize.width_ - 0.5f);
            pixels.push_back(0.5f + 0.42f * std::sin(theta) * std::cos(phi));
            pixels.push_back(0.5f + 0.42f * std::cos(theta));
            pixels.push_back(0.5f + 0.42f * std::sin(theta) * std::sin(phi));
        }
    }
    return Environment::FromEquirectangular(kSize, pixels);
}

/**
 * @brief Cover the diffuse lobes and the independent reflectance and coating lobes.
 * @param scene Destination for two rows of flat and curved receivers.
 */
void AddReceivers(Scene& scene) {
    MeshStandardMaterial mirror;
    mirror.metalness_ = 1;
    mirror.roughness_ = 0.05f;
    MeshStandardMaterial satin = mirror;
    satin.roughness_            = 0.53f;
    MeshStandardMaterial coated;
    coated.roughness_           = 0.64f;
    coated.clearcoat_           = 1;
    coated.clearcoat_roughness_ = 0.15f;

    /*
     * Flat surfaces isolate the direction at the center of each sample.
     * Curved surfaces expose discontinuities between prefiltered cube faces.
     */
    const auto plane  = Geometry::Plane(1.26f, 1.26f);
    const auto sphere = Geometry::Sphere(0.65f, 64, 32);
    const auto add = [&](float x, const auto& material) {
        for (const bool flat : {true, false}) {
            auto mesh = std::make_shared<Mesh>(flat ? plane : sphere, material);
            mesh->position_.Set(x, flat ? 0.83f : -0.83f, 0);
            scene.Add(mesh);
        }
    };
    add(-2.4f, MeshLambertMaterial{});
    add(-0.8f, mirror);
    add(0.8f, satin);
    add(2.4f, coated);
}

/**
 * @brief Run lossless captures and a separate GPU completion benchmark.
 * @param options Explicit hardware selection, with no backend substitution.
 * @param root Directory containing poses.txt from the browser fixture.
 */
void RunEnvironmentTest(const IsolatedOptions& options, const std::filesystem::path& root) {
    Isolated renderer{options};
    renderer.SetOutputTransform({.srgb_ = true});
    Scene scene;
    scene.environment_                 = DirectionMap();
    scene.background_environment_      = scene.environment_;
    scene.environment_shadows_enabled_ = false;
    AddReceivers(scene);
    PerspectiveCamera camera{42, 0.1f, 100};
    camera.position_.Set(0, 0, 6);
    camera.LookAt(0, 0, 0);
    const SceneView view{scene, camera};

    std::ifstream poses{root / "poses.txt"};
    std::string   name;
    Vec3          light;
    Vec3          sky;
    unsigned      count = 0;
    /*
     * Reject incomplete rows so a stale image cannot masquerade as a pass.
     * The last row restores the first pose after all independent changes.
     */
    while (poses >> name) {
        if (name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos ||
            !(poses >> light.x_ >> light.y_ >> light.z_ >> sky.x_ >> sky.y_ >> sky.z_ >>
              scene.environment_intensity_ >> scene.background_intensity_ >>
              scene.background_blurriness_)) {
            throw std::invalid_argument("Invalid environment pose");
        }
        scene.SetEnvironmentRotation(light);
        scene.SetBackgroundRotation(sky);
        const auto image = renderer.RenderToImage(view, kOfficialCaptureSize);
        Detail::WritePng(image, root / (name + ".png"), true);
        ++count;
    }
    if (!count || !poses.eof()) {
        throw std::runtime_error("Missing environment poses");
    }
    /*
     * Time real angle changes without CPU image transfers or file writes.
     * The browser uses the same seven warmups and one hundred measured frames.
     */
    BenchmarkOfficialFrames(options, view, [&](unsigned frame) {
        const float phase = 0.03f * frame;
        scene.environment_rotation_ = phase;
        scene.background_rotation_  = -phase;
    }, renderer.GetOutputTransform(), {}, true);
}

}  // namespace XOS::Nerion::test

/**
 * @brief Require an explicit device and never report an unavailable device as passing.
 */
int main(int argc, char** argv) try {
    using namespace XOS::Nerion;
    if (argc < 3 || argc > 4) {
        throw std::invalid_argument("Expected BACKEND OUTPUT [ANGLE_DIRECTORY]");
    }
    IsolatedOptions options;
    const std::string_view backend{argv[1]};
    if (backend == "metal") {
        options.backend_ = Backend::METAL;
    } else if (backend == "gles") {
        options.backend_ = Backend::GLES;
        if (argc == 4) {
            options.angle_library_directory_ = argv[3];
        }
    } else if (backend == "vulkan") {
        options.backend_ = Backend::VULKAN;
    } else if (backend == "d3d12") {
        options.backend_ = Backend::D3D12;
    } else {
        throw std::invalid_argument("Unknown backend");
    }
    test::RunEnvironmentTest(options, argv[2]);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << std::endl;
    return 1;
}
