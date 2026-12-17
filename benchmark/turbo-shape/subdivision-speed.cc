/**
 * @file subdivision-speed.cc
 * @brief Measures cold Catmull-Clark refinement and repeated edits with reusable topology.
 */

#include <subdivision/subdivision.h>
#include <subdivision/subdivision-consecutiveness.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <fstream>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace XOS::TS::Parallel;
using Clock = std::chrono::steady_clock;

/**
 * @brief Describes a reproducible open or periodic control lattice.
 */
struct Sample {
    /**
     * @brief Name used in the benchmark report.
     */
    const char* name_;

    /**
     * @brief Number of control cells on the two axes.
     */
    unsigned width_, height_;

    /**
     * @brief Uniform refinement levels.
     */
    int level_;

    /**
     * @brief Whether both coordinate directions wrap at the seam.
     */
    bool closed_;

    /**
     * @brief Split every nth control quad into triangles. Zero preserves quads.
     */
    unsigned diagonal_;
};

/**
 * @brief Cases cover a small preview, mixed valences, an open sheet and large closed tori.
 */
constexpr Sample kSamples[] = {
    {      "patch",  32,  24, 3, false, 0},
    {      "mixed",  96,  80, 2, false, 3},
    {      "torus", 128,  96, 2,  true, 0},
    {  "triangles", 256, 208, 1,  true, 1},
    {      "sheet", 400, 256, 1, false, 0},
    {"large-torus", 400, 256, 2,  true, 0},
};

/**
 * @brief Writes the exact logical buffers without floating-point text conversion or padding.
 * @param stream Optional binary output opened by the caller.
 * @param result Completed one-shot or reusable refinement.
 * @param topology Include the face arities and ordered corners for the first evaluation.
 * @throws std::runtime_error If the refined sizes or write operation are invalid.
 */
template <class Result>
void Capture(std::ofstream& stream, const Result& result, bool topology) {
    static_assert(sizeof(PositionV3F32) == 3 * sizeof(float));
    if (!result.nverts_ || !result.nfaces_ || result.verts_.Count() != result.nverts_ ||
        result.vertes_pre_face_.Count() != result.nfaces_ ||
        result.vert_indices_.Count() != size_t(result.nfaces_) * 4) {
        throw std::runtime_error("Incomplete subdivision buffers");
    }
    if (!stream.is_open()) {
        return;
    }
    if (topology) {
        const uint32_t counts[] = {result.nverts_, result.nfaces_};
        stream.write(reinterpret_cast<const char*>(counts), sizeof(counts));
        stream.write(
            reinterpret_cast<const char*>(result.vertes_pre_face_.Data()),
            size_t(result.nfaces_) * sizeof(uint32_t));
        stream.write(
            reinterpret_cast<const char*>(result.vert_indices_.Data()),
            size_t(result.nfaces_) * 4 * sizeof(uint32_t));
    }
    stream.write(
        reinterpret_cast<const char*>(result.verts_.Data()),
        size_t(result.nverts_) * sizeof(PositionV3F32));
    if (!stream) {
        throw std::runtime_error("Incomplete subdivision capture");
    }
}

/**
 * @brief Times one complete operation without input generation or buffer verification.
 * @param operation Checked geometry operation.
 * @return Elapsed microseconds.
 * @throws std::runtime_error When the evaluated operation reports failure.
 */
template <class Operation>
double Timed(Operation operation) {
    const auto begin = Clock::now();
    if (!operation()) {
        throw std::runtime_error("Refinement rejected a valid control surface");
    }
    return std::chrono::duration<double, std::micro>(Clock::now() - begin).count();
}

/**
 * @brief Generates the cage, times both public paths and moves a different vertex per update.
 * @param sample Size, seam and triangulation pattern of the control lattice.
 * @param parallel Enable workers on the one-shot path when available.
 * @param stream Optional comparison file. Writes are outside timed intervals.
 */
