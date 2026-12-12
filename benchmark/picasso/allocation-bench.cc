/**
 * @file allocation-bench.cc
 * @brief Counts ordinary C++ heap allocations in individual rendering operations.
 */

#include "components/picasso/picasso.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>

namespace {

/**
 * @brief Counts allocations independently of optional worker participation.
 */
std::atomic<std::size_t> allocations{};

/**
 * @brief Sums requested payload bytes, excluding allocator metadata.
 */
std::atomic<std::size_t> bytes{};

/**
 * @brief Counts releases of non-null allocations.
 */
std::atomic<std::size_t> releases{};

/**
 * @brief Warms the operation and excludes reporting and resource setup from its counters.
 * @param name Human-readable operation name.
 * @param run Synchronous callable using the same resources on each call.
 */
void Measure(const char* name, const auto& run) {
    run();
    run();
    const auto before = allocations.load();
    const auto memory = bytes.load();
    const auto freed  = releases.load();
    run();
    std::printf(
        "%s | allocations %zu | bytes %zu | releases %zu\n",
        name,
        allocations.load() - before,
        bytes.load() - memory,
        releases.load() - freed);
}

}

/**
 * @brief Counts ordinary allocations made by the standalone diagnostic executable.
 * @param size Requested payload bytes.
 * @return Suitably aligned non-null storage.
 * @throws std::bad_alloc If allocation fails and no new handler can recover.
 */
void* operator new(std::size_t size) {
    while (true) {
        if (void* storage = std::malloc(size ? size : 1)) {
            allocations.fetch_add(1, std::memory_order_relaxed);
            bytes.fetch_add(size, std::memory_order_relaxed);
            return storage;
        }
        if (const auto handler = std::get_new_handler()) {
            handler();
        } else {
            throw std::bad_alloc();
        }
    }
}

/**
 * @brief Returns ordinary storage to the system allocator.
 * @param storage Previously allocated storage or null.
 */
void operator delete(void* storage) noexcept {
    if (storage) {
        releases.fetch_add(1, std::memory_order_relaxed);
        std::free(storage);
    }
}

/**
 * @brief Uses the ordinary release counter with compilers emitting sized deletion.
 * @param storage Previously allocated storage.
 * @param size Original allocation size.
 */
void operator delete(void* storage, std::size_t size) noexcept {
    static_cast<void>(size);
    ::operator delete(storage);
}

/**
 * @brief Exercises changing and reusable paths, paint preparation and current-frame filtering.
 * @return Zero after all operations complete.
 */
