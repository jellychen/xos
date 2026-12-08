/**
 * @file lit-scenes.cc
 * @brief Tests rendered lit materials across the native backends and the Three.js reference.
 */

#include "lit-scenes.h"
#include "nerion/isolated.h"
#include "nerion/renderable/line-2.h"
#include "nerion/renderable/points.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/ibl/environment.h"
#include "nerion/scene/group.h"
#include "nerion/scene/scene.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/light/ambient.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/light/hemisphere.h"
#include "nerion/scene/light/point.h"
#include "nerion/scene/light/probe.h"
#include "nerion/scene/light/spot.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace {

/**
 * @brief Supply a uniform RGBA texel without having to load an external test asset.
 * @param rgba Source texel channels in red, green, blue and alpha order.
 * @param encoding Color space of the source channels.
 * @return An owned one-pixel texture encoded for the test.
 */
std::shared_ptr<const XOS::Nerion::Texture> Texel(
    std::array<std::uint8_t, 4> rgba,
    XOS::Nerion::TextureColorSpace      encoding = XOS::Nerion::TextureColorSpace::LINEAR) {
    return std::make_shared<const XOS::Nerion::Texture>(
        XOS::Nerion::Image{
            {           1,          1},
            {rgba.begin(), rgba.end()}
    },
        encoding);
}

/**
 * @brief Create a panel facing +Z with explicit top-left UVs and optional supplied tangents.
 * @param tangents Whether the test geometry provides tangent attributes.
 * @return Owned test panel geometry with the requested attributes.
 */
std::shared_ptr<const XOS::Nerion::Geometry> Panel(bool tangents) {
    // Increasing V points down, giving the tangent basis negative handedness.
    const float handedness = tangents ? -1.0f : 0.0f;
    return std::make_shared<const XOS::Nerion::Geometry>(
        std::vector<XOS::Nerion::Vertex>{
            {{-0.63f, -0.25f, 0}, {0, 1}, {0, 0, 1}, {1, 0, 0}, handedness},
            { {0.63f, -0.25f, 0}, {1, 1}, {0, 0, 1}, {1, 0, 0}, handedness},
            {  {0.63f, 0.25f, 0}, {1, 0}, {0, 0, 1}, {1, 0, 0}, handedness},
            { {-0.63f, 0.25f, 0}, {0, 0}, {0, 0, 1}, {1, 0, 0}, handedness},
    },
        std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3});
}

/**
 * @brief Verify premultiplied back-to-front blending and separation from opaque depth writes.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestLitTransparency(XOS::Nerion::Isolated& renderer) {
    XOS::Nerion::Scene             scene;
    XOS::Nerion::PerspectiveCamera camera;
    camera.position_.Set(0, 0, 3);
    camera.LookAt(0, 0, 0);
    renderer.SetClearColor({0, 0, 0, 0});

    // Submit the near surface first so traversal order alone would yield the wrong color.
    XOS::Nerion::MeshStandardMaterial glass;
    glass.transparent_  = true;
    glass.color_.a_     = 0.5f;
    glass.emissive_     = {0.8f, 0, 0, 1};
    const auto geometry = Panel(false);
    const auto near     = std::make_shared<XOS::Nerion::Mesh>(geometry, glass);
    near->position_.z_  = 0.3f;
    scene.Add(near);
    glass.color_.a_   = 0.25f;
    glass.emissive_   = {0, 0, 0.8f, 1};
    const auto far    = std::make_shared<XOS::Nerion::Mesh>(geometry, glass);
    far->position_.z_ = -0.3f;
    scene.Add(far);
    const XOS::Nerion::SceneView view{scene, camera};
    constexpr unsigned   center = (16 * 32 + 16) * 4;

    // Near red over far blue, with straight input alpha composed into premultiplied RGBA.
    const auto blended = renderer.RenderToImage(view, {32, 32});
    const auto check   = [](const XOS::Nerion::Image& image, std::array<int, 4> expected) {
        for (unsigned channel = 0; channel < expected.size(); ++channel) {
            if (std::abs(image.pixels_[center + channel] - expected[channel]) > 2) {
                throw std::runtime_error(
                    "Transparent lit draw ordering or premultiplied coverage failed");
            }
        }
    };
    check(blended, {102, 0, 26, 159});
    const XOS::Nerion::OrthographicCamera orthographic;
    const XOS::Nerion::SceneView          parallel{scene, orthographic};
    check(renderer.RenderToImage(parallel, {32, 32}), {102, 0, 26, 159});

    // A late-inserted opaque surface blocks the far layer but remains below the near layer.
    const XOS::Nerion::MeshBasicMaterial blocker{
        {0, 0.6f, 0, 1},
        {}
    };
    scene.Add(std::make_shared<XOS::Nerion::Mesh>(geometry, blocker));
    check(renderer.RenderToImage(view, {32, 32}), {102, 77, 0, 255});
    check(renderer.RenderToImage(parallel, {32, 32}), {102, 77, 0, 255});
}

/**
 * @brief Check that separate View light blocks survive repeated submissions and light edits.
 * @param renderer Renderer instance used by the test or capture.
 */
void TestLitViewIsolation(XOS::Nerion::Isolated& renderer) {
    const auto             geometry = Panel(false);
    const auto             map      = Texel({140, 140, 140, 255});
    XOS::Nerion::MeshPhongMaterial material;
    material.map_ = map;
    XOS::Nerion::Scene              a;
    XOS::Nerion::Scene              b;
    XOS::Nerion::OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 10};
    camera.position_.z_ = 2;
    a.Add(std::make_shared<XOS::Nerion::Mesh>(geometry, material));
    b.Add(std::make_shared<XOS::Nerion::Mesh>(geometry, material));
    const auto red  = std::make_shared<XOS::Nerion::AmbientLight>(XOS::Nerion::Color{1, 0, 0, 1}, 2);
    const auto blue = std::make_shared<XOS::Nerion::AmbientLight>(XOS::Nerion::Color{0, 0, 1, 1}, 2);
    a.Add(red);
    b.Add(blue);
    XOS::Nerion::ViewGroup group;
    group.Add(XOS::Nerion::SceneView{a, camera}).SetBounds({0, 0, 32, 32});
    group.Add(XOS::Nerion::SceneView{b, camera}).SetBounds({32, 0, 32, 32});

    // Both draws share their texture tuple, while the GPU must read a different ambient block.
    const auto         render = [&] { return renderer.RenderToImage(group, {64, 32}); };
    const auto         first  = render();
    constexpr unsigned left   = (16 * 64 + 16) * 4;
    constexpr unsigned right  = (16 * 64 + 48) * 4;
    if (first.pixels_[left] < 60 || first.pixels_[left + 2] != 0 || first.pixels_[right] != 0 ||
        first.pixels_[right + 2] < 60 || render().pixels_ != first.pixels_) {
        throw std::runtime_error("Shared lit maps mixed the View light blocks");
    }
    red->intensity_   = 0.0f;
    const auto second = render();
    if (second.pixels_[left] != 0 || second.pixels_[right + 2] != first.pixels_[right + 2]) {
        throw std::runtime_error("Editing one View's light affected another View");
    }
}

/**
 * @brief Verify reuse across matching draws, an intervening basic draw and a material edit.
 * @param renderer Backend rendering the same SceneView for both frames.
 */
