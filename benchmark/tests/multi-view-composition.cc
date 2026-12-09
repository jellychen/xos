/**
 * @file multi-view-composition.cc
 * @brief Verify scratch reuse and isolation across interleaved 3D and Skia layers.
 */

#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/primitives.h"
#include "../../components/nerion/scene/scene.h"

#if defined(NXR_HAS_SKIA)
#include <include/core/SkCanvas.h>
#include <include/core/SkPaint.h>
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <numeric>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace XOS::Nerion;

/**
 * @brief The number of tiles along each axis and the logical size of each square tile.
 */
constexpr int kColumns  = 8;
constexpr int kTileSize = 16;

/**
 * @brief Fixed grid dimension and total number of independent 3D/2D pairs.
 */
constexpr int kExtent    = kColumns * kTileSize;
constexpr int kTileCount = kColumns * kColumns;

/**
 * @brief Expected color and ordering of a 3D and Skia pair in one isolated tile.
 */
struct Tile {
    /**
     * @brief Whether the tile still exists in the tree.
     */
    bool present_{};

    /**
     * @brief True if Skia paints above the opaque 3D layer.
     */
    bool skia_on_top_{};

    /**
     * @brief Chooses opposite colors in adjacent tiles to expose resource aliasing.
     */
    bool alternate_{};
};

/**
 * @brief Assert a frame or image invariant.
 * @param condition Expected result.
 * @param message Diagnostic reported on failure.
 */
void Expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Insert tile-sized nested groups with an independent scene and Skia painter in each.
 * @param root Parent that owns the new tile groups.
 * @param seed Reproducible source of paint order and colors.
 * @return Expected contents indexed by grid position.
 */
std::array<Tile, kTileCount> Populate(ViewGroup& root, unsigned seed) {
    auto camera                          = std::make_shared<PerspectiveCamera>();
    camera->position_.z_                 = 4;
    const auto                  geometry = Geometry::Box(6, 6, 1);
    std::mt19937                random(seed);
    std::array<int, kTileCount> order;
    std::iota(order.begin(), order.end(), 0);
    std::shuffle(order.begin(), order.end(), random);

    std::array<Tile, kTileCount> expected{};
    // Vary insertion order independently of where a tile appears in the framebuffer.
    for (const auto index : order) {
        const Tile tile{true, bool(random() & 1), bool(random() & 1)};
        expected[index] = tile;
        auto& group     = root.Add(ViewGroup{});
        group.SetBounds(
            {float(index % kColumns * kTileSize),
             float(index / kColumns * kTileSize),
             float(kTileSize),
             float(kTileSize)});
        auto&             nested = group.Add(ViewGroup{});
        auto              scene  = std::make_shared<Scene>();
        MeshBasicMaterial material;
        material.color_ = tile.alternate_ ? Color{0, 1, 0, 1} : Color{1, 0, 0, 1};
        scene->CreateChild<Mesh>(geometry, material);

        const auto addSkia = [&] {
            auto& view = nested.Add(SkiaView{[alternate = tile.alternate_](SkCanvas& canvas) {
#if defined(NXR_HAS_SKIA)
                SkPaint paint;
                paint.setColor(alternate ? SK_ColorBLUE : SK_ColorYELLOW);
                canvas.drawRect(SkRect::MakeWH(8, 8), paint);
#else
                // CPU planning can record Skia callbacks without linking a Skia device.
                static_cast<void>(alternate);
                static_cast<void>(canvas);
#endif
            }});
            view.SetBounds({0, 0, 8, 8});
        };
        // Exercise both paint orders, including a Skia target later occluded by 3D content.
        if (tile.skia_on_top_) {
            nested.Add(SceneView{scene, camera});
            addSkia();
        } else {
            addSkia();
            nested.Add(SceneView{scene, camera});
        }
    }
    return expected;
}

/**
 * @brief Drop alternate tiles so old image ownership can expire without disturbing the survivors.
 * @param root Tree to mutate between two submissions.
 * @param expected Tile state to update alongside the tree.
 */
void RemoveHalf(ViewGroup& root, std::array<Tile, kTileCount>& expected) {
    // Work backward because removing a child invalidates the group's borrowed child span.
    for (std::size_t i = root.Children().size(); i > 0; --i) {
        if (i % 2 != 0) {
            continue;
        }
        const auto& child  = *root.Children()[i - 1];
        const auto  bounds = *child.Bounds();
        const auto  index  = int(bounds.y_) / kTileSize * kColumns + int(bounds.x_) / kTileSize;
        expected[index].present_ = false;
        Expect(root.Remove(child), "The compositor fixture could not remove an owned tile");
    }
}

/**
 * @brief Check that sibling groups share scratch while nested groups have distinct attachments.
 */
