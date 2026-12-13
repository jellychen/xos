/**
 * @file random-scenes.cc
 * @brief Differential rendering with reproducible mixed CPU and device scenes.
 */

#include "scene-step.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>

namespace XOS::Picasso::Benchmark {
namespace {

/**
 * @brief Odd dimensions cross a device tile and leave nonaligned row ends.
 */
constexpr int kWidth = 137, kHeight = 97;

/**
 * @brief Number of independently saved operations before a final readback.
 */
constexpr unsigned kSteps = 8;

/**
 * @brief Extended frames retain the first eight operations and add three mixed passes.
 */
constexpr unsigned kComplexSteps = 32;

/**
 * @brief Differences between two complete premultiplied frames.
 */
struct Difference {
    /**
     * @brief Pixel count with any differing channel.
     */
    unsigned changed_ = 0;

    /**
     * @brief Pixels outside single-byte rounding.
     */
    unsigned over_one_ = 0;

    /**
     * @brief Pixels differing by more than sixteen channel levels.
     */
    unsigned severe_ = 0;

    /**
     * @brief Maximum absolute channel discrepancy.
     */
    unsigned peak_ = 0;

    /**
     * @brief Device column and row of the first peak.
     */
    int x_ = 0, y_ = 0;

    /**
     * @brief Total of the maximum channel difference per pixel.
     */
    unsigned sum_ = 0;

