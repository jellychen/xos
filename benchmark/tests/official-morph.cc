/**
 * @file official-morph.cc
 * @brief Match the authored deformation, lighting and camera of the r187 morph examples.
 */

#include "official-morph.h"
#include "official-frame-sequence.h"
#include "official-room.h"

#include "../../components/nerion/animation/mixer.h"
#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/renderable/points.h"
#include "../../components/nerion/scene/camera/cube.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/helper/grid.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/light/hemisphere.h"
#include "../../components/nerion/scene/light/point.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/scene/texture.h"

#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Convert the examples' packed sRGB constants to linear light.
 * @param rgb Color in 0xRRGGBB order.
 * @return Opaque scene color.
 */
Color Linear(unsigned rgb) {
    const auto channel = [](unsigned value) {
        const auto s = (value & 255) / 255.0f;
        return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
    };
    return {channel(rgb >> 16), channel(rgb >> 8), channel(rgb), 1};
}

/**
 * @brief Retain the same model, controls and environment across all sampled poses.
 */
class MorphScene final {
public:

    /**
     * @brief Load only the selected example and match the page's canvas samples.
     * @param sample Stock page to reproduce.
     * @param examples Directory containing models and textures.
     */
    MorphScene(OfficialMorph sample, const std::filesystem::path& examples)
        : sample_(sample),
          camera_(
              45,
              sample == OfficialMorph::ROBOT    ? 0.25f
              : sample == OfficialMorph::SPHERE ? 0.2f
                                                : 1,
              sample == OfficialMorph::ROBOT || sample == OfficialMorph::SPHERE ? 100 : 20) {
        scene_.mirrored_msaa_ = sample != OfficialMorph::SPHERE;
        scene_.SetMsaaSamples(scene_.mirrored_msaa_ ? 4 : 1);
        switch (sample) {
        case OfficialMorph::BOX:    BuildBox(); break;
        case OfficialMorph::SPHERE: BuildSphere(examples); break;
        case OfficialMorph::ROBOT:  BuildRobot(examples); break;
        case OfficialMorph::FACE:   BuildFace(examples); break;
        }
    }

    /**
     * @brief Apply the same time or slider values as the browser capture hook.
     * @param frame One-based tick on a 60 Hz timeline.
     */
    void SetPose(unsigned frame) {
        if (sample_ == OfficialMorph::BOX) {
            const float t = (frame - 1) % 194 / 97.0f;
            mesh_->SetMorphWeight("Spherify", std::abs(std::sin(std::numbers::pi_v<float> * t)));
            mesh_->SetMorphWeight("Twist", 1 - std::abs(t - 1));
        } else if (sample_ == OfficialMorph::SPHERE) {
            /*
             * The glTF supplies a quarter turn around X. The page overwrites
             * Z and advances Y in XYZ order. Compose the quaternion explicitly
             * to avoid losing the imported rotation at the Euler branch cut.
             */
            const auto a              = frame / 240.0f;
            const auto c              = (std::cos(a) - std::sin(a)) * 0.5f;
            const auto s              = (std::cos(a) + std::sin(a)) * 0.5f;
            sphere_node_->quaternion_ = std::array{s, -c, s, c};
            mesh_->SetMorphWeight(1, 1 - std::abs(frame % 240 / 120.0f - 1));
        } else {
            mixer_.SetTime(frame / 60.0);
            if (sample_ == OfficialMorph::ROBOT) {
                mesh_->SetMorphWeight("Surprised", 1 - std::abs(frame % 196 / 98.0f - 1));
            }
        }
    }

    /**
     * @brief Bind the original perspective camera to the scene.
     * @return Non-owning view valid for this fixture's lifetime.
     */
    [[nodiscard]] SceneView View() const {
        return {scene_, camera_};
    }

    /**
     * @brief Select the filmic transform only for the face example.
     * @return Canvas color conversion requested by the stock page.
     */
    [[nodiscard]] OutputTransform Output() const {
        return OutputTransform::DisplaySrgb(probe_ ? ToneMapping::ACES_FILMIC : ToneMapping::NONE);
    }

    /**
     * @brief Render the face's environment once before the first capture.
     * @param renderer Device owning the destination cube.
     */
    void Prepare(Isolated& renderer) const {
        if (probe_) {
            probe_->Update(renderer, *room_);
        }
    }

    /**
     * @brief Build the same environment outside the benchmark timing interval.
     * @param device Device used to execute the measured frames.
     * @param compositor Builder of the six probe faces.
     */
    void Prepare(Detail::Device& device, Detail::Compositor& compositor) const {
        if (probe_) {
            device.Update(compositor.BuildCube(*probe_, *room_, {0, 0, 0, 1}));
            compositor.Finish(true);
        }
    }

private:

    /**
     * @brief Generate two absolute targets without modifying the shared primitive.
     */
    void BuildBox() {
        camera_.position_.z_ = 10;
        camera_.LookAt(0, 0, 0);
        scene_.background_ = Linear(0x8fbcd4);
        scene_.CreateChild<AmbientLight>(*scene_.background_, 1.5f);
        scene_.CreateChild<PointLight>(Linear(0xffffff), 200)->position_ = camera_.position_;
        MeshPhongMaterial material;
        material.color_       = Linear(0xff0000);
        material.flat_shaded_ = true;
        const auto base       = Geometry::Box(2, 2, 2, 32, 32, 32);
        mesh_                 = scene_.CreateChild<Mesh>(base, material);
        std::array<MorphTarget, 2> targets;
        targets[0].name_ = "Spherify";
        targets[1].name_ = "Twist";
        for (auto& target : targets) {
            target.relative_ = false;
            target.positions_.reserve(base->Vertices().size());
        }
        /*
         * The radial projection uses all three coordinates. Rotating the
         * stretched box independently keeps both targets in the same basis.
         */
        const auto project = [](float x, float y, float z) {
            return x * std::sqrt(1 - (y * y + z * z) * 0.5f + y * y * z * z / 3);
        };
        for (const auto& vertex : base->Vertices()) {
            const auto [x, y, z] = vertex.position_;
            targets[0].positions_.push_back({project(x, y, z), project(y, z, x), project(z, x, y)});
            const auto a = std::numbers::pi_v<float> * x * 0.5f;
            targets[1].positions_.push_back(
                {2 * x, y * std::cos(a) - z * std::sin(a), y * std::sin(a) + z * std::cos(a)});
        }
        mesh_->SetMorphTargets(targets);
    }

    /**
     * @brief Drive both the triangle mesh and its textured sprite overlay from a single pose.
     * @param examples Root of the r187 example assets.
     */
    void BuildSphere(const std::filesystem::path& examples) {
        camera_.position_.Set(0, 5, 5);
        camera_.LookAt(0, 0, 0);
        scene_.CreateChild<PointLight>(Linear(0xff2200), 50000)->position_.Set(100, 100, 100);
        scene_.CreateChild<PointLight>(Linear(0x22ff00), 10000)->position_.Set(-100, -100, -100);
        scene_.CreateChild<AmbientLight>(Linear(0x111111));
        const auto asset = ModelLoader{}.Load(
            examples / "models/gltf/AnimatedMorphSphere/glTF/AnimatedMorphSphere.gltf");
        const auto meshes = asset.MorphMeshes();
        if (meshes.size() != 1 || meshes.front()->GetGeometry()->MorphTargets().size() != 2) {
            throw std::runtime_error("Expected one sphere with two morph targets");
        }
        scene_.Add(asset.scene_);
        /*
         * Nerion keeps the glTF node transform above its primitive children.
         * Rotate that node once so both the mesh and the overlay inherit it.
         */
        sphere_node_ = asset.scene_->GetObjectByName("AnimatedMorphSphere");
        if (!sphere_node_) {
            throw std::runtime_error("Missing AnimatedMorphSphere transform");
        }
        mesh_ = meshes.front();
        PointsMaterial points;
        points.size_             = 10;
        points.size_attenuation_ = false;
        /*
         * The stock TextureLoader minifies the 32-pixel disc with trilinear
         * filtering. The default native sampler reads only its full-size level.
         */
        points.map_ = Texture::Load(
            examples / "textures/sprites/disc.png",
            TextureColorSpace::LINEAR,
            {.mipmap_ = TextureSampling::Mipmap::LINEAR});
        points.alpha_test_ = 0.5f;
        mesh_->CreateChild<Points>(*mesh_, points);
    }