void VerifyPlan() {
    Detail::Compositor compositor;
    ViewGroup          root;
    auto               expected = Populate(root, 88721);
    const auto&        frame    = compositor.Build(root, {kExtent, kExtent}, 1, {});
    Expect(frame.skia_.size() == kTileCount, "The frame dropped Skia paint operations");
    Expect(frame.draws_.size() == kTileCount, "The frame dropped 3D draw operations");
    Expect(frame.post_process_scratch_.size() == 2, "Sibling groups did not reuse scratch");
    Expect(frame.targets_.size() == 1 + 2 + 2 * kTileCount, "Unexpected frame attachment count");
    for (const auto& operation : frame.passes_) {
        // Nested group targets and child render targets may never alias their parent output.
        if (const auto* pass = std::get_if<Detail::CompositePass>(&operation)) {
            Expect(pass->source_ != pass->target_, "A composition pass reads its own destination");
        }
    }
    compositor.Finish(true);

    // Hold only a weak token so the test can tell when removed drawable targets are retired.
    std::vector<std::weak_ptr<const std::byte>> images;
    for (const auto& target : frame.targets_) {
        if (target.image_) {
            images.emplace_back(target.image_);
        }
    }
    RemoveHalf(root, expected);
    const auto& next = compositor.Build(root, {kExtent, kExtent}, 1, {}, {}, false);
    Expect(next.skia_.empty() && next.draws_.empty(), "Compose repainted a retained layer");
    Expect(next.post_process_scratch_.size() == 2, "Composition changed the scratch budget");
    Expect(next.targets_.size() == 1 + 2 + kTileCount, "Composition referenced removed layers");
    const auto live =
        std::ranges::count_if(images, [](const auto& image) { return !image.expired(); });
    Expect(live == kTileCount, "Removed layers retained target identities after the next plan");
    compositor.Finish(true);
}

/**
 * @brief Check the completed frame at the center of each scene and in its Skia patch.
 * @param image Readback in top-down premultiplied RGBA8.
 * @param expected Expected contribution at each tile's test points.
 * @param scale Physical pixels per logical pixel.
 */
void VerifyPixels(const Image& image, const std::array<Tile, kTileCount>& expected, int scale) {
    Expect(
        image.size_ == PixelSize{kExtent * scale, kExtent * scale}, "Incorrect framebuffer size");
    // The probe coordinates are interior pixels so edge coverage cannot mask a layer-order issue.
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto x     = int(i % kColumns) * kTileSize;
        const auto y     = int(i / kColumns) * kTileSize;
        const auto tile  = expected[i];
        using Rgba       = std::array<std::uint8_t, 4>;
        const Rgba scene = tile.alternate_ ? Rgba{0, 255, 0, 255} : Rgba{255, 0, 0, 255};
        const Rgba skia  = tile.alternate_ ? Rgba{0, 0, 255, 255} : Rgba{255, 255, 0, 255};
        const auto check = [&](int offset, const Rgba& color) {
            const auto first =
                (std::size_t((y + offset) * scale) * image.size_.width_ + (x + offset) * scale) * 4;
            const auto pixels = std::span{image.pixels_}.subspan(first, color.size());
            if (!std::ranges::equal(pixels, color)) {
                throw std::runtime_error(
                    "Unexpected composited pixel at tile " + std::to_string(i));
            }
        };
        check(11, tile.present_ ? scene : Rgba{});
        check(3, tile.present_ ? (tile.skia_on_top_ ? skia : scene) : Rgba{});
    }
}

/**
 * @brief Prove that moving a painted child changes paint order without rerunning its painter.
 * @param renderer Backend whose retained images are under test.
 */