    /**
     * @brief CPU and device image fingerprints for duplicate and replay checks.
     */
    std::uint64_t cpu_ = 14695981039346656037ull, gpu_ = 14695981039346656037ull;
};

/**
 * @brief Measure the entire frame including the untouched background and crop boundaries.
 * @param cpu Reference image produced by Picasso's software renderer.
 * @param gpu Synchronized readback from the same sequence of commands.
 * @return Aggregate error and first peak coordinate.
 */
Difference Compare(const Image& cpu, const Image& gpu) {
    Difference result;
    for (int y = 0; y < kHeight; ++y) {
        const auto expected = cpu.Row(y), actual = gpu.Row(y);
        for (int x = 0; x < kWidth; ++x) {
            const auto a = expected[x], b = actual[x];
            result.cpu_ = (result.cpu_ ^ a) * 1099511628211ull;
            result.gpu_ = (result.gpu_ ^ b) * 1099511628211ull;
            if (a == b) {
                continue;
            }
            unsigned delta = 0;
            for (unsigned shift = 0; shift < 32; shift += 8) {
                const int diff = int((a >> shift) & 255) - int((b >> shift) & 255);
                delta          = std::max(delta, unsigned(std::abs(diff)));
            }
            ++result.changed_;
            result.over_one_ += delta > 1;
            result.severe_ += delta > 16;
            result.sum_ += delta;
            if (delta > result.peak_) {
                result.peak_ = delta;
                result.x_    = x;
                result.y_    = y;
            }
        }
    }
    return result;
}

/**
 * @brief Save raw converted frames only on explicit diagnostic runs.
 * @param directory Requested output directory.
 * @param name Seed, command position and renderer.
 * @param image Borrowed premultiplied native pixels.
 * @throws std::ios_base::failure On incomplete writes.
 */
void Capture(const std::filesystem::path& directory, const std::string& name, const Image& image) {
    std::ofstream stream;
    stream.exceptions(std::ios::failbit | std::ios::badbit);
    stream.open(directory / (name + ".argb"), std::ios::binary);
    for (int y = 0; y < kHeight; ++y) {
        const auto row = image.Row(y);
        stream.write(reinterpret_cast<const char*>(row.data()), row.size_bytes());
    }
    stream.close();
}

/**
 * @brief Render a seed independently with optional per-operation diagnosis.
 * @param seed Scene identifier independent of all earlier random choices.
 * @param cpu Software destination reused only after clear.
 * @param gpu Device destination preserving queue and resource caches across frames.
 * @param steps Number of operations to draw before the final comparison.
 * @param trace Read intermediate results after every command.
 * @param isolated Start each operation with identical input pixels for fault attribution.
 * @param capture Optional directory receiving lossless frames.
 * @param frames Hashes of completed CPU frames, excluding intermediate readbacks.
 * @return Largest absolute channel error across the measured steps.
 * @throws std::runtime_error On a failed draw, readback or capture.
 */
unsigned Render(
    unsigned                     seed,
    Canvas&                      cpu,
    Canvas&                      gpu,
    unsigned                     steps,
    bool                         trace,
    bool                         isolated,
    const std::filesystem::path& capture,
    std::set<std::uint64_t>&     frames) {
    /*
     * Use the specified engine's raw words to keep identical scenes across standard libraries.
     */
    std::mt19937 random(seed);
    Image        tile(37, 29);
    for (auto& pixel : tile.Pixels()) {
        const auto value = random();
        const auto alpha = value >> 24;
        const auto red   = ((value >> 16) & 255) * alpha / 255;
        const auto green = ((value >> 8) & 255) * alpha / 255;
        const auto blue  = (value & 255) * alpha / 255;
        pixel            = (alpha << 24) | (red << 16) | (green << 8) | blue;
    }
    const auto background = random() % 3 ? (0xff000000u | random()) : 0;
    cpu.Clear(background);
    gpu.Clear(background);

    /*
     * Normally keep command batching intact. Diagnostic modes expose the first
     * divergent step or remove accumulated errors by replaying the reference parent.
     */
    unsigned worst = 0;
    for (unsigned i = 0; i < steps; ++i) {
        const SceneStep step(random, i);
        if (isolated && i) {
            gpu.Clear();
            gpu.DrawImage(cpu.Target());
        }
        for (auto* target : {&cpu, &gpu}) {
            try {
                step.Draw(*target, tile);
            } catch (const std::exception& error) {
                std::fprintf(
                    stderr,
                    "seed=%u step=%u renderer=%s kind=%s clip=%u source=%u shape=%u aa=%d "
                    "error=%s\n",
                    seed,
                    i,
                    target == &cpu ? "cpu" : "gpu",
                    SceneStep::names_[step.kind_],
                    step.clip_,
                    step.source_,
                    step.choices_[0] % 5,
                    step.smooth_,
                    error.what());
                throw;
            }
        }
        if (!trace && i + 1 < steps) {
            continue;
        }
        const auto pixels = gpu.Readback();
        const auto delta  = Compare(cpu.Target(), *pixels);
        /*
         * With identical parents each discrepancy belongs to exactly one
         * operation. Record the actual sample and source settings so rounding
         * failures can be reproduced without capturing complete frames.
         */
        if (isolated && delta.changed_) {
            std::fprintf(
                stderr,
                "seed=%u step=%u kind=%s source=%u transform=%u blend=%u filter=%u "
                "stop_mode=%u extend=%u origin=%.2f,%.2f xy=%d,%d cpu=%08x gpu=%08x "
                "angle_step=%d effect=%u blur=%u,%u blur_first=%u shadow=%u\n",
                seed,
                i,
                SceneStep::names_[step.kind_],
                step.source_,
                step.transform_,
                unsigned(step.blend_),
                step.choices_[7] % 2,
                step.choices_[10] % 2,
                step.choices_[9] % 4,
                step.box_.x_,
                step.box_.y_,
                delta.x_,
                delta.y_,
                cpu.Target().Row(delta.y_)[delta.x_],
                pixels->Row(delta.y_)[delta.x_],
                int(step.choices_[6] % 13) - 6,
                step.choices_[12] % 8,
                step.choices_[9] % 17,
                step.choices_[10] % 13,
                step.choices_[11] % 2,
                step.choices_[13] % 2);
        }
        worst = std::max(worst, delta.peak_);
        if (i + 1 == steps) {
            frames.insert(delta.cpu_);
        }
        std::printf(
            "%u,%u,%s,%u,%u,%u,%u,%d,%d,%u,%u,%u,%u,%u,%d,%d,%016llx,%016llx\n",
            seed,
            i,
            SceneStep::names_[step.kind_],
            step.source_,
            step.clip_,
            step.transform_,
            unsigned(step.blend_),
            step.smooth_,
            int(step.rule_),
            delta.changed_,
            delta.over_one_,
            delta.severe_,
            delta.peak_,
            delta.sum_,
            delta.x_,
            delta.y_,
            static_cast<unsigned long long>(delta.cpu_),
            static_cast<unsigned long long>(delta.gpu_));
        if (!capture.empty()) {
            const auto name = std::to_string(seed) + "-" + std::to_string(i);
            Capture(capture, name + "-cpu", cpu.Target());
            Capture(capture, name + "-gpu", *pixels);
        }
    }
    return worst;
}

/**
 * @brief Parse an unsigned argument with no trailing syntax.
 * @param text Borrowed command-line value.
 * @return Requested seed or count.
 * @throws std::invalid_argument For malformed or out-of-range values.
 */
unsigned Number(std::string_view text) {
    unsigned   result = 0;
    const auto end    = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        throw std::invalid_argument("Expected an unsigned integer");
    }
    return result;
}

}
}

