/**
 * @file performance.cc
 * @brief Times initial generation, changes to the rim and reuse of a completed solid.
 */

#include "components/font/pipeline.h"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {

using namespace XOS::Font;
using Clock = std::chrono::steady_clock;

/**
 * @brief Measure the same text at three distinct cache states.
 * @param font Retained font fixture.
 * @param text UTF-8 text supported by the selected face.
 * @param tolerance Model-space chord error, zero for relative accuracy.
 * @throws std::runtime_error If the requested solid cannot be generated.
 * @throws std::bad_alloc If the builder cannot store geometry.
 */
void Measure(const FontHandle& font, std::string_view text, double tolerance) {
    /*
     * Keep font I/O outside timing and ensure each initial build starts from empty caches.
     */
    constexpr int kBuilds = 50;
    constexpr int kReads  = 100000;
    Pipeline      pipeline;
    const auto    start = Clock::now();
    for (int i = 0; i < kBuilds; ++i) {
        pipeline = Pipeline(font, text, 24);
        pipeline.SetTolerance(tolerance).SetExtrusion(true, 3).SetBevel(Bevel::ROUND, 0.5);
        if (!pipeline.GetMesh()) {
            throw std::runtime_error("initial build failed");
        }
    }

    /*
     * Every edit changes the radius without invalidating the planar tessellation.
     */
    const auto built = Clock::now();
    for (int i = 0; i < kBuilds; ++i) {
        if (!pipeline.SetBevel(Bevel::ROUND, 0.5 + 0.0001 * (i + 1)).GetMesh()) {
            throw std::runtime_error("rim edit failed");
        }
    }

    /*
     * Keep the read loop observable and check that unchanged settings reuse the object.
     */
    const auto edited = Clock::now();
    const auto mesh   = pipeline.GetMesh();
    for (int i = 0; i < kReads; ++i) {
        if (pipeline.GetMesh() != mesh) {
            throw std::runtime_error("unexpected rebuild");
        }
    }

    /*
     * Report average wall time per operation, including validation and buffer allocation.
     */
    const auto finished = Clock::now();
    using Milliseconds  = std::chrono::duration<double, std::milli>;
    using Nanoseconds   = std::chrono::duration<double, std::nano>;
    std::cout << text << " | tolerance " << tolerance << " | triangles " << mesh->triangles_.size()
              << " | build ms " << Milliseconds(built - start).count() / kBuilds << " | edit ms "
              << Milliseconds(edited - built).count() / kBuilds << " | reuse ns "
              << Nanoseconds(finished - edited).count() / kReads << '\n';
}

/**
 * @brief Sweep individual Unicode scalars through the full pipeline including corner opening.
 * @param font Face expected to cover the chosen run.
 * @param text Complete UTF-8 scalars without spaces.
 * @return True when every glyph produces a solid with both roundings.
 * @throws std::bad_alloc If a geometry buffer cannot grow.
 * @throws std::length_error If geometry exceeds container capacity.
 */
bool Stress(const FontHandle& font, std::string_view text) {
    /*
     * Vary just the text to exercise repeated pipeline invalidation.
     */
    Pipeline pipeline;
    pipeline.SetFont(font)
        .SetSize(24)
        .SetCurvatureThreshold(0.12)
        .SetMaxCurveSegments(16)
        .SetExtrusion(true, 3)
        .SetCornerRadius(0.12)
        .SetBevel(Bevel::ROUND, 0.5, 4);

    /*
     * Keep separate counts for absent glyphs, failed solids and lost roundings.
     */
    unsigned total     = 0;
    unsigned missing   = 0;
    unsigned failed    = 0;
    unsigned square    = 0;
    unsigned unrounded = 0;
    while (!text.empty()) {
        /*
         * Group continuation bytes with their leader. The font validates the sequence.
         */
        std::size_t length = 1;
        while (length < text.size() && (text[length] & 0xc0) == 0x80) {
            ++length;
        }

        /*
         * Diagnose the exact glyph on failure so it can be replayed individually.
         */
        const auto glyph = text.substr(0, length);
        const auto mesh  = pipeline.SetText(glyph).GetMesh();
        ++total;
        if (!mesh) {
            if (!font->GetOutline(glyph, 24)) {
                ++missing;
            } else {
                ++failed;
                std::cerr << "failed " << glyph << '\n';
            }
        } else {
            square += mesh->rim_depth_ == 0.0;
            unrounded += mesh->corner_radius_ == 0.0;
            if (mesh->corner_radius_ == 0.0) {
                std::cerr << "omitted opening " << glyph << "\n";
            }
        }
        text.remove_prefix(length);
    }
    std::cout << total << " scalars, " << missing << " missing, " << failed << " failed, " << square
              << " square rims, " << unrounded << " omitted openings\n";
    return missing + failed + square + unrounded == 0;
}

}

/**
 * @brief Load a face once and measure its pipeline.
 * @param argc Argument count including program name.
 * @param argv Native font path, UTF-8 run and optional --stress switch.
 * @return Zero for completed measurements, one for invalid arguments or geometry.
 */
int main(int argc, char** argv) {
    try {
        if (argc < 3) {
            return 1;
        }
        /*
         * Reject an unsupported face before starting either measurement.
         */
        const auto face = Face::FromFile(argv[1]);
        if (!face) {
            return 1;
        }
        if (argc == 4 && std::string_view(argv[3]) == "--stress") {
            return Stress(face, argv[2]) ? 0 : 1;
        }
        Measure(face, argv[2], 0.0);
        Measure(face, argv[2], 0.02);
        Measure(face, argv[2], 0.05);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