    /**
     * @brief Play the walk action and drive the expression separately from the skeleton.
     * @param examples Root of the r187 example assets.
     */
    void BuildRobot(const std::filesystem::path& examples) {
        camera_.position_.Set(-5, 3, 10);
        camera_.LookAt(0, 2, 0);
        scene_.background_ = Linear(0xe0e0e0);
        scene_.fog_        = Fog{*scene_.background_, 20, 100};
        scene_.CreateChild<HemisphereLight>(Linear(0xffffff), Linear(0x8d8d8d), 3)
            ->position_.Set(0, 20, 0);
        scene_.CreateChild<DirectionalLight>(Linear(0xffffff), 3)->position_.Set(0, 20, 10);
        MeshPhongMaterial floor;
        floor.color_                = Linear(0xcbcbcb);
        floor.depth_write_override_ = false;
        scene_.CreateChild<Mesh>(Geometry::Plane(2000, 2000), floor)->rotation_.x_ =
            -std::numbers::pi_v<float> / 2;
        const auto grid              = scene_.CreateChild<GridHelper>(200, 40, Color{}, Color{});
        grid->material_.opacity_     = 0.2f;
        grid->material_.transparent_ = true;
        const auto asset =
            ModelLoader{}.Load(examples / "models/gltf/RobotExpressive/RobotExpressive.glb");
        const auto walk   = asset.FindAnimation("Walking");
        const auto meshes = asset.MorphMeshes();
        if (!walk || meshes.empty()) {
            throw std::runtime_error("Missing robot walk or expression controls");
        }
        scene_.Add(asset.scene_);
        mesh_ = meshes.front();
        mixer_.ClipAction(walk).Play();
    }

    /**
     * @brief Use the first face clip with the stock room's image-based lighting.
     * @param examples Root of the r187 example assets.
     */
    void BuildFace(const std::filesystem::path& examples) {
        camera_.position_.Set(-1.8f, 0.8f, 3);
        camera_.LookAt(0, 0.15f, -0.2f);
        scene_.background_ = Linear(0x666666);
        const auto asset   = ModelLoader{}.Load(examples / "models/gltf/facecap.glb");
        const auto meshes  = asset.MorphMeshes();
        if (asset.animations_.empty() || meshes.empty() ||
            meshes.front()->GetGeometry()->MorphTargets().size() != 52) {
            throw std::runtime_error("Expected the compressed 52-channel face capture");
        }
        scene_.Add(asset.scene_);
        mixer_.ClipAction(asset.animations_.front()).Play();
        room_ = std::make_unique<Scene>();
        ConfigureOfficialRoom(*room_);
        const auto target   = std::make_shared<CubeRenderTarget>(256, true);
        probe_              = std::make_unique<CubeCamera>(0.1f, 100, target);
        scene_.environment_ = target->GetEnvironment();
    }

    /**
     * @brief Selects the deterministic update path.
     */
    OfficialMorph sample_;

    /**
     * @brief Owns all model nodes referenced by the animation mixer.
     */
    Scene scene_;

    /**
     * @brief Original camera in the example's world units.
     */
    PerspectiveCamera camera_;

    /**
     * @brief Manually controlled deformation channels.
     */
    std::shared_ptr<Mesh> mesh_;

    /**
     * @brief Borrowed transform of the sphere node retained by scene_.
     */
    Object3D* sphere_node_{};

    /**
     * @brief Tracks bound to the loaded model instance.
     */
    AnimationMixer mixer_;

    /**
     * @brief Temporary lighting geometry required by the face page.
     */
    std::unique_ptr<Scene> room_;

    /**
     * @brief Retains the face's environment on the current backend.
     */
    std::unique_ptr<CubeCamera> probe_;
};

}  // namespace

/**
 * @brief Render the original poses at fixed ticks for direct pixel comparison.
 * @param renderer Native capture renderer.
 * @param sample Example to load.
 * @param examples Asset directory.
 * @return Combined three-frame capture.
 */
Image CaptureOfficialMorph(
    Isolated&                    renderer,
    OfficialMorph                sample,
    const std::filesystem::path& examples) {
    MorphScene fixture{sample, examples};
    fixture.Prepare(renderer);
    return CaptureOfficialFrames(
        renderer,
        fixture.View(),
        [&](unsigned frame) { fixture.SetPose(frame); },
        kOfficialCaptureFrames,
        fixture.Output(),
        true);
}

/**
 * @brief Replay fixed animation steps while measuring native rendering.
 * @param options Backend to measure.
 * @param sample Example to load.
 * @param examples Asset directory.
 */
void BenchmarkOfficialMorph(
    const IsolatedOptions&       options,
    OfficialMorph                sample,
    const std::filesystem::path& examples) {
    MorphScene fixture{sample, examples};
    BenchmarkOfficialFrames(
        options,
        fixture.View(),
        [&](unsigned frame) { fixture.SetPose(frame); },
        fixture.Output(),
        [&](Detail::Device& device, Detail::Compositor& compositor) {
            fixture.Prepare(device, compositor);
        },
        true);
}

}  // namespace XOS::Nerion::test