void VerifyDomComposition(Isolated& renderer) {
    constexpr PixelSize kSize{32, 32};
    const auto          read = [](const Image& image) {
        const auto pixel = image.pixels_.begin() + 4 * (16 * kSize.width_ + 16);
        return std::array{pixel[0], pixel[1], pixel[2], pixel[3]};
    };
    constexpr std::array<std::uint8_t, 4> kRed{255, 0, 0, 255};
    constexpr std::array<std::uint8_t, 4> kGreen{0, 255, 0, 255};
    constexpr std::array<std::uint8_t, 4> kBlack{0, 0, 0, 255};
    ViewGroup                             root;
    const auto                            background = std::make_shared<ViewGroup>();
    const auto                            overlay    = std::make_shared<ViewGroup>();
    root.AppendChild(background);
    root.AppendChild(overlay);
    const auto canvas = [](Color color) {
        auto commands = std::make_shared<Canvas2D>();
        commands->FillRect({0, 0, 32, 32}, color);
        return std::make_shared<CanvasView>(commands);
    };
    const auto red   = canvas({1, 0, 0, 1});
    const auto green = canvas({0, 1, 0, 1});
    background->AppendChild(red);
    overlay->AppendChild(green);
    Expect(read(renderer.RenderToImage(root, kSize)) == kGreen, "View DOM initial order");
    overlay->AppendChild(red);
    Expect(read(renderer.ComposeToImage(root, kSize)) == kRed, "Reparented View lost its backing");
    overlay->InsertBefore(red, green.get());
    Expect(read(renderer.ComposeToImage(root, kSize)) == kGreen, "Reordered View composited wrong");
    const auto detached = overlay->RemoveChild(*green);
    Expect(
        read(renderer.ComposeToImage(root, kSize)) == kRed && !detached->ParentNode(),
        "Detached View continued contributing to its former layer tree");
    overlay->AppendChild(detached);
    Expect(
        read(renderer.ComposeToImage(root, kSize)) == kGreen,
        "Reattached View was repainted or lost");

    Scene scene;
    scene.background_ = {0, 0, 0, 1};
    PerspectiveCamera camera;
    camera.position_.z_ = 4;
    const auto geometry = std::make_shared<PlaneGeometry>(2, 2);
    const auto material = std::make_shared<MeshMaterial>(Color{1, 0, 0, 1});
    material->MarkNeedsUpdate();
    scene.AppendChild(std::make_shared<Mesh>(geometry, material));
    const auto render = [&] { return read(renderer.RenderToImage(scene, camera, kSize)); };
    Expect(render() == kRed, "Published material initial color");
    material->color_ = {0, 1, 0, 1};
    Expect(render() == kRed, "Uncommitted material changed native color");
    material->MarkNeedsUpdate();
    Expect(render() == kGreen, "Material MarkNeedsUpdate did not refresh native color");
    for (auto& vertex : geometry->EditVertices()) {
        vertex.position_.x_ += 5;
    }
    Expect(render() == kGreen, "Uncommitted vertices changed native position");
    geometry->MarkNeedsUpdate();
    Expect(render() == kBlack, "Geometry MarkNeedsUpdate did not refresh native vertices");
}

/**
 * @brief Verify legal GPU contents through painting, composing, removal, and recreation.
 * @param options Native backend and optional path to the ANGLE runtime.
 * @param domOnly Skip separate Skia coverage when running the DOM or material checks.
 */
void VerifyDevice(const IsolatedOptions& options, bool domOnly) {
    Isolated renderer(options);
    VerifyDomComposition(renderer);
    std::cout << "View DOM retention and data publication passed on " << renderer.GetDriverName()
              << '\n';
    if (domOnly) {
        return;
    }
    if (!renderer.SupportsSkia()) {
        throw std::runtime_error(
            "Skia cannot use the active GPU driver: " + std::string(renderer.GetDriverName()));
    }
    renderer.SetTransparentBackground(true);
    constexpr PixelSize size{kExtent, kExtent};
    renderer.Resize(size);
    auto expected = Populate(renderer.Root(), 88721);
    VerifyPixels(renderer.RenderToImage(size), expected, 1);
    VerifyPixels(renderer.ComposeToImage(size), expected, 1);

    // Drop some layers immediately after an update. The backend must retire any submitted work
    // safely while keeping the surviving images available to compose without repainting.
    renderer.UpdateViews();
    RemoveHalf(renderer.Root(), expected);
    VerifyPixels(renderer.ComposeToImage(size), expected, 1);

    // Recreate the entire tree several times to exercise retiring in-flight targets while reusing
    // the same layout regions at two pixel densities.
    for (unsigned wave = 0; wave < 8; ++wave) {
        const int       scale = wave % 2 == 0 ? 2 : 1;
        const PixelSize extent{kExtent * scale, kExtent * scale};
        renderer.Root().Clear();
        renderer.Resize(extent, float(scale));
        expected = Populate(renderer.Root(), 31029 + wave);
        renderer.UpdateViews();
        VerifyPixels(renderer.ComposeToImage(extent, float(scale)), expected, scale);
    }
    renderer.Root().Clear();
    VerifyPixels(renderer.ComposeToImage(size), {}, 1);
    std::cout << "GPU compositing passed on " << renderer.GetDriverName() << '\n';
}

}  // namespace

/**
 * @brief Run CPU planning checks and optionally GPU pixel verification for an explicit backend.
 * @param argc Argument count from the test launcher.
 * @param argv Optional backend name followed by optional ANGLE library directory.
 * @return Zero when the requested checks pass, or one on failure.
 */
int main(int argc, char** argv) {
    try {
        VerifyPlan();
        std::cout << "64 scene and Skia pairs share two nested group targets\n";
        if (argc > 1) {
            // The optional GPU path uses the normal Isolated entry points on this thread.
            const std::string_view name = argv[1];
            IsolatedOptions        options;
            if (name == "metal") {
                options.backend_ = Backend::METAL;
            } else if (name == "gles") {
                options.backend_ = Backend::GLES;
            } else if (name == "vulkan") {
                options.backend_ = Backend::VULKAN;
            } else {
                throw std::invalid_argument("Expected metal, gles or vulkan");
            }
            bool domOnly = false;
            for (int i = 2; i < argc; ++i) {
                if (std::string_view{argv[i]} == "--dom-only") {
                    domOnly = true;
                } else {
                    options.angle_library_directory_ = argv[i];
                }
            }
            VerifyDevice(options, domOnly);
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