void Measure(const Sample& sample, bool parallel, std::ofstream& stream) {
    const auto            width    = sample.width_ + !sample.closed_;
    const auto            height   = sample.height_ + !sample.closed_;
    const auto            vertices = width * height;
    std::vector<float>    xyz(3 * vertices);
    std::vector<unsigned> degrees, indices;

    /*
     * Use one physical vertex at each periodic seam. Deformation is smooth and bounded
     * so both the fine planar grid and the inner torus retain their winding.
     */
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            const double u      = (2 * std::numbers::pi * x) / width;
            const double v      = (2 * std::numbers::pi * y) / height;
            const auto   slot   = 3 * (y * width + x);
            const double radius = 3 + std::cos(v);
            xyz[slot]           = sample.closed_ ? radius * std::cos(u) : u;
            xyz[slot + 1]       = sample.closed_ ? radius * std::sin(u) : v;
            xyz[slot + 2] = sample.closed_ ? std::sin(v) : 0.2 * std::sin(3 * u) * std::cos(2 * v);
            if (x == sample.width_ || y == sample.height_) {
                continue;
            }
            const auto row = (y + 1) % height, col = (x + 1) % width;
            const auto a = y * width + x, b = y * width + col;
            const auto c = row * width + col, d = row * width + x;
            if (sample.diagonal_ && (x + 2 * y) % sample.diagonal_ == 0) {
                degrees.insert(degrees.end(), {3, 3});
                indices.insert(indices.end(), {a, b, c, a, c, d});
            } else {
                degrees.push_back(4);
                indices.insert(indices.end(), {a, b, c, d});
            }
        }
    }

    const auto   faces = static_cast<unsigned>(degrees.size());
    const double cold  = [&] {
        Subdivision  once;
        const double elapsed = Timed([&] {
            return once.CheckAndExec(
                {vertices, faces, xyz.data(), degrees.data(), indices.data(), parallel},
                sample.level_);
        });
        Capture(stream, once, true);
        return elapsed;
    }();

    SubdivisionConsecutiveness plan;
    const auto                 build = Timed([&] {
        return plan.BuildTopo({vertices, faces, degrees.data(), indices.data()}, sample.level_);
    });
    const auto                 first = Timed([&] { return plan.Exec(xyz.data(), vertices); });
    Capture(stream, plan, true);

    /*
     * Include the first evaluation in the report separately from steady-state edits.
     * Serialize each updated position buffer, keeping disk traffic outside the timer.
     */
    std::array<double, 11> updates;
    for (size_t i = 0; i < updates.size(); ++i) {
        xyz[3 * ((i * 1031 + 17) % vertices) + 2] += 0.001f;
        updates[i] = Timed([&] { return plan.Exec(xyz.data(), vertices); });
        Capture(stream, plan, false);
    }
    std::sort(updates.begin(), updates.end());
    std::printf(
        "%s,%u,%d,%u,%u,%.3f,%.3f,%.3f,%.3f\n",
        sample.name_,
        faces,
        sample.level_,
        plan.nfaces_,
        plan.nverts_,
        cold,
        build,
        first,
        updates[updates.size() / 2]);
}
}

/**
 * @brief Executes a single measured case in an isolated process.
 * @param argc Argument count including the program name.
 * @param argv Sample number, one-shot worker flag and optional path for binary comparison.
 * @return Nonzero on an invalid sample, solver failure or incomplete capture.
 */
int main(int argc, char** argv) {
    try {
        const auto id = argc > 1 ? std::stoul(argv[1]) : 0;
        if (id >= std::size(kSamples)) {
            return 2;
        }
        std::ofstream stream;
        if (argc > 3) {
            stream.open(argv[3], std::ios::binary);
            if (!stream) {
                return 3;
            }
        }
        Measure(kSamples[id], argc > 2 && std::stoi(argv[2]) != 0, stream);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Subdivision benchmark failed: %s\n", error.what());
        return 1;
    }
}