void TestLitMaterialBinding(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize  kSize{80, 24};
    Scene                scene;
    const auto           geometry = Panel(false);
    MeshStandardMaterial pbr;
    pbr.emissive_ = {1, 0, 0, 1};
    const MeshBasicMaterial basic{
        {0, 1, 0, 1}
    };
    std::shared_ptr<Mesh> last;
    for (int index = 0; index < 4; ++index) {
        auto panel           = index == 2 ? std::make_shared<Mesh>(geometry, basic)
                                          : std::make_shared<Mesh>(geometry, pbr);
        panel->position_.x_  = float(2 * index - 3);
        panel->render_order_ = float(index);
        scene.Add(panel);
        last = std::move(panel);
    }
    OrthographicCamera camera{-4, 4, 1.2f, -1.2f, 0.1f, 10};
    camera.position_.Set(0, 0, 3);
    camera.LookAt(0, 0, 0);
    const SceneView view{scene, camera};
    const auto      check = [](const Image& image, std::array<unsigned, 4> channels) {
        for (unsigned panel = 0; panel < channels.size(); ++panel) {
            const auto center = 4 * (12 * kSize.width_ + 10 + 20 * panel);
            for (unsigned channel = 0; channel < 3; ++channel) {
                const auto expected = channel == channels[panel] ? 255 : 0;
                if (std::abs(image.pixels_[center + channel] - expected) > 2) {
                    throw std::runtime_error("A lit draw reused stale fragment material bytes");
                }
            }
        }
    };
    check(renderer.RenderToImage(view, kSize), {0, 0, 1, 0});
    // Keep the program and geometry stable while changing only the authored material payload.
    last->material_.Standard()->emissive_ = {0, 0, 1, 1};
    check(renderer.RenderToImage(view, kSize), {0, 0, 1, 2});
}

}  // namespace

/**
 * @brief Render matching PBR and Phong materials with controlled scene lights and textures.
 * @param renderer Renderer under test, already initialized for the selected GPU backend.
 * @return Owned image containing the rendered reference scene.
 */
XOS::Nerion::Image RenderThreeLitScene(XOS::Nerion::Isolated& renderer) {
    // Keep inputs synchronized with populateLitScene() in three-scene.mjs.
    renderer.SetClearColor({0.035f, 0.055f, 0.08f, 1});
    XOS::Nerion::Scene             scene;
    XOS::Nerion::PerspectiveCamera camera{43, 0.1f, 50};
    camera.position_.Set(0.45f, 0.30f, 5.2f);
    camera.LookAt(0, 0, 0);

    const auto direct =
        std::make_shared<XOS::Nerion::DirectionalLight>(XOS::Nerion::Color{1, 0.86f, 0.68f, 1}, 2.2f);
    direct->position_.Set(2.6f, 3.1f, 4.1f);
    scene.Add(direct);
    const auto point = std::make_shared<XOS::Nerion::PointLight>(XOS::Nerion::Color{0.52f, 0.68f, 1, 1}, 6, 6.8f);
    point->position_.Set(-1.7f, 0.7f, 2.4f);
    scene.Add(point);
    scene.Add(std::make_shared<XOS::Nerion::AmbientLight>(XOS::Nerion::Color{0.62f, 0.75f, 1, 1}, 0.44f));

    // Left sphere uses packed metallic-roughness, occlusion, sRGB base color and emissive textures.
    XOS::Nerion::MeshStandardMaterial pbr;
    pbr.color_                  = {0.38f, 0.18f, 0.08f, 1};
    pbr.roughness_              = 0.76f;
    pbr.metalness_              = 0.72f;
    pbr.ior_                    = 1.68f;
    pbr.map_                    = XOS::Nerion::Texture::Checkerboard(5, 3, XOS::Nerion::TextureColorSpace::SRGB);
    pbr.metallic_roughness_map_ = Texel({182, 182, 208, 255});
    pbr.ao_map_                 = Texel({127, 255, 255, 255});
    pbr.ao_map_intensity_       = 0.7f;
    pbr.emissive_               = {0.07f, 0.04f, 0.02f, 1};
    pbr.emissive_map_           = Texel({95, 190, 246, 255}, XOS::Nerion::TextureColorSpace::SRGB);
    const auto sphere           = XOS::Nerion::Geometry::Sphere(0.65f, 32, 20);
    const auto left             = std::make_shared<XOS::Nerion::Mesh>(sphere, pbr);
    left->position_.Set(-0.94f, 0.34f, 0);
    left->scale_.Set(-1.15f, 0.95f, 1);
    scene.Add(left);

    // Right sphere uses Phong highlights with a non-white specular factor and red-channel map.
    XOS::Nerion::MeshPhongMaterial phong;
    phong.color_        = {0.10f, 0.31f, 0.65f, 1};
    phong.specular_     = {0.30f, 0.25f, 0.20f, 1};
    phong.shininess_    = 21;
    phong.specular_map_ = Texel({168, 255, 255, 255});
    const auto right    = std::make_shared<XOS::Nerion::Mesh>(sphere, phong);
    right->position_.Set(0.89f, 0.33f, 0.04f);
    scene.Add(right);

    // The two panels use the same tangent-space texture through separate tangent-generation paths.
    XOS::Nerion::MeshStandardMaterial mapped;
    mapped.color_        = {0.22f, 0.5f, 0.24f, 1};
    mapped.roughness_    = 0.42f;
    mapped.normal_map_   = Texel({162, 92, 236, 255});
    mapped.normal_scale_ = {0.65f, 0.78f};
    for (int side : {-1, 1}) {
        const auto surface = std::make_shared<XOS::Nerion::Mesh>(Panel(side > 0), mapped);
        surface->position_.Set(side * 0.93f, -0.83f, 0.1f);
        surface->rotation_.Set(0, side * 0.23f, 0);
        scene.Add(surface);
    }

    // Lower left applies a geometry-local normal after nonuniform scaling.
    mapped.normal_map_space_ = XOS::Nerion::NormalMapSpace::OBJECT;
    mapped.normal_map_       = Texel({104, 177, 241, 255});
    const auto objectNormals = std::make_shared<XOS::Nerion::Mesh>(Panel(false), mapped);
    objectNormals->position_.Set(-0.93f, -1.48f, 0);
    objectNormals->rotation_.Set(0.20f, -0.32f, 0.06f);
    objectNormals->scale_.Set(1, 0.85f, 1.3f);
    scene.Add(objectNormals);

    // Lower right uses one asymmetric height image for bump gradients and vertex displacement.
    const auto height = std::make_shared<const XOS::Nerion::Texture>(XOS::Nerion::Image{
        {2, 2},
        {
         0, 255,
         255, 255,
         128, 255,
         255, 255,
         60, 255,
         255, 255,
         255, 255,
         255, 255,
         }
    });
    mapped.normal_map_.reset();
    mapped.bump_map_           = height;
    mapped.bump_scale_         = 2.5f;
    mapped.displacement_map_   = height;
    mapped.displacement_scale_ = 0.52f;
    mapped.displacement_bias_  = -0.12f;
    const auto bumped          = std::make_shared<XOS::Nerion::Mesh>(Panel(false), mapped);
    bumped->position_.Set(0.93f, -1.48f, 0);
    bumped->rotation_.Set(0.26f, 0.38f, 0.12f);
    scene.Add(bumped);

    // Overlapping emissive panels expose incorrect alpha ordering without needing direct light.
    XOS::Nerion::MeshStandardMaterial opacity;
    opacity.color_       = {0, 0, 0, 0.5f};
    opacity.ior_         = 1;
    opacity.transparent_ = true;
    opacity.emissive_    = {0.68f, 0.04f, 0.03f, 1};
    const auto near      = std::make_shared<XOS::Nerion::Mesh>(Panel(false), opacity);
    near->position_.Set(-0.28f, 1.45f, 0.36f);
    near->scale_.Set(0.76f, 0.56f, 1);
    scene.Add(near);
    opacity.color_.a_ = 0.38f;
    opacity.emissive_ = {0.03f, 0.15f, 0.8f, 1};
    const auto far    = std::make_shared<XOS::Nerion::Mesh>(near->GetGeometry(), opacity);
    far->position_.Set(0.23f, 1.45f, -0.20f);
    far->scale_ = near->scale_;
    scene.Add(far);
    return renderer.RenderToImage(XOS::Nerion::SceneView{scene, camera}, {320, 240});
}

/**
 * @brief Capture a textured Matcap, perturbed normals, flat fallback, and an opacity mask.
 * @param renderer Native renderer under test.
 * @param orthographic Whether to use the reference's parallel view.
 * @return Linear pixels using the same camera, colors and texture storage as Three.js.
 */
