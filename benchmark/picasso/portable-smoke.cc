/**
 * @file portable-smoke.cc
 * @brief Exercise public surface adapters and the enabled file and resource interfaces.
 */

#include "components/picasso/picasso.h"
#include "test-font.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

#if defined(XOS_PICASSO_HAS_FILE_IO)
#include <filesystem>
#include <fstream>
#include <random>
#endif

namespace XOS::Picasso::Benchmark {
namespace {

/**
 * @brief Report failed smoke assertions in both debug and optimized builds.
 * @param valid Required output condition.
 * @param diagnostic Human-readable failure description.
 * @throws std::runtime_error On an unexpected result.
 */
void Require(bool valid, const char* diagnostic) {
    if (!valid) {
        throw std::runtime_error(diagnostic);
    }
}

#if defined(XOS_PICASSO_HAS_FILE_IO)
/**
 * @brief Verify PNG and font resources in an exclusively created test directory.
 * @param directory Empty temporary directory owned by the test.
 * @throws std::runtime_error If an encoded resource cannot be read back.
 */
void CheckFiles(const std::filesystem::path& directory) {
    /*
     * Opaque primary colors avoid any lossy straight-alpha round trip.
     * Compare both encoder entry points before exercising optional decoding.
     */
    const auto raster  = directory / "raster.png";
    const auto drawing = directory / "drawing.png";
    Image      image(3, 2);
    Canvas     canvas(image);
    canvas.Clear(0xffff0000);
    image.Row(1)[2] = 0xff0000ff;
    image.SavePng(raster);
    canvas.SavePng(drawing);
    const auto bytes = image.EncodePng();
    Require(
        std::filesystem::file_size(raster) == bytes.size() &&
            std::filesystem::file_size(drawing) == bytes.size() && bytes.size() > 32,
        "PNG file size");
#if defined(XOS_PICASSO_HAS_IMAGE_LOAD)
    const auto decoded = Image::Load(raster);
    const auto frozen  = ImageSnapshot::Load(drawing);
    Require(
        std::ranges::equal(image.Pixels(), decoded->Pixels()) &&
            std::ranges::equal(image.Pixels(), frozen.Raster().Pixels()),
        "PNG file round trip");
#endif
#if defined(XOS_PICASSO_HAS_FONTS)
    /*
     * Load a deterministic face independent of installed system fonts.
     */
    const auto    path = directory / "fixture.ttf";
    const auto    face = MakeTestFont();
    std::ofstream stream;
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream.open(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(face.data()), face.size());
    stream.close();
    const auto loaded = TrueTypeFont::FromFile(path);
    Require(loaded.GlyphIndex(U'A') == 1, "TrueType file mapping");
#endif
}
#endif

/**
 * @brief Compare all external pixel layouts on opaque endpoints with padded row guards.
 * @throws std::runtime_error If channel order, alpha, stride or presentation changes.
 */
void CheckPixelLayouts() {
    /*
     * For RGB565 use only exact endpoint colors. Alpha-only layouts discard RGB.
     */
    constexpr std::array<std::size_t, 8> kBytes{4, 4, 4, 4, 4, 3, 2, 1};
    static_assert(kBytes.size() == static_cast<unsigned>(PixelFormat::A8) + 1);
    for (unsigned index = 0; index < kBytes.size(); ++index) {
        const auto                   format = static_cast<PixelFormat>(index);
        const auto                   stride = 3 * kBytes[index] + 4;
        std::array<std::uint8_t, 32> bytes;
        bytes.fill(0xa5);
        PixelBuffer buffer{bytes, 3, 2, stride, format};
        /*
         * Publish via the converted surface, then through the borrowed display.
         * A mask stores only the alpha byte from each colored pixel.
         */
        auto converted = Platform::CreateCanvas(buffer);
        converted.Clear(0xff00ff00);
        converted.Flush();
        const auto imported = ImageSnapshot::FromPixels(buffer);
        Require(
            imported.Raster().Row(1)[1] == (format == PixelFormat::A8 ? 0xff000000 : 0xff00ff00),
            "Converted memory format");
        FramebufferSurface display(buffer);
        Require(
            !display.WindowSurface::OutputFormat() && !display.WindowSurface::OutputRowBytes() &&
                display.WindowSurface::DisplaySubpixelOrder() == SubpixelOrder::UNKNOWN,
            "Default display metadata");
        auto surface = Platform::CreateCanvas(display);
        surface.Clear(0xff0000ff);
        surface.Flush();
        const auto image = Image::FromPixels(buffer);
        Require(
            image->Row(0)[0] == (format == PixelFormat::A8 ? 0xff000000 : 0xff0000ff),
            "Display format");
        for (std::size_t offset = 3 * kBytes[index]; offset < stride; ++offset) {
            Require(
                bytes[offset] == 0xa5 && bytes[stride + offset] == 0xa5, "External row overrun");
        }
    }
}

}

/**
 * @brief Check borrowed resources, region helpers, moved state and file adapters.
 * @throws std::runtime_error On resource or presentation failure.
 */
void TestPortableSmoke() {
    /*
     * Restore the normal firmware error policy in this standalone test process.
     * Hosted builds continue to use exceptions.
     */
    SetFatalErrorHandler(nullptr);
    Require(
        !Platform::TargetName().empty() && Platform::Supports(WindowSystem::HOST),
        "Portable platform discovery");
    CheckPixelLayouts();
    Image first(16, 16), second(16, 16);
    auto  target = Platform::CreateCanvas(first);
    target       = Platform::CreateCanvas(second);
    target.Clear(0xff00ff00);
    Require(first.Row(0)[0] == 0 && second.Row(0)[0] == 0xff00ff00, "Moved destination binding");
    for (auto order :
         {SubpixelOrder::UNKNOWN,
          SubpixelOrder::NONE,
          SubpixelOrder::HORIZONTAL_RGB,
          SubpixelOrder::HORIZONTAL_BGR,
          SubpixelOrder::VERTICAL_RGB,
          SubpixelOrder::VERTICAL_BGR}) {
        target.SetSubpixelOrder(order);
        Require(target.GetInfo().subpixel_order_ == order, "Subpixel metadata");
    }
    /*
     * Adjacent and overlapping regions must agree with the set identities.
     */
    const Region a({0, 0, 9, 9}), b({4, 5, 13, 14});
    Require(
        a.Union(b).Subtract(a.Intersect(b)) == a.Xor(b) && !a.Xor(b).Contains(5, 6) &&
            a.Union(b).Contains(5, 6),
        "Region symmetric difference");
#if defined(XOS_PICASSO_HAS_SVG)
    auto document = SvgDocument::Parse(R"svg(<svg width="16" height="16"/>)svg");
    document      = SvgDocument::Parse(R"svg(<svg width="16" height="16">
        <rect width="12" height="12" fill="#ff0000"/></svg>)svg");
    SvgDocument moved(std::move(document));
    moved.Draw(target);
    Require(
        second.Row(5)[5] == 0xffff0000 && second.Row(15)[15] == 0xff00ff00, "Moved SVG document");
#endif
#if defined(XOS_PICASSO_HAS_FILE_IO)
    /*
     * Create a fresh directory atomically. Never overwrite or clean up a
     * path that another invocation already owns.
     */
    const auto directory = std::filesystem::temp_directory_path() /
                           ("picasso-smoke-" + std::to_string(std::random_device{}()));
    Require(std::filesystem::create_directory(directory), "Exclusive test directory");
    try {
        CheckFiles(directory);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
        throw;
    }
    std::filesystem::remove_all(directory);
#endif
}

}
