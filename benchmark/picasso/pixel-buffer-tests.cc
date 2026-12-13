/**
 * @file pixel-buffer-tests.cc
 * @brief Verifies Core Video mapping lifetime, padded rows and packed image interoperability.
 */

#include "components/picasso/picasso.h"

#if defined(XOS_PICASSO_HAS_CORE_VIDEO)
#include <CoreVideo/CoreVideo.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace XOS::Picasso::Benchmark {
namespace {

/**
 * @brief Reports failure of an Apple native-buffer invariant.
 * @param ok Expected condition.
 * @param message Test label.
 */
void Check(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Verifies padded template and dense inputs across vector boundaries and row tails.
 */
void CheckPaddedBlur() {
    constexpr int              kWidth = 259, kHeight = 73, kStride = 267;
    std::vector<std::uint32_t> memory(kStride * kHeight, 0xdeadbeefu);
    CVPixelBufferRef           buffer = nullptr;
    Check(
        CVPixelBufferCreateWithBytes(
            nullptr,
            kWidth,
            kHeight,
            kCVPixelFormatType_32BGRA,
            memory.data(),
            kStride * sizeof(std::uint32_t),
            nullptr,
            nullptr,
            nullptr,
            &buffer) == kCVReturnSuccess,
        "Create padded blur input");
    auto view = Platform::CreateCanvas(buffer);
    CVPixelBufferRelease(buffer);
    Image              packed(kWidth, kHeight), output(kWidth, kHeight), expected(kWidth, kHeight);
    const GaussianBlur blur(1.5, BlurQuality::EXACT);
    BlurWorkspace      workspace;
    for (unsigned mode = 0; mode < 2; ++mode) {
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                const auto word = 0xff000000u | ((x * 65537u + mode * y * 31527u) & 0xffffffu);
                memory[y * kStride + x] = packed.Row(y)[x] = word;
            }
        }
        for (int pass = 0; pass < 12; ++pass) {
            memory[kStride - 1] ^= 0x30303030u;
            if (pass == 8) {
                memory[(kHeight - 2) * kStride + kWidth - 1] ^= 0x00ffffffu;
                packed.Row(kHeight - 2).back() ^= 0x00ffffffu;
            }
            blur.Apply(view.Target(), output);
            blur.Apply(packed, expected, workspace);
            Check(std::ranges::equal(output.Pixels(), expected.Pixels()), "Padded verified blur");
        }
    }
}

/**
 * @brief Renders the same masked, layered and translated content into each destination layout.
 * @param canvas Packed or padded target.
 */
void Render(Canvas& canvas) {
    canvas.Clear(0xff201a03);
    Paint ink;
    ink.SetColor(0xffbb7733);
    canvas.DrawRect(1, 1, 11, 7, ink);
    canvas.SaveLayer({2, 1, 9, 7});
    canvas.Clear(Region(PixelRect{2, 2, 7, 5}), 0xff346786);
    canvas.Restore();
    const Path rect = Region(PixelRect{2, 3, 5, 8}).ToPath();
    canvas.Draw(rect, ink);
    canvas.DrawImage(canvas.Target(), {1, 0});
    canvas.DrawMask(canvas.Target(), {0, 1}, ink);
    ink.SetImagePattern(canvas.Target());
    canvas.DrawRect(2, 1, 8, 5, ink);
}

}

/**
 * @brief Compares native mapped rows against a packed canvas, including overlap and padding.
 */