XOS::Nerion::Image RenderThreeMatcap(XOS::Nerion::Isolated& renderer, bool orthographic) {
    using namespace XOS::Nerion;
    Scene              scene;
    PerspectiveCamera  perspective{43, 0.1f, 50};
    OrthographicCamera parallel{-2, 2, 1.5f, -1.5f, 0.1f, 50};
    Camera& camera = orthographic ? static_cast<Camera&>(parallel) : perspective;
    camera.position_.Set(0.28f, 0.12f, 4.2f);
    camera.LookAt(0, 0, 0);
    scene.fog_ = Fog{{0.09f, 0.15f, 0.21f, 1}, 3.1f, 6};

    // The asymmetric disk detects a flipped axis and its zero alpha must not affect coverage.
    auto disk = Image{{8, 8}, {}};
    for (unsigned y = 0; y < 8; ++y) {
        for (unsigned x = 0; x < 8; ++x) {
            disk.pixels_.insert(disk.pixels_.end(), {
                std::uint8_t(50 + 21 * x), std::uint8_t(47 + 22 * y),
                std::uint8_t(157 - 9 * x + 8 * y), 0});
        }
    }
    const auto sphere = Geometry::Sphere(0.44f, 32, 20);
    const auto add    = [&](const std::shared_ptr<const Geometry>& geometry,
                            const MeshMatcapMaterial& material, float x, float y) {
        const auto mesh = std::make_shared<Mesh>(geometry, material);
        mesh->position_.Set(x, y, 0);
        scene.Add(mesh);
    };
    MeshMatcapMaterial baked;
    baked.matcap_ = std::make_shared<const Texture>(std::move(disk), TextureColorSpace::SRGB);
    baked.color_  = {0.85f, 0.79f, 0.98f, 1};
    add(sphere, baked, -0.78f, 0.58f);

    // Move the silhouette and tilt the sampled normal independently.
    auto mapped                = baked;
    mapped.normal_map_         = Texel({162, 85, 238, 255});
    mapped.normal_scale_       = {0.8f, 0.65f};
    mapped.displacement_map_   = Texel({132, 0, 0, 255});
    mapped.displacement_scale_ = 0.21f;
    mapped.displacement_bias_  = -0.03f;
    add(sphere, mapped, 0.78f, 0.58f);

    MeshMatcapMaterial fallback;
    fallback.color_       = {0.76f, 0.57f, 0.42f, 1};
    fallback.flat_shaded_ = true;
    fallback.fog_         = false;
    add(Geometry::Sphere(0.44f, 16, 10), fallback, -0.78f, -0.58f);

    auto masked         = baked;
    masked.map_         = Texel({215, 174, 135, 228});
    masked.alpha_map_   = std::make_shared<const Texture>(
        Image{{2, 2}, {255, 0, 255, 0, 255, 245, 255, 0, 255, 180, 255, 0, 255, 230, 255, 0}});
    masked.opacity_     = 0.72f;
    masked.alpha_test_  = 0.31f;
    masked.transparent_ = true;
    add(sphere, masked, 0.78f, -0.58f);

    // Require the baked color to be invariant when an unrelated scene light is introduced.
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    const SceneView view{scene, camera};
    constexpr PixelSize kSize{320, 240};
    auto color = renderer.RenderToImage(view, kSize);
    scene.Add(std::make_shared<AmbientLight>(Color{4, 1, 2, 1}, 8));
    if (renderer.RenderToImage(view, kSize).pixels_ != color.pixels_) {
        throw std::runtime_error("Scene lighting unexpectedly changed a Matcap material");
    }
    return color;
}

/**
 * @brief Compare the default Toon bands with an authored gradient and independent surface maps.
 * @param renderer Native device under test.
 * @return Scene-linear image containing four Toon surfaces.
 */
XOS::Nerion::Image RenderThreeToon(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    PerspectiveCamera camera{43, 0.1f, 50};
    camera.position_.Set(0.31f, 0.15f, 4.2f);
    camera.LookAt(0, 0, 0);

    // Light different parts of the signed ramp and preserve ordinary diffuse ambient response.
    const auto sun = std::make_shared<DirectionalLight>(Color{1, 0.83f, 0.61f, 1}, 1.8f);
    sun->position_.Set(-0.9f, 1.25f, 1.7f);
    const auto fill =
        std::make_shared<PointLight>(Color{0.26f, 0.57f, 1, 1}, 1.85f, 5.5f, 1.4f);
    fill->position_.Set(-1.65f, 0.15f, 0);
    const auto spot =
        std::make_shared<SpotLight>(Color{0.86f, 0.32f, 0.52f, 1}, 2.6f, 6, 0.62f, 0.7f, 1.1f);
    spot->position_.Set(1.3f, -0.4f, 2.25f);
    scene.Add(sun);
    scene.Add(fill);
    scene.Add(spot);
    scene.Add(std::make_shared<HemisphereLight>(
        Color{0.26f, 0.42f, 0.57f, 1}, Color{0.21f, 0.087f, 0.13f, 1}, 0.68f));

    const auto sphere = Geometry::Sphere(0.46f, 32, 20);
    const auto add    = [&](const std::shared_ptr<const Geometry>& geometry,
                            const MeshToonMaterial& material, float x, float y) {
        const auto mesh = std::make_shared<Mesh>(geometry, material);
        mesh->position_.Set(x, y, 0);
        scene.Add(mesh);
    };
    MeshToonMaterial bands;
    bands.color_ = {0.68f, 0.39f, 0.21f, 1};
    add(sphere, bands, -0.78f, 0.58f);

    // Only the red channel controls the ramp. Nearest filtering preserves the four bands.
    const TextureSampling nearest{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_  = TextureSampling::Filter::NEAREST};
    auto mapped                = bands;
    mapped.gradient_map_       = std::make_shared<const Texture>(
        Image{{4, 1}, {21, 255, 215, 0, 79, 12, 255, 0, 165, 140, 83, 0, 246, 30, 7, 0}},
        TextureColorSpace::LINEAR, nearest);
    mapped.color_              = {0.28f, 0.63f, 0.67f, 1};
    mapped.normal_map_         = Texel({154, 107, 239, 255});
    mapped.normal_scale_       = {0.67f, 0.82f};
    mapped.displacement_map_   = Texel({132, 0, 0, 255});
    mapped.displacement_scale_ = 0.12f;
    mapped.displacement_bias_  = -0.025f;
    add(sphere, mapped, 0.78f, 0.58f);

    // AO and baked light affect only the indirect part. Emit the purple tint separately.
    auto baked                 = bands;
    baked.color_               = {0.53f, 0.67f, 0.29f, 1};
    baked.flat_shaded_         = true;
    baked.gradient_map_        = mapped.gradient_map_;
    baked.ao_map_              = Texel({112, 255, 3, 255});
    baked.ao_map_intensity_    = 0.65f;
    baked.light_map_           = Texel({43, 30, 75, 255});
    baked.light_map_intensity_ = 1.4f;
    baked.emissive_            = {0.08f, 0.01f, 0.13f, 1};
    baked.emissive_map_        = Texel({174, 250, 205, 255});
    add(Geometry::Sphere(0.46f, 14, 10), baked, -0.78f, -0.58f);

    auto masked         = bands;
    masked.color_       = {0.6f, 0.32f, 0.73f, 1};
    masked.map_         = Texel({218, 174, 198, 235});
    masked.alpha_map_   = std::make_shared<const Texture>(
        Image{{2, 2}, {255, 0, 255, 0, 255, 245, 255, 0, 255, 180, 255, 0, 255, 233, 255, 0}});
    masked.opacity_     = 0.67f;
    masked.alpha_test_  = 0.3f;
    masked.transparent_ = true;
    add(sphere, masked, 0.78f, -0.58f);

    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0.035f, 0.055f, 0.08f, 1});
    return renderer.RenderToImage(SceneView{scene, camera}, {320, 240});
}

/**
 * @brief Match the diffuse fixture in three-scene.mjs with textured, flat and masked surfaces.
 * @param renderer Renderer initialized for the backend under test.
 * @return Linear framebuffer pixels with no output tone mapping.
 */
