/**
 * @file trace-film.h
 * @brief Immutable stratified camera samples shared by CPU tiles and device queues.
 */

#ifndef NXR_RENDER_TRACER_TRACE_FILM_H
#define NXR_RENDER_TRACER_TRACE_FILM_H

#include <glm/integer.hpp>
#include <glm/vec2.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief A box-filtered Sobol sequence bank with optional independent aperture coordinates.
 */
class TraceFilm final {
public:

    /**
     * @brief Retain a sequence bank on the rendering worker, outside the tile loop.
     * @param samples Samples per pixel for the entire render, or zero for procedural sampling.
     * @param aperture Whether the camera has a nonzero pupil.
     * @throws std::bad_alloc If a new bank cannot be allocated.
     */
    void Prepare(unsigned samples, bool aperture);

    /**
     * @brief Expose a two-vector header and contiguous planes for device upload.
     * @return Borrowed data valid while the film is retained. Only the header is present for
     * procedural sampling and single pinhole rays.
     */
    [[nodiscard]] std::span<const glm::vec2> Data() const noexcept {
        static constexpr glm::vec2 kProcedural[2]{
            {0, 0},
            {0, 0}
        };
        static constexpr glm::vec2 kCenter[2]{
            {1, 0},
            {0, 0}
        };
        if (points_) {
            return *points_;
        }
        return Procedural() ? std::span<const glm::vec2>{kProcedural}
                            : std::span<const glm::vec2>{kCenter};
    }

    /**
     * @brief Detect table-free sampling without reading the device header.
     * @return True when the caller should evaluate both coordinates directly.
     */
    [[nodiscard]] bool Procedural() const noexcept {
        return stride_ == 0;
    }

    /**
     * @brief Get a stable permutation for one pixel and one camera dimension set.
     * @param x Column from the left of the full frame.
     * @param y Row from the bottom of the full frame.
     * @param seed Per-render seed, independent of tile and batch size.
     * @param dimension Zero selects pixel filtering, one selects the aperture.
     * @return Pattern offset and scramble key reused across samples.
     */
    [[nodiscard]] glm::uvec2 Sequence(unsigned x, unsigned y, unsigned seed, unsigned dimension)
        const noexcept;

    /**
     * @brief Load a sample by its absolute index, preserving the sequence across previews.
     * @param sequence Per-pixel pattern and shuffle key.
     * @param sample Zero-based sample number.
     * @param aperture Select the optional second plane.
     * @return Bottom-up filter offsets or a uniform pair for concentric lens mapping.
     */
    [[nodiscard]] glm::vec2 Point(glm::uvec2 sequence, unsigned sample, bool aperture)
        const noexcept {
        if (!aperture && sample == 0) {
            return glm::vec2{511.5f / 1022.f};
        }
        /*
         * Owen permutation in reversed-bit order preserves the prefix strata.
         * Exhausting a pattern advances to the next one before repeating.
         */
        auto bits = glm::bitfieldReverse(sample);
        bits ^= bits * 0x3d20adeau;
        bits = (bits + sequence.y) * ((sequence.y >> 16u) | 1u);
        bits ^= bits * 0x05526c56u;
        bits ^= bits * 0x53a22864u;
        const unsigned mask     = stride_ - 1u;
        const auto     shuffled = glm::bitfieldReverse(bits);
        const auto     index    = sequence.x + ((sample & ~mask) | (shuffled & mask));
        const auto     count    = stride_ * 256u;
        return (*points_)[2u + (index & (count - 1u)) + (aperture ? count : 0u)];
    }

private:

    /**
     * @brief Number of pairs per pattern and read-only bank shared by concurrent frames.
     */
    unsigned                                      stride_{1};
    std::shared_ptr<const std::vector<glm::vec2>> points_;
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_FILM_H
