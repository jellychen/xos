/**
 * @file multi-view-composition.cc
 * @brief Verify scratch reuse and isolation across interleaved 3D and Skia layers.
 */

#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/adapter/readback-profile.h"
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
#include <cstdlib>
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
std::array<Tile, kTileCount> Populate(ViewGroup& root, unsigned seed, bool cache = false) {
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
            view.SetCacheEnabled(cache);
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

// Static HUDs retain their local pixels per renderer while adjacent layers remain animated.
void VerifySkiaCache() {
    Detail::Compositor first, second;
    ViewGroup root;
    auto& hud = root.Add(SkiaView{[](SkCanvas&) {}});
    hud.SetBounds({0, 0, 16, 12});
    hud.SetCacheEnabled(true);
    root.Add(SkiaView{[](SkCanvas&) {}});
    const auto check = [&](Detail::Compositor& compositor, unsigned paints, float ratio = 1,
                           bool accepted = true) {
        const auto& frame = compositor.Build(root, {96, 64}, ratio, {});
        Expect(frame.skia_.size() == paints, "Unexpected number of Skia layer paints");
        Expect(frame.passes_.size() >= 2, "A retained layer vanished from the composite");
        compositor.Finish(accepted, !accepted);
    };
    check(first, 2);
    check(second, 2);
    check(first, 1);
    hud.SetBounds({3, 4, 16, 12});
    hud.SetFilters({ViewFilter::Opacity(0.5f)});
    check(first, 1);
    hud.Invalidate();
    check(first, 2, 1, false);
    check(first, 2);
    check(second, 2);
    check(second, 1);
    hud.SetBounds({3.25f, 4, 16, 12});
    check(first, 2);
    check(first, 2, 2);
    check(first, 1, 2);
    hud.SetBounds({3.25f, 4, 18, 12});
    check(first, 2, 2);
    hud.SetCacheEnabled(false);
    check(first, 2, 2);
    check(first, 2, 2);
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
 * @brief Expand the initial colors of a Canvas-only frame into separate clear commands.
 * @param fused Frame with clear-on-first-blend operations to use as the control.
 * @param clearCount Receives the count of added explicit clears.
 * @return Equivalent frame that loads its destination for every composite.
 */
Detail::Frame ExpandCompositeClears(const Detail::Frame& fused, unsigned& clearCount) {
    Expect(fused.draws_.empty() && fused.skia_.empty(), "Expected a Canvas-only control frame");
    Detail::Frame expanded{
        .targets_       = fused.targets_,
        .output_target_ = fused.output_target_,
        .canvas_        = fused.canvas_,
        .hdr_           = fused.hdr_};
    clearCount = 0;
    for (const auto& operation : fused.passes_) {
        const auto* composite = std::get_if<Detail::CompositePass>(&operation);
        if (composite && composite->clear_) {
            expanded.passes_.emplace_back(
                Detail::ClearPass{composite->target_, *composite->clear_});
            auto blend = *composite;
            blend.clear_.reset();
            expanded.passes_.emplace_back(blend);
            ++clearCount;
        } else {
            expanded.passes_.push_back(operation);
        }
    }
    return expanded;
}

/**
 * @brief Compare attachment clears with the equivalent separate commands at clipped View edges.
 * @param options Native device and driver configuration for the readbacks.
 */
void VerifyInitialClear(const IsolatedOptions& options) {
    constexpr PixelSize kSize{41, 31};
    constexpr Color kBackdrop{0.2f, 0.4f, 0.8f, 0.5f};
    auto device = Detail::MakeDevice(options);
    Detail::Compositor compositor{device->MaxSampledTextureExtent()};

    ViewGroup root;
    auto& nested = root.Add(ViewGroup{});
    nested.SetBounds({10, 6, 22, 19});
    const auto addLayer = [&](Rect region, Color color) {
        auto canvas = std::make_shared<Canvas2D>();
        canvas->FillRect({0, 0, region.width_, region.height_}, color);
        nested.Add(CanvasView{canvas}).SetBounds(region);
    };
    // The first child straddles the group's clip. The second must preserve the first and
    // blend over it, while uncovered parent pixels keep the premultiplied backdrop.
    addLayer({-4, 2, 15, 12}, {1, 0, 0, 0.5f});
    addLayer({3, 5, 14, 12}, {0, 1, 0, 0.5f});

    for (const auto output : {OutputTransform{}, OutputTransform{.linear_hdr_ = true}}) {
        const auto& fused = compositor.Build(root, kSize, 1, kBackdrop, output);
        unsigned clearCount = 0;
        const auto expanded = ExpandCompositeClears(fused, clearCount);
        Expect(clearCount == 2, "Each composite destination must clear on its first blend only");
        const auto expected = device->Readback(expanded);
        const auto actual   = device->Readback(fused);
        Expect(expected.pixels_ == actual.pixels_, "Load clear changed the clipped blend");
        if (!output.linear_hdr_) {
            constexpr std::array kExpectedBackdrop{26, 51, 102, 128};
            for (std::size_t i = 0; i < kExpectedBackdrop.size(); ++i) {
                Expect(std::abs(int(actual.pixels_[i]) - kExpectedBackdrop[i]) <= 1,
                       "A clipped first blend left pixels outside the scissor uncleared");
            }
        }
        compositor.Finish(true);
    }

    root.Clear();
    const auto& empty = compositor.Build(root, kSize, 1, kBackdrop);
    Expect(empty.passes_.size() == 1 &&
               std::holds_alternative<Detail::ClearPass>(empty.passes_.front()),
           "An empty root must still publish a cleared image");
    compositor.Finish(false);
}

/**
 * @brief Time alternate submissions of a clipped dashboard with and without load clears.
 * @param options Native GPU backend and driver selection.
 */
void BenchmarkInitialClear(const IsolatedOptions& options) {
    constexpr PixelSize kSize{1280, 720};
    constexpr int kRows = 6, kColumns = 8;
    constexpr unsigned kWarmup = 12, kSamples = 100;
    auto device = Detail::MakeDevice(options);
    Detail::Compositor compositor{device->MaxSampledTextureExtent()};
    ViewGroup root;
    auto content = std::make_shared<Canvas2D>();
    content->FillRect({0, 0, 147, 104}, {0.9f, 0.25f, 0.05f, 0.55f});
    content->FillRect({13, 12, 135, 88}, {0.1f, 0.65f, 0.9f, 0.75f});
    for (int row = 0; row < kRows; ++row) {
        for (int column = 0; column < kColumns; ++column) {
            // Same-size groups reuse attachment slots, and each starts with a clipped child.
            auto& tile = root.Add(ViewGroup{});
            tile.SetBounds({float(5 + 160 * column), float(3 + 120 * row), 149, 111});
            tile.Add(CanvasView{content}).SetBounds({-5, 0, 147, 104});
            tile.Add(CanvasView{content}).SetBounds({19, 16, 147, 104});
        }
    }

    const auto& fused = compositor.Build(root, kSize, 1, {0.06f, 0.09f, 0.12f, 1});
    unsigned clearCount = 0;
    const auto expanded = ExpandCompositeClears(fused, clearCount);
    Expect(clearCount == 1 + kRows * kColumns, "The paired plans differ in clear count");
    Expect(device->Readback(expanded).pixels_ == device->Readback(fused).pixels_,
           "The dashboard pair did not produce the same frame");

    using Detail::ReadbackProfile;
    std::array<std::array<double, kSamples>, 2> times{};
    for (unsigned index = 0; index < kWarmup + kSamples; ++index) {
        // Alternate order within each pair. Readback and frame construction are outside timing.
        const bool firstFused = index % 2 != 0;
        for (bool fuse : {firstFused, !firstFused}) {
            const auto start = ReadbackProfile::Clock::now();
            device->RenderOffscreenAndWait(fuse ? fused : expanded);
            if (index >= kWarmup) {
                times[fuse][index - kWarmup] = ReadbackProfile::Elapsed(start);
            }
        }
    }
    compositor.Finish(true);
    std::cout << "Dashboard " << device->GetDriverName() << ", " << clearCount << " clears\n";
    for (bool fuse : {false, true}) {
        std::ranges::sort(times[fuse]);
        std::cout << (fuse ? "load clears" : "separate clears") << " p50 " << times[fuse][49]
                  << " ms, p95 " << times[fuse][94] << " ms (100 frames)\n";
    }
}

/**
 * @brief Verify legal GPU contents through painting, composing, removal, and recreation.
 * @param options Native backend and optional path to the ANGLE runtime.
 * @param domOnly Skip separate Skia coverage when running the DOM or material checks.
 */
void VerifyDevice(const IsolatedOptions& options, bool domOnly) {
    VerifyInitialClear(options);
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
        VerifySkiaCache();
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
            } else if (name == "d3d12") {
                options.backend_ = Backend::D3D12;
            } else {
                throw std::invalid_argument("Expected metal, gles, vulkan or d3d12");
            }
            bool domOnly = false;
            bool clearBenchmark = false;
            bool skiaBenchmark = false;
            for (int i = 2; i < argc; ++i) {
                if (std::string_view{argv[i]} == "--dom-only") {
                    domOnly = true;
                } else if (std::string_view{argv[i]} == "--clear-bench") {
                    clearBenchmark = true;
                } else if (std::string_view{argv[i]} == "--skia-bench") {
                    skiaBenchmark = true;
                } else {
                    options.angle_library_directory_ = argv[i];
                }
            }
            if (skiaBenchmark) {
                using Detail::ReadbackProfile;
                Isolated renderer(options);
                Expect(renderer.SupportsSkia(), "Skia is unavailable");
                renderer.SetTransparentBackground(true);
                constexpr PixelSize size{kExtent, kExtent};
                for (bool cache : {false, true}) {
                    ViewGroup root;
                    const auto expected = Populate(root, 88721, cache);
                    std::array<double, 100> times{};
                    for (int i = -10; i < 100; ++i) {
                        const auto start = ReadbackProfile::Clock::now();
                        const auto image = renderer.RenderToImage(root, size);
                        if (i >= 0) times[i] = ReadbackProfile::Elapsed(start);
                        VerifyPixels(image, expected, 1);
                    }
                    std::ranges::sort(times);
                    std::cout << (cache ? "Cached" : "Repaint") << " with readback p50 "
                              << times[49] << " ms p95 " << times[94] << " ms\n";
                }
            } else if (clearBenchmark) {
                VerifyInitialClear(options);
                BenchmarkInitialClear(options);
            } else {
                VerifyDevice(options, domOnly);
            }
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