XOS::Nerion::Image RenderThreeLambertScene(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    renderer.SetClearColor({0.035f, 0.055f, 0.08f, 1});
    Scene scene;
    PerspectiveCamera camera{43, 0.1f, 50};
    camera.position_.Set(0.1f, 0.15f, 4.6f);
    camera.LookAt(0, 0, 0);

    // Light the diffuse lobe with both a direction and a distance-dependent source.
    const auto sun = std::make_shared<DirectionalLight>(Color{1, 0.78f, 0.52f, 1}, 1.8f);
    sun->position_.Set(2, 3, 4);
    const auto point = std::make_shared<PointLight>(Color{0.45f, 0.67f, 1, 1}, 3.5f, 6);
    point->position_.Set(-1.5f, 0.65f, 1.8f);
    scene.Add(sun);
    scene.Add(point);
    scene.Add(std::make_shared<AmbientLight>(Color{0.58f, 0.71f, 1, 1}, 0.33f));

    MeshLambertMaterial smooth;
    smooth.color_               = {0.65f, 0.37f, 0.16f, 1};
    smooth.map_                 = Texture::Checkerboard(5, 3, TextureColorSpace::SRGB);
    smooth.light_map_           = Texel({44, 72, 115, 255});
    smooth.light_map_intensity_ = 1.6f;
    smooth.ao_map_              = Texel({99, 0, 255, 255});
    smooth.ao_map_intensity_    = 0.72f;
    smooth.emissive_            = {0.08f, 0.05f, 0.03f, 1};
    smooth.emissive_map_        = Texel({95, 190, 246, 255}, TextureColorSpace::SRGB);
    const auto left             = std::make_shared<Mesh>(Geometry::Sphere(0.62f, 32, 20), smooth);
    left->position_.Set(-0.83f, 0.4f, 0);
    scene.Add(left);

    MeshLambertMaterial flat;
    flat.color_       = {0.16f, 0.55f, 0.32f, 1};
    flat.flat_shaded_ = true;
    const auto right  = std::make_shared<Mesh>(Geometry::Sphere(0.62f, 12, 8), flat);
    right->position_.Set(0.83f, 0.4f, 0);
    scene.Add(right);

    // R and A stay opaque. Reading any channel other than green would fill the cutout.
    MeshLambertMaterial cutout;
    cutout.color_       = {0.22f, 0.36f, 0.62f, 1};
    cutout.normal_map_  = Texel({162, 92, 236, 255});
    cutout.alpha_map_   = std::make_shared<const Texture>(
        Image{{2, 1}, {255, 255, 255, 255, 255, 30, 255, 255}});
    cutout.alpha_test_  = 0.56f;
    const auto panel    = Panel(false);
    const auto masked   = std::make_shared<Mesh>(panel, cutout);
    masked->position_.Set(-0.83f, -0.77f, 0);
    scene.Add(masked);
    cutout.alpha_test_   = 0;
    cutout.transparent_  = true;
    cutout.opacity_      = 0.64f;
    const auto blended   = std::make_shared<Mesh>(panel, cutout);
    blended->position_.Set(0.83f, -0.77f, 0);
    scene.Add(blended);
    return renderer.RenderToImage(SceneView{scene, camera}, {320, 240});
}

/**
 * @brief Draw six spheres that isolate cube blending, filtering, and diffuse scene IBL.
 * @param renderer Renderer initialized for the backend under test.
 * @param basic Compare Basic with a coarse mesh so vertex ray interpolation is observable.
 * @return Linear pixels in the same layout as PopulateClassicEnvironment() in three-scene.mjs.
 */
XOS::Nerion::Image RenderThreeClassicEnvironment(XOS::Nerion::Isolated& renderer, bool basic) {
    using namespace XOS::Nerion;
    using Combine = MeshEnvironmentParameters::Combine;
    using Mapping = MeshEnvironmentParameters::Mapping;
    Scene scene;
    scene.background_ = Color{0.035f, 0.055f, 0.08f, 1};
    PerspectiveCamera camera{43, 0.1f, 50};
    camera.position_.Set(0, 0, 4.2f);
    camera.LookAt(0, 0, 0);

    // Constant radiance isolates the shared scene IBL gain from PMREM kernel differences.
    constexpr std::array kRadiance{0.125f, 0.25f, 0.375f};
    scene.environment_           = Environment::FromEquirectangular({1, 1}, kRadiance);
    scene.environment_intensity_ = 0.78f;
    const auto sun = std::make_shared<DirectionalLight>(Color{1, 0.8f, 0.59f, 1}, 1.25f);
    sun->position_.Set(2, 3, 4);
    scene.Add(sun);
    scene.Add(std::make_shared<AmbientLight>(Color{0.64f, 0.8f, 1, 1}, 0.24f));

    // Asymmetric gradients inside six distinct faces expose face, X flip, and rotation errors.
    constexpr int kEdge = 16;
    std::array<Image, 6> faces;
    for (int face = 0; face < 6; ++face) {
        auto& image = faces[face];
        image.size_ = {kEdge, kEdge};
        image.pixels_.reserve(kEdge * kEdge * 4);
        for (int y = 0; y < kEdge; ++y) {
            for (int x = 0; x < kEdge; ++x) {
                const std::array rgba{
                    std::uint8_t(24 + face * 31 + x * 2),
                    std::uint8_t(32 + face * 7 + y * 11),
                    std::uint8_t(20 + face * 29 + (x + y) * 2),
                    std::uint8_t{255}};
                image.pixels_.insert(image.pixels_.end(), rgba.begin(), rgba.end());
            }
        }
    }
    const auto linear = CubeTexture::FromFaces(faces, TextureColorSpace::LINEAR);
    const auto srgb   = CubeTexture::FromFaces(
        faces, TextureColorSpace::SRGB, TextureSampling::Filter::NEAREST);
    const auto red = std::make_shared<const Texture>(
        Image{{2, 1}, {38, 255, 185, 255, 207, 20, 45, 255}});
    const auto sphere = Geometry::Sphere(0.46f, basic ? 12u : 44u, basic ? 8u : 28u);
    const auto add = [&](const MeshMaterial& material, float x, float y) {
        const auto mesh = std::make_shared<Mesh>(sphere, material);
        mesh->position_.Set(x, y, 0);
        scene.Add(mesh);
    };
    const auto capture = [&](const std::array<std::array<int, 5>, 6>& probes) {
        auto image = renderer.RenderToImage(SceneView{scene, camera}, {320, 240});
        // A few interior samples protect unattended native runs. The browser fixture also checks
        // the sphere silhouettes, texture gradients, seams and rotation.
        for (const auto& [x, y, r, g, b] : probes) {
            const auto offset = static_cast<std::size_t>(y * image.size_.width_ + x) * 4;
            if (std::abs(image.pixels_.at(offset) - r) > 3 ||
                std::abs(image.pixels_.at(offset + 1) - g) > 3 ||
                std::abs(image.pixels_.at(offset + 2) - b) > 3) {
                throw std::runtime_error("Cube environment blend diverged from Three.js r187");
            }
        }
        return image;
    };

    if (basic) {
        MeshBasicMaterial reflect;
        reflect.color_ = {0.68f, 0.46f, 0.28f, 1};
        reflect.unlit_.environment_ = {.env_map_ = linear, .reflectivity_ = 0.84f};
        reflect.unlit_.specular_map_ = red;
        add(reflect, -1.23f, 0.64f);

        MeshBasicMaterial mix;
        mix.color_ = {0.27f, 0.44f, 0.36f, 1};
        mix.unlit_.environment_ = {
            .env_map_ = srgb, .env_map_rotation_ = {0.30f, 1.15f, -0.47f},
            .combine_ = Combine::MIX, .reflectivity_ = 0.72f};
        mix.unlit_.specular_map_ = red;
        add(mix, 0, 0.64f);

        MeshBasicMaterial refract;
        refract.color_ = {0.27f, 0.18f, 0.31f, 1};
        refract.unlit_.environment_ = {
            .env_map_ = linear, .env_map_rotation_ = {-0.18f, -0.54f, 0.39f},
            .combine_ = Combine::ADD, .env_map_mode_ = Mapping::REFRACTION,
            .reflectivity_ = 0.62f, .refraction_ratio_ = 0.64f};
        add(refract, 1.23f, 0.64f);

        // The lower row checks backing-face rays, the two-pass blend and the zero-strength path.
        refract.side_ = MaterialSide::BACK;
        add(refract, -1.23f, -0.64f);
        refract.side_ = MaterialSide::DOUBLE;
        refract.transparent_ = true;
        refract.opacity_ = 0.58f;
        refract.depth_write_override_ = true;
        add(refract, 0, -0.64f);
        mix.unlit_.environment_.reflectivity_ = 0;
        add(mix, 1.23f, -0.64f);
        constexpr std::array kBasicProbes{
            std::array{70, 73, 162, 109, 67},
            std::array{160, 73, 62, 107, 83},
            std::array{250, 73, 188, 116, 195},
            std::array{70, 167, 144, 105, 154},
            std::array{160, 167, 153, 105, 162},
            std::array{250, 167, 69, 112, 92},
        };
        return capture(kBasicProbes);
    }

    // Use the independent red strength map alongside Lambert's property map slot.
    MeshLambertMaterial multiply;
    multiply.color_          = {0.68f, 0.46f, 0.28f, 1};
    multiply.emissive_       = {0.07f, 0.02f, 0.04f, 1};
    multiply.env_map_        = linear;
    multiply.reflectivity_   = 0.84f;
    multiply.specular_map_   = red;
    add(multiply, -1.23f, 0.64f);

    // Switch to an sRGB nearest cube before returning to the first cube for the next mesh.
    MeshPhongMaterial mix;
    mix.color_            = {0.27f, 0.44f, 0.36f, 1};
    mix.specular_         = {0.19f, 0.23f, 0.27f, 1};
    mix.shininess_        = 16;
    mix.env_map_          = srgb;
    mix.env_map_rotation_ = {0.30f, 1.15f, -0.47f};
    mix.reflectivity_     = 0.72f;
    mix.combine_          = Combine::MIX;
    mix.specular_map_     = red;
    add(mix, 0, 0.64f);

    MeshLambertMaterial refraction;
    refraction.color_            = {0.27f, 0.18f, 0.31f, 1};
    refraction.env_map_          = linear;
    refraction.env_map_rotation_ = {-0.18f, -0.54f, 0.39f};
    refraction.env_map_mode_     = Mapping::REFRACTION;
    refraction.refraction_ratio_ = 0.64f;
    refraction.reflectivity_     = 0.62f;
    refraction.combine_          = Combine::ADD;
    add(refraction, 1.23f, 0.64f);

    // Identical Lambert surfaces with and without an explicit cube isolate IBL precedence.
    MeshLambertMaterial diffuse;
    diffuse.color_            = {0.49f, 0.58f, 0.68f, 1};
    diffuse.ao_map_           = Texel({140, 8, 30, 255});
    diffuse.ao_map_intensity_ = 0.75f;
    add(diffuse, -1.23f, -0.64f);
    mix.env_map_.reset();
    add(mix, 0, -0.64f);
    diffuse.env_map_      = srgb;
    diffuse.reflectivity_ = 0;
    add(diffuse, 1.23f, -0.64f);
    constexpr std::array kProbes{
        std::array{70, 73, 71, 37, 26},
        std::array{160, 73, 20, 35, 20},
        std::array{250, 73, 137, 81, 132},
        std::array{70, 167, 56, 66, 78},
        std::array{160, 167, 35, 60, 53},
        std::array{250, 167, 38, 38, 37},
    };
    return capture(kProbes);
}