int main() {
    using namespace XOS::Picasso;
    Path a, b, result;
    /**
     * @brief Replaces the complete geometry of one cubic operand.
     * @param path Destination which may have cached geometry.
     * @param x Horizontal placement.
     */
    const auto curve = [](Path& path, double x) {
        path.Clear();
        path.MoveTo({x, 32});
        path.CubicTo({x + 980, 290}, {x + 185, 720}, {x + 280, 440});
        path.CubicTo({x - 240, 250}, {x + 80, 260}, {x, 32});
        path.Close();
    };
    int phase = 0;
    Measure("Changing cubic intersection", [&] {
        phase ^= 1;
        curve(a, 290 + phase);
        curve(b, 470 - phase);
        result = a.Combine(b, PathOperation::INTERSECTION);
    });
    Measure(
        "Repeated cubic intersection", [&] { result = a.Combine(b, PathOperation::INTERSECTION); });
    a.Clear();
    b.Clear();
    a.AddRectangle({16, 32}, 300, 240);
    b.AddRectangle({170, 120}, 280, 230);
    Measure("Rect intersection", [&] { result = a.Combine(b, PathOperation::INTERSECTION); });

    Image  input(1280, 720), target(1280, 720);
    Canvas canvas(target);
    Paint  paint;
    paint.SetOperator(BlendOperator::SOURCE);
    const std::array<ColorStop, 4> stops{
        {{0, 0xff204090}, {0.25, 0xffe0bc22}, {0.625, 0xff603030}, {1, 0xff2177cc}}
    };
    Measure("Conic preparation", [&] { paint.SetGradient(Gradient::Conic({640, 360}, 0, stops)); });
    Measure("Conic draw", [&] { canvas.DrawRect({0, 0, 1280, 720}, paint); });
    Paint solid;
    solid.SetColor(0x80402010);

    /*
     * Advance the control point on every draw to exercise scan conversion with
     * a cold geometry key and an already initialized canvas.
     */
    Paint opaque;
    opaque.SetColor(0xff204090);

    /**
     * @brief Replaces one control point and renders the resulting cubic path.
     */
    const auto drawCurve = [&] {
        a.Clear();
        a.MoveTo({80.25, 40.5});
        a.CubicTo({680.5 + (phase++ % 256) * 0.25, 25}, {1100, 710}, {300.5, 650.25});
        a.CubicTo({5, 400}, {50.5, 180.5}, {80.25, 40.5});
        a.Close();
        canvas.Draw(a, opaque);
    };
    opaque.SetAntialias(false);
    Measure("Changing binary cubic fill", drawCurve);
    opaque.SetAntialias(true);
    Measure("Changing grayscale cubic fill", drawCurve);

    /*
     * Retain the operands while replacing the owning result of each operation.
     * The last two cases produce a single rectangle and an empty set.
     */
    constexpr std::array leftBoxes{
        PixelRect{ 10,  20, 350, 240},
        PixelRect{ 80, 190, 420, 480},
        PixelRect{510, 115, 916, 599}
    };
    constexpr std::array rightBoxes{
        PixelRect{192,  32,  530, 489},
        PixelRect{405, 306,  830, 702},
        PixelRect{700,  45, 1060, 150}
    };
    const Region left(leftBoxes), right(rightBoxes), enclosing(PixelRect{0, 0, 1200, 720});
    Region       combined;
    Measure("Region union", [&] { combined = left.Union(right); });
    Measure("Region intersection", [&] { combined = left.Intersect(right); });
    Measure("Region difference", [&] { combined = left.Subtract(right); });
    Measure("Region exclusive-or", [&] { combined = left.Xor(right); });
    Measure("Region contained union", [&] { combined = left.Union(enclosing); });
    Measure("Region fully subtracted", [&] { combined = left.Subtract(enclosing); });

    /**
     * @brief Records the same sequence of translated and clipped solid rectangles each time.
     * @return Finished picture owning its commands.
     */
    const auto capture = [&] {
        CanvasRecorder recorder(1280, 720);
        auto*          target = recorder.GetCanvas();
        target->Save();
        target->Concat({.tx_ = 2, .ty_ = 3});
        target->Clip(Region(PixelRect{0, 0, 1000, 680}));
        for (int i = 0; i < 96; ++i) {
            target->DrawRect(i % 12 * 80, i / 12 * 64, 53, 36, solid);
        }
        target->Restore();
        return recorder.Finish();
    };
    auto picture = capture();
    Measure("Picture recording, 96 rectangles", [&] { picture = capture(); });
    Measure("Picture playback, 96 rectangles", [&] { picture.Replay(canvas); });
    const GaussianBlur  blur(2, BlurQuality::EXACT);
    BlurWorkspace       work;
    const ImageSnapshot snapshot(input);
    Measure("Blur, mutable input verified", [&] { blur.Apply(input, target); });
    input.UsePixelNotifications();
    Measure("Blur, notified input", [&] { blur.Apply(input, target); });
    input.SetFilterCacheBudget(0);
    Measure("Blur, local workspace", [&] { blur.Apply(input, target); });
    Measure("Blur, retained workspace", [&] { blur.Apply(input, target, work); });
    Measure("Blur, immutable snapshot", [&] { blur.Apply(snapshot, target); });
    return 0;
}