/**
 * @brief Run 1,000 mixed frames by default and print reproducible CSV diagnostics.
 * @param argc Argument count including the executable.
 * @param argv Optional --complex, --seed N, --count N, --exact, --trace, --isolated and --capture
 * DIR.
 * @return Zero within the chosen limit, one for failed scenes, two for setup or I/O errors.
 */
int main(int argc, char** argv) {
    using namespace XOS::Picasso;
    using namespace XOS::Picasso::Benchmark;
    unsigned seed = 0;
    try {
        /*
         * Use --exact to catch a single changed channel on integer compositors.
         * Other devices may round normalized values by one level during blending.
         */
        unsigned              count = 1000, limit = 1, steps = kSteps;
        bool                  trace = false, isolated = false;
        std::filesystem::path capture;
        for (int i = 1; i < argc; ++i) {
            const std::string_view option = argv[i];
            if (option == "--seed" && i + 1 < argc) {
                seed = Number(argv[++i]);
            } else if (option == "--count" && i + 1 < argc) {
                count = Number(argv[++i]);
            } else if (option == "--complex") {
                steps = kComplexSteps;
            } else if (option == "--exact") {
                limit = 0;
            } else if (option == "--trace") {
                trace = true;
            } else if (option == "--isolated") {
                trace = isolated = true;
            } else if (option == "--capture" && i + 1 < argc) {
                capture = argv[++i];
                std::filesystem::create_directories(capture);
            } else {
                throw std::invalid_argument("Unknown or incomplete scene option");
            }
        }
        if (!count || count - 1 > UINT32_MAX - seed) {
            throw std::invalid_argument("Invalid seed range");
        }

        /*
         * Keep both canvases alive across frames to expose stale geometry and upload caches.
         */
        Image      reference(kWidth, kHeight);
        Canvas     cpu(reference), gpu(kWidth, kHeight, Xpu::HostContext{});
        const auto backend = gpu.GetBackend();
        if (!backend) {
            throw std::runtime_error("A device canvas is required");
        }
        std::set<std::uint64_t> unique;
        unsigned                failed = 0, peak = 0;
        std::puts(
            "seed,step,kind,source,clip,transform,blend,aa,rule,changed,over1,over16,peak,sum,x,y,"
            "cpu,gpu");
        for (unsigned i = 0; i < count; ++i, ++seed) {
            try {
                const auto error = Render(seed, cpu, gpu, steps, trace, isolated, capture, unique);
                failed += error > limit;
                peak = std::max(peak, error);
            } catch (const std::ios_base::failure&) {
                throw;
            } catch (const std::runtime_error& error) {
                std::fprintf(stderr, "seed=%u failed=%s\n", seed, error.what());
                /*
                 * A failed draw can leave an open layer. Rebuild the two contexts
                 * before collecting failures from subsequent independent scenes.
                 */
                ++failed;
                cpu = Canvas(reference);
                gpu = Canvas(kWidth, kHeight, Xpu::HostContext{});
            }
        }
        std::fprintf(
            stderr,
            "scenes=%u distinct=%zu failed=%u peak=%u limit=%u backend=%u\n",
            count,
            unique.size(),
            failed,
            peak,
            limit,
            unsigned(*backend));
        return failed ? 1 : 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "seed=%u error=%s\n", seed, error.what());
        return 2;
    }
}