/**
 * @brief Separate six indirect and direct responses in a single reference frame.
 * @param renderer Device under test.
 * @return RGBA readback matching PopulateHemisphereLighting() in three-scene.mjs.
 */
XOS::Nerion::Image RenderThreeHemisphereLighting(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.background_ = Color{0.035f, 0.055f, 0.08f, 1};
    PerspectiveCamera camera{43, 0.1f, 50};
    camera.position_.Set(0.10f, 0.17f, 4.2f);
    camera.LookAt(0, 0, 0);

    const auto sky = std::make_shared<HemisphereLight>(
        Color{0.26f, 0.58f, 0.98f, 1}, Color{0.82f, 0.20f, 0.09f, 1}, 1.8f);
    scene.Add(sky);
    const auto rig = std::make_shared<Group>();
    rig->position_.Set(-0.75f, 0.40f, 0.20f);
    rig->scale_.Set(2, 0.65f, 1.3f);
    const auto fill = std::make_shared<HemisphereLight>(
        Color{0.59f, 0.63f, 0.14f, 1}, Color{0.03f, 0.29f, 0.58f, 1}, 0.86f);
    fill->position_.Set(-0.48f, 0.12f, 0.8f);
    rig->Add(fill);
    scene.Add(rig);
    const auto balanced = std::make_shared<HemisphereLight>(
        Color{0.25f, 0.70f, 0.53f, 1}, Color{0.51f, 0.23f, 0.41f, 1}, 0.27f);
    balanced->position_.Set(0, 0, 0);
    scene.Add(balanced);
    // A light outside the camera layers must not alter even the aggregate irradiance.
    const auto excluded = std::make_shared<HemisphereLight>(
        Color{1, 0, 0, 1}, Color{0, 1, 0, 1}, 6);
    excluded->layers_.Set(1);
    scene.Add(excluded);
    const auto sun = std::make_shared<DirectionalLight>(Color{1, 0.76f, 0.50f, 1}, 1.35f);
    sun->position_.Set(2, 3, 4);
    scene.Add(sun);
    scene.Add(std::make_shared<AmbientLight>(Color{0.12f, 0.19f, 0.41f, 1}, 0.27f));

    // Give the baked and occlusion maps independent UV sets that vary over different axes.
    const auto base = Geometry::Sphere(0.46f, 32, 20);
    const auto vertices = base->Vertices();
    const auto indices  = base->Indices();
    std::vector<Geometry::SecondaryUv> alternate;
    alternate.reserve(vertices.size());
    for (const auto& vertex : vertices) {
        const auto& uv = vertex.uv_;
        alternate.push_back({Vec2{1 - uv.x_, uv.y_}, Vec2{uv.y_, uv.x_}, Vec2{}});
    }
    const auto sphere = std::make_shared<Geometry>(
        std::vector<Vertex>(vertices.begin(), vertices.end()),
        std::vector<std::uint32_t>(indices.begin(), indices.end()),
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{},
        std::move(alternate));
    const auto add = [&](const MeshMaterial& material, float x, float y) {
        const auto mesh = std::make_shared<Mesh>(sphere, material);
        mesh->position_.Set(x, y, 0);
        scene.Add(mesh);
    };

    const auto baked = std::make_shared<const Texture>(
        Image{{2, 1}, {82, 24, 120, 255, 34, 144, 62, 255}}, TextureColorSpace::SRGB);
    const auto ao = std::make_shared<const Texture>(
        Image{{2, 1}, {38, 229, 79, 255, 216, 17, 26, 255}});
    MeshPhongMaterial phong;
    phong.color_               = {0.36f, 0.52f, 0.69f, 1};
    phong.specular_            = {0.26f, 0.31f, 0.38f, 1};
    phong.shininess_           = 20;
    phong.specular_map_        = Texel({166, 27, 242, 255});
    phong.normal_map_          = Texel({150, 80, 240, 255});
    phong.emissive_            = {0.028f, 0.04f, 0.02f, 1};
    phong.light_map_           = Texture::WithCoordinates(baked, {1, {0.10f, 0}, {0.76f, 1}});
    phong.light_map_intensity_ = 1.65f;
    phong.ao_map_              = Texture::WithCoordinates(ao, {2, {0.14f, 0}, {0.72f, 1}});
    phong.ao_map_intensity_    = 0.8f;
    add(phong, -1.23f, 0.64f);
    phong.ao_map_intensity_ = 0;
    add(phong, 0, 0.64f);
    phong.light_map_intensity_ = 0;
    phong.ao_map_intensity_    = 0.8f;
    phong.flat_shaded_         = true;
    phong.normal_map_.reset();
    add(phong, 1.23f, 0.64f);

    MeshLambertMaterial lambert;
    lambert.color_ = {0.70f, 0.62f, 0.40f, 1};
    add(lambert, -1.23f, -0.64f);
    MeshStandardMaterial standard;
    standard.color_     = {0.30f, 0.59f, 0.44f, 1};
    standard.roughness_ = 0.42f;
    add(standard, 0, -0.64f);
    standard.color_     = {0.69f, 0.50f, 0.29f, 1};
    standard.metalness_ = 1;
    add(standard, 1.23f, -0.64f);
    const auto image = renderer.RenderToImage(SceneView{scene, camera}, {320, 240});

    // Reference pixels at the six sphere centers detect regressions without a browser.
    constexpr std::array kProbes{
        std::array{70, 73, 117, 141, 140},
        std::array{160, 73, 127, 166, 169},
        std::array{250, 73, 61, 73, 74},
        std::array{70, 167, 147, 115, 70},
        std::array{160, 167, 63, 106, 73},
        std::array{250, 167, 26, 14, 5},
    };
    for (const auto& [x, y, r, g, b] : kProbes) {
        const auto offset = static_cast<std::size_t>(y * image.size_.width_ + x) * 4;
        if (std::abs(image.pixels_.at(offset) - r) > 3 ||
            std::abs(image.pixels_.at(offset + 1) - g) > 3 ||
            std::abs(image.pixels_.at(offset + 2) - b) > 3) {
            throw std::runtime_error("Hemisphere lighting or Phong light-map response diverged");
        }
    }
    return image;
}