void TestPixelBuffers() {
    CheckPaddedBlur();
    constexpr int                              width = 13, height = 9, stride = 32;
    constexpr std::uint32_t                    guard = 0xdecafbad;
    std::array<std::uint32_t, stride * height> memory;
    memory.fill(guard);
    CVPixelBufferRef raw = nullptr;
    Check(
        CVPixelBufferCreateWithBytes(
            nullptr,
            width,
            height,
            kCVPixelFormatType_32BGRA,
            memory.data(),
            stride * sizeof(std::uint32_t),
            nullptr,
            nullptr,
            nullptr,
            &raw) == kCVReturnSuccess,
        "create strided pixel buffer");
    Image  packed(width, height);
    Canvas plain(packed);
    Render(plain);
    {
        Canvas mapped = Platform::CreateCanvas(raw);
        CVPixelBufferRelease(raw);
        auto       moved = std::move(mapped);
        const auto info  = moved.GetInfo();
        Check(
            info.raster_stride_ == stride * 4 &&
                info.output_format_ == PixelFormat::BGRA8888_PREMULTIPLIED &&
                moved.Width() == width && moved.Height() == height,
            "mapped shape");
        Check(moved.Target().Pixels().data() == memory.data(), "mapped base");
        Render(moved);
        Check(moved.EncodePng() == plain.EncodePng(), "strided PNG");
        CanvasRecorder recorder(width, height);
        Render(*recorder.GetCanvas());
        moved.Clear();
        recorder.Replay(moved);
        Check(moved.EncodePng() == plain.EncodePng(), "Picture playback into padded native memory");
        const auto blurred = GaussianBlur(1.5).Apply(moved.Target());
        const auto control = GaussianBlur(1.5).Apply(packed);
        Check(std::ranges::equal(blurred->Pixels(), control->Pixels()), "mapped blur source");
        /*
         * Feed padded native pixels directly into both color and blur stages.
         * The shadow must also ignore the guard words after each visible row.
         */
        ImageEffects effects;
        effects.Add(ColorFilter::Contrast(1.25));
        effects.Add(GaussianBlur(2.5, 0));
        effects.Add(DropShadow({-1.5, 0.25}, 1.25));
        const auto mappedEffects = effects.Apply(moved.Target());
        const auto packedEffects = effects.Apply(packed);
        Check(
            std::ranges::equal(mappedEffects->Pixels(), packedEffects->Pixels()),
            "Padded image effect chain");
        Image         result(width, height);
        BlurWorkspace workspace;
        for (const auto& filter :
             {GaussianBlur(0), GaussianBlur(1.5), GaussianBlur(0, 2, BlurQuality::EXACT)}) {
            filter.Apply(moved.Target(), result, workspace);
            Check(
                std::ranges::equal(result.Pixels(), filter.Apply(packed)->Pixels()),
                "strided workspace pixels");
        }
        moved.Flush();
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            Check(
                memory[y * stride + x] == packed.Pixels()[y * width + x],
                "mapped channel or row offset");
        }
        for (int x = width; x < stride; ++x) {
            Check(memory[y * stride + x] == guard, "mapped row padding touched");
        }
    }

    /*
     * Explicit native acceptance runs require the IOSurface system service.
     */
    if (std::getenv("PICASSO_TEST_IOSURFACE")) {
        const auto attributes = CFDictionaryCreateMutable(
            nullptr, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        const auto properties = CFDictionaryCreate(
            nullptr,
            nullptr,
            nullptr,
            0,
            &kCFTypeDictionaryKeyCallBacks,
            &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(attributes, kCVPixelBufferIOSurfacePropertiesKey, properties);
        CVPixelBufferRef shared = nullptr;
        auto             status = CVPixelBufferCreate(
            nullptr, width, height, kCVPixelFormatType_32BGRA, attributes, &shared);
        CFRelease(properties);
        CFRelease(attributes);
        Check(
            status == kCVReturnSuccess && CVPixelBufferGetIOSurface(shared) != nullptr,
            "create IOSurface pixel buffer");
        {
            auto mapped = Platform::CreateCanvas(shared);
            mapped.Clear(0xff123456);
        }
        Check(
            CVPixelBufferLockBaseAddress(shared, kCVPixelBufferLock_ReadOnly) == kCVReturnSuccess,
            "relock IOSurface");
        Check(
            *static_cast<const std::uint32_t*>(CVPixelBufferGetBaseAddress(shared)) == 0xff123456,
            "IOSurface output");
        CVPixelBufferUnlockBaseAddress(shared, kCVPixelBufferLock_ReadOnly);
        CVPixelBufferRelease(shared);
    }

#if !defined(XOS_PICASSO_NO_EXCEPTIONS)
    CVPixelBufferRef invalid = nullptr;
    Check(
        CVPixelBufferCreate(
            nullptr, width, height, kCVPixelFormatType_OneComponent8, nullptr, &invalid) ==
            kCVReturnSuccess,
        "create unsupported buffer");
    bool rejected = false;
    try {
        auto unused = Platform::CreateCanvas(invalid);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CVPixelBufferRelease(invalid);
    Check(rejected, "unsupported pixel format");
#endif
}

}

#endif