/**
 * @brief Check cube-projection normalization with an analytic uniform linear environment.
 */
void VerifyUniformProbeProjection() {
    using namespace XOS::Nerion;
    std::array<Image, 6> faces;
    faces.fill(Image{{1, 1}, {32, 96, 192, 255}});
    // Radiance comes from straight RGB. Cube alpha is only used in compositing.
    faces[1].pixels_[3] = 0;
    faces[3].pixels_[3] = 128;
    const auto probe = LightProbe::FromCubeTexture(
        *CubeTexture::FromFaces(faces, TextureColorSpace::LINEAR));
    const auto& values = probe->sh_.coefficients_;

    // The constant real spherical harmonic integrates to 4π times its basis normalization.
    constexpr float kGain = 0.282095f * 4 * std::numbers::pi_v<float> / 255;
    if (std::abs(values[0].x_ - 32 * kGain) > 1e-6f ||
        std::abs(values[0].y_ - 96 * kGain) > 1e-6f ||
        std::abs(values[0].z_ - 192 * kGain) > 1e-6f) {
        throw std::runtime_error("A uniform cube probe must preserve linear radiance");
    }
    for (std::size_t i = 1; i < values.size(); ++i) {
        const auto& term = values[i];
        if (std::abs(term.x_) > 1e-6f || std::abs(term.y_) > 1e-6f || std::abs(term.z_) > 1e-6f) {
            throw std::runtime_error("A uniform cube probe must have no directional components");
        }
    }
}

/**
 * @brief Render patterned cube irradiance and a second probe supplied as authored coefficients.
 * @param renderer Device under test.
 * @return Linear target pixels matching PopulateLightProbe() in three-scene.mjs.
 */
XOS::Nerion::Image RenderThreeLightProbe(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    VerifyUniformProbeProjection();
    Scene scene;
    scene.background_ = Color{0.035f, 0.055f, 0.08f, 1};
    PerspectiveCamera camera{43, 0.1f, 50};
    camera.position_.Set(0.38f, -0.22f, 4.2f);
    camera.LookAt(0, 0, 0);

    // Different face colors and source gradients exercise the loaded cube's signed axes.
    constexpr int kSize = 96;
    std::array<Image, 6> faces;
    for (int face = 0; face < 6; ++face) {
        auto& image = faces[face];
        image.size_ = {kSize, kSize};
        image.pixels_.reserve(kSize * kSize * 4);
        for (int y = 0; y < kSize; ++y) {
            for (int x = 0; x < kSize; ++x) {
                const std::array rgba{
                    std::uint8_t(20 + face * 30 + x * 54 / (kSize - 1)),
                    std::uint8_t(28 + (5 - face) * 23 + y * 88 / (kSize - 1)),
                    std::uint8_t(35 + (face % 3) * 63 + (x + y) * 34 / (kSize - 1)),
                    std::uint8_t{255}};
                image.pixels_.insert(image.pixels_.end(), rgba.begin(), rgba.end());
            }
        }
    }
    const auto generated = LightProbe::FromCubeTexture(*CubeTexture::FromFaces(faces), 0.77f);
    // Probe transforms do not change the world-space basis of authored or generated radiance.
    const auto rig = std::make_shared<Group>();
    rig->rotation_.Set(0.9f, -0.46f, 0.27f);
    rig->position_.Set(3, -1, 2);
    rig->Add(generated);
    scene.Add(rig);

    const SphericalHarmonics3 sh{.coefficients_ = {
        Vec3{0.33f, 0.40f, 0.25f}, Vec3{-0.12f, 0.17f, 0.04f}, Vec3{0.08f, -0.06f, 0.15f},
        Vec3{0.14f, -0.09f, 0.07f}, Vec3{0.11f, 0.09f, -0.05f}, Vec3{-0.08f, 0.06f, 0.09f},
        Vec3{0.09f, -0.03f, 0.16f}, Vec3{0.07f, -0.10f, 0.06f}, Vec3{-0.09f, 0.07f, 0.08f},
    }};
    scene.Add(std::make_shared<LightProbe>(sh, 0.63f));
    const auto ignored = std::make_shared<LightProbe>(sh, 20);
    ignored->layers_.Set(1);
    scene.Add(ignored);
    scene.Add(std::make_shared<LightProbe>(sh, 0));
    // Collect a degree-one light after both probes to verify the quadratic terms remain active.
    scene.Add(std::make_shared<HemisphereLight>(
        Color{0.21f, 0.25f, 0.40f, 1}, Color{0.54f, 0.12f, 0.08f, 1}, 0.45f));
    const auto sun = std::make_shared<DirectionalLight>(Color{1, 0.74f, 0.60f, 1}, 0.58f);
    sun->position_.Set(-2, 4, 3);
    scene.Add(sun);

    const auto geometry = Geometry::Sphere(0.46f, 32, 20);
    const auto add = [&](const MeshMaterial& material, float x, float y) {
        const auto mesh = std::make_shared<Mesh>(geometry, material);
        mesh->position_.Set(x, y, 0);
        scene.Add(mesh);
    };
    MeshLambertMaterial matte;
    matte.color_ = {0.66f, 0.49f, 0.30f, 1};
    add(matte, -1.23f, 0.64f);
    matte.ao_map_           = Texel({116, 241, 16, 255});
    matte.ao_map_intensity_ = 0.75f;
    matte.light_map_        = Texel({54, 49, 124, 255}, TextureColorSpace::SRGB);
    add(matte, 0, 0.64f);

    MeshPhongMaterial phong;
    phong.color_     = {0.38f, 0.58f, 0.71f, 1};
    phong.specular_  = {0.22f, 0.16f, 0.17f, 1};
    phong.shininess_ = 19;
    phong.emissive_  = {0.028f, 0.015f, 0.04f, 1};
    add(phong, 1.23f, 0.64f);

    MeshStandardMaterial standard;
    standard.color_     = {0.37f, 0.55f, 0.44f, 1};
    standard.roughness_ = 0.48f;
    add(standard, -1.23f, -0.64f);
    standard.color_     = {0.72f, 0.53f, 0.29f, 1};
    standard.metalness_ = 1;
    add(standard, 0, -0.64f);
    add(MeshBasicMaterial{{0.16f, 0.22f, 0.31f, 1}, {}}, 1.23f, -0.64f);
    const auto image = renderer.RenderToImage(SceneView{scene, camera}, {320, 240});

    // Each landmark is inside its sphere and uses the stock hardware reference's RGB.
    constexpr std::array kProbes{
        std::array{70, 73, 71, 35, 26},
        std::array{160, 73, 49, 24, 19},
        std::array{250, 73, 50, 50, 67},
        std::array{70, 167, 39, 42, 41},
        std::array{160, 167, 7, 4, 2},
        std::array{250, 167, 41, 56, 79},
    };
    for (const auto& [x, y, r, g, b] : kProbes) {
        const auto offset = static_cast<std::size_t>(y * image.size_.width_ + x) * 4;
        if (std::abs(image.pixels_.at(offset) - r) > 3 ||
            std::abs(image.pixels_.at(offset + 1) - g) > 3 ||
            std::abs(image.pixels_.at(offset + 2) - b) > 3) {
            throw std::runtime_error("Diffuse probe or unlit control diverged from Three.js");
        }
    }
    return image;
}

/**
 * @brief Compare fog on solid, lit, alpha-blended and point geometry at different eye depths.
 * @param renderer Device used for offscreen readback.
 * @param exponential Select the orthographic exponential fixture instead of the perspective one.
 * @return Linear reference frame without final tone mapping.
 */
XOS::Nerion::Image RenderThreeFog(XOS::Nerion::Isolated& renderer, bool exponential) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.background_ = Color{0.035f, 0.055f, 0.08f, 1};
    const Color haze{0.21f, 0.37f, 0.58f, 1};
    if (exponential) {
        scene.fog_ = FogExp2{haze, 0.225f};
    } else {
        scene.fog_ = Fog{haze, 1.4f, 7.4f};
    }
    PerspectiveCamera perspective{43, 0.1f, 50};
    OrthographicCamera parallel{-3.15f, 3.15f, 2.3625f, -2.3625f, 0.1f, 50};
    Camera& camera = exponential ? static_cast<Camera&>(parallel) : perspective;
    camera.position_.Set(0, 0, 6);
    camera.LookAt(0, 0, 0);

    // Match projected scale across depths without giving the orthographic camera a perspective divide.
    const auto place = [&](Object3D& node, float x, float y, float depth) {
        const float scale = exponential ? 1.0f : depth / 6;
        node.position_.Set(x * scale, y * scale, 6 - depth);
        node.scale_.Set(scale, 2 * scale, scale);
    };
    const auto panel = Panel(false);
    const auto add = [&](const MeshMaterial& material, float x, float y, float depth) {
        const auto mesh = std::make_shared<Mesh>(panel, material);
        place(*mesh, x, y, depth);
        scene.Add(mesh);
        return mesh;
    };
    const auto angled = add(MeshBasicMaterial{{0.82f, 0.19f, 0.08f, 1}}, -1.88f, 0.91f, 3);
    angled->rotation_.y_ = 0.54f;
    MeshLambertMaterial matte;
    matte.color_ = {0.52f, 0.67f, 0.19f, 1};
    matte.light_map_ = Texel({31, 53, 84, 255});
    add(matte, 0, 0.91f, 5.3f);
    // Blend fogged foreground and background independently before compositing their coverage.
    add(MeshBasicMaterial{{0.72f, 0.35f, 0.12f, 1}}, 1.88f, 0.91f, 6.5f);
    MeshPhongMaterial blended;
    blended.color_       = {0.68f, 0.24f, 0.47f, 1};
    blended.emissive_    = {0.18f, 0.025f, 0.12f, 1};
    blended.opacity_     = 0.58f;
    blended.transparent_ = true;
    const auto front = add(blended, 1.97f, 0.78f, 3.7f);
    front->rotation_.y_ = -0.26f;

    const auto geometry = std::make_shared<Geometry>(
        std::vector<PointVertex>{{{0, 0, 0}, {0.20f, 0.67f, 0.15f, 1}}});
    PointsMaterial sprites;
    sprites.vertex_colors_ = true;
    sprites.size_ = 27;
    sprites.size_attenuation_ = false;
    const auto point = std::make_shared<Points>(geometry, sprites);
    place(*point, -1.88f, -0.91f, 4.7f);
    scene.Add(point);

    MeshStandardMaterial pbr;
    pbr.color_     = {0.23f, 0.57f, 0.32f, 1};
    pbr.roughness_ = 0.45f;
    add(pbr, 0, -0.91f, 4.5f);
    MeshBasicMaterial ignored{{0.19f, 0.31f, 0.16f, 1}};
    ignored.fog_ = false;
    add(ignored, 1.88f, -0.91f, 7.3f);

    scene.Add(std::make_shared<AmbientLight>(Color{0.56f, 0.72f, 1, 1}, 0.43f));
    const auto sun = std::make_shared<DirectionalLight>(Color{1, 0.83f, 0.58f, 1}, 2);
    sun->position_.Set(-1, 2, 4);
    scene.Add(sun);
    return renderer.RenderToImage(SceneView{scene, camera}, {320, 240});
}

/**
 * @brief Confirm fog preserves alpha and clear pixels while editing a retained SceneView.
 * @param renderer Device initialized for the native graphics backend.
 */
void TestFogCoverage(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.background_ = Color{0, 0, 0, 0};
    scene.fog_ = Fog{{0.25f, 0.5f, 0.75f, 1}, 0.1f, 1};
    const OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 10};
    const std::array points{
        PointVertex{{-0.6f, 0, -3}, {1, 1, 1, 1}},
        PointVertex{{ 0.6f, 0, -3}, {1, 1, 1, 1}},
    };
    LineMaterial material;
    material.color_ = {0.8f, 0.2f, 0, 1};
    material.opacity_ = 0.5f;
    material.width_ = 8;
    const auto stroke = std::make_shared<Line2>(Line2::CreateGeometry(points), material);
    scene.Add(stroke);
    const SceneView view{scene, camera};
    const auto check = [](const Image& image, std::array<int, 4> expected) {
        constexpr std::size_t center = (16 * 32 + 16) * 4;
        for (std::size_t channel = 0; channel < expected.size(); ++channel) {
            if (std::abs(image.pixels_.at(center + channel) - expected[channel]) > 2 ||
                image.pixels_.at(channel) != 0) {
                throw std::runtime_error("Fog modified stroke alpha or the uncovered background");
            }
        }
    };
    check(renderer.RenderToImage(view, {32, 32}), {32, 64, 96, 128});
    stroke->material_.fog_ = false;
    check(renderer.RenderToImage(view, {32, 32}), {102, 26, 0, 128});
    // Re-enable the material but clear the Scene option to detect stale fog in the View's cache.
    stroke->material_.fog_ = true;
    scene.fog_ = std::monostate{};
    check(renderer.RenderToImage(view, {32, 32}), {102, 26, 0, 128});
}

/**
 * @brief Capture four point lights and four spotlights isolated in distinct scenes.
 * @param renderer Native graphics device used for readback.
 * @return Scene-referred pixels matching CapturePunctualDecay() in the Three.js runner.
 */
XOS::Nerion::Image RenderThreePunctualDecay(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    constexpr PixelSize kTile{96, 72};
    constexpr std::array kPointDecay{0.0f, 0.9f, 2.0f, 3.7f};
    constexpr std::array kSpotDecay{0.0f, 1.35f, 2.0f, 3.2f};
    constexpr std::array kRanges{0.0f, 2.1f, 0.0f, 2.35f};
    constexpr Color kLightColor{1.0f, 0.72f, 0.56f, 1};
    constexpr Color kSurfaceColor{0.51f, 0.61f, 0.71f, 1};
    Image sheet{{kTile.width_ * 4, kTile.height_ * 2}, {}};
    sheet.pixels_.resize(static_cast<std::size_t>(sheet.size_.width_) * sheet.size_.height_ * 4);
    OrthographicCamera camera{-2, 2, 1.5f, -1.5f, 0.1f, 20};
    camera.position_.z_ = 5;
    const auto panel = Panel(false);

    // Keep each source in its own scene so an unlimited range cannot affect an adjacent case.
    for (std::size_t row = 0; row < 2; ++row) {
        for (std::size_t column = 0; column < kRanges.size(); ++column) {
            Scene scene;
            scene.background_ = Color{0, 0, 0, 1};
            // Move each visible light to a distinct packed index, crossing the vec4 boundary.
            for (std::size_t index = 0; index < column * 2 + row; ++index) {
                const auto dark = std::make_shared<PointLight>(Color{0, 0, 0, 1}, 1, 0);
                dark->position_.z_ = 2;
                scene.Add(dark);
            }
            std::shared_ptr<Mesh> mesh;
            if (row == 0) {
                MeshLambertMaterial material;
                material.color_ = kSurfaceColor;
                mesh = std::make_shared<Mesh>(panel, material);
                const auto light = std::make_shared<PointLight>(
                    kLightColor, 1, kRanges[column], kPointDecay[column]);
                constexpr float kPower = 1.4f * (4 * std::numbers::pi_v<float>);
                light->SetPower(kPower);
                if (std::abs(light->Power() - kPower) > 1e-5f ||
                    std::abs(light->intensity_ - 1.4f) > 1e-6f) {
                    throw std::runtime_error("Point-light lumen conversion failed");
                }
                light->position_.Set(0.22f, -0.11f, 1.32f);
                scene.Add(light);
            } else {
                MeshPhongMaterial material;
                material.color_     = kSurfaceColor;
                material.shininess_ = 22;
                material.specular_  = {0.17f, 0.24f, 0.31f, 1};
                mesh = std::make_shared<Mesh>(panel, material);
                const auto light = std::make_shared<SpotLight>(
                    kLightColor, 1, kRanges[column], 0.69f, column == 0 ? 0.0f : 0.57f,
                    kSpotDecay[column]);
                constexpr float kPower = 1.35f * std::numbers::pi_v<float>;
                light->SetPower(kPower);
                if (std::abs(light->Power() - kPower) > 1e-5f ||
                    std::abs(light->intensity_ - 1.35f) > 1e-6f) {
                    throw std::runtime_error("Spotlight lumen conversion failed");
                }
                light->position_.Set(0.27f, -0.14f, 1.42f);
                light->target_.Set(-0.25f, 0.13f, 0);
                scene.Add(light);
            }
            // Cover the viewport so each pixel measures attenuation and cosine response.
            mesh->scale_.Set(4, 8, 1);
            scene.Add(mesh);
            const auto tile = renderer.RenderToImage(SceneView{scene, camera}, kTile);
            for (int y = 0; y < kTile.height_; ++y) {
                const auto target = ((row * kTile.height_ + y) * sheet.size_.width_ +
                                     column * kTile.width_) * 4;
                std::copy_n(tile.pixels_.data() + y * kTile.width_ * 4,
                            kTile.width_ * 4, sheet.pixels_.data() + target);
            }
        }
    }
    // Probe center colors from the stock renderer during native regression tests.
    constexpr std::array kCenterRgb{
        std::array{57, 49, 45}, std::array{31, 26, 24}, std::array{32, 28, 25},
        std::array{16, 13, 12}, std::array{104, 98, 93}, std::array{38, 36, 34},
        std::array{50, 47, 45}, std::array{24, 22, 21},
    };
    for (std::size_t i = 0; i < kCenterRgb.size(); ++i) {
        const auto x = (i % 4) * kTile.width_ + kTile.width_ / 2;
        const auto y = (i / 4) * kTile.height_ + kTile.height_ / 2;
        const auto offset = (y * sheet.size_.width_ + x) * 4;
        for (std::size_t channel = 0; channel < kCenterRgb[i].size(); ++channel) {
            if (std::abs(sheet.pixels_.at(offset + channel) - kCenterRgb[i][channel]) > 2) {
                throw std::runtime_error("Punctual light attenuation diverged from Three.js");
            }
        }
    }
    return sheet;
}

/**
 * @brief Compare shadows from the same cutout stored in either base alpha or alpha-map green.
 * @param renderer Renderer initialized for the backend under test.
 */
void TestLitAlphaShadows(XOS::Nerion::Isolated& renderer) {
    using namespace XOS::Nerion;
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 256;
    const PerspectiveCamera camera;
    const auto sun = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2.3f);
    sun->position_.Set(-2, 2, 4);
    sun->cast_shadow_   = true;
    sun->shadow_extent_ = 4;
    scene.Add(sun);

    const auto wall = std::make_shared<Mesh>(Geometry::Box(4, 4, 0.1f), MeshLambertMaterial{});
    wall->position_.z_   = -0.7f;
    wall->receive_shadow_ = true;
    scene.Add(wall);
    const auto caster = std::make_shared<Mesh>(Panel(false));
    caster->cast_shadow_ = true;
    scene.Add(caster);

    const auto base  = std::make_shared<const Texture>(
        Image{{2, 1}, {255, 255, 255, 255, 255, 255, 255, 0}});
    const auto alpha = std::make_shared<const Texture>(
        Image{{2, 1}, {255, 255, 255, 255, 255, 0, 255, 255}});
    const SceneView view{scene, camera};
    const auto render = [&] { return renderer.RenderToImage(view, {96, 96}).pixels_; };
    const auto verify = [&](auto material) {
        material.alpha_test_   = 0.5f;
        material.double_sided_ = true;
        material.map_          = base;
        caster->material_      = material;
        const auto cast        = render();
        caster->cast_shadow_   = false;
        if (render() == cast) {
            throw std::runtime_error("The lit cutout test did not render a visible shadow");
        }
        caster->cast_shadow_ = true;
        material.map_.reset();
        material.alpha_map_ = alpha;
        caster->material_   = material;
        if (render() != cast) {
            throw std::runtime_error("Alpha-map cutout or its shadow did not match base coverage");
        }
    };
    verify(MeshLambertMaterial{});
    verify(MeshPhongMaterial{});
    verify(MeshMatcapMaterial{});
    wall->material_ = MeshToonMaterial{};
    verify(MeshToonMaterial{});
}

/**
 * @brief Check direct light, opacity, cutout and unlit emitter behavior on the selected device.
 * @param renderer Renderer under test, already initialized for the selected GPU backend.
 */
void TestLitMaterials(XOS::Nerion::Isolated& renderer) {
    // A front-facing panel has zero diffuse lighting until the directional light enters the scene.
    XOS::Nerion::Scene             scene;
    XOS::Nerion::PerspectiveCamera camera;
    camera.position_.Set(0, 0, 3);
    camera.LookAt(0, 0, 0);
    renderer.SetClearColor({0, 0, 0, 0});
    XOS::Nerion::MeshStandardMaterial material;
    material.color_ = {0.5f, 0.1f, 0.05f, 0.25f};
    const auto mesh = std::make_shared<XOS::Nerion::Mesh>(Panel(false), material);
    scene.Add(mesh);
    const XOS::Nerion::SceneView view{scene, camera};
    // Top-down RGBA8 offset at the center of every test image.
    constexpr unsigned offset = (16 * 32 + 16) * 4;
    const auto         dark   = renderer.RenderToImage(view, {32, 32});
    if (dark.pixels_[offset] != 0 || dark.pixels_[offset + 3] != 255) {
        throw std::runtime_error("A lit opaque surface in the dark should draw solid black");
    }
    const auto light = std::make_shared<XOS::Nerion::DirectionalLight>();
    light->position_.Set(0, 0, 1);
    scene.Add(light);
    const auto illuminated = renderer.RenderToImage(view, {32, 32});
    if (illuminated.pixels_[offset] < 30 || illuminated.pixels_[offset + 3] != 255) {
        throw std::runtime_error(
            "Directional light did not illuminate a front-facing standard material");
    }
    mesh->material_.Standard()->alpha_test_ = 0.5f;
    const auto masked                       = renderer.RenderToImage(view, {32, 32});
    if (masked.pixels_[offset + 3] != 0) {
        throw std::runtime_error("Lit alpha cutout wrote color to the target");
    }

    // Swap materials on the same mesh and check both one-sided culling and back-face lighting.
    XOS::Nerion::MeshPhongMaterial phong;
    phong.color_       = {0.5f, 0.1f, 0.05f, 1};
    mesh->material_    = phong;
    mesh->rotation_.y_ = std::numbers::pi_v<float>;
    const auto culled  = renderer.RenderToImage(view, {32, 32});
    if (culled.pixels_[offset + 3] != 0) {
        throw std::runtime_error("A single-sided Phong surface rendered its back face");
    }
    mesh->material_.Phong()->double_sided_ = true;
    const auto back                        = renderer.RenderToImage(view, {32, 32});
    if (back.pixels_[offset] < 30 || back.pixels_[offset + 3] != 255) {
        throw std::runtime_error("A double-sided Phong surface did not light its back face");
    }
    TestLitTransparency(renderer);
    TestLitViewIsolation(renderer);
    TestLitMaterialBinding(renderer);
}
