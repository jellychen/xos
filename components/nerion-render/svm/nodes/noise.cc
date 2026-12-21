/**
 * @file noise.cc
 * @brief Evaluate one- through four-dimensional procedural texture fields.
 */

#include "noise.h"
#include "lattice.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Compute an axis-specific displacement used for warping and color decorrelation.
 * @tparam N Number of active coordinate axes.
 * @param layer Independent sample stream.
 * @return Offset in the interval [100,200] on each active axis.
 */
template <int N>
constexpr glm::vec4 Shift(int layer) noexcept {
    /*
     * One-dimensional noise uses only the stream key. Higher dimensions
     * append the axis index so no pair of coordinates shares an offset.
     */
    const auto key = Bits(float(layer));
    glm::vec4  offset{};
    for (int i = 0; i < N; ++i) {
        const auto hash = N == 1 ? Lattice<1>({key}) : Lattice<2>({key, Bits(float(i))});
        offset[i]       = 100.f + 100.f * (float(hash) * 0x1p-32f);
    }
    return offset;
}

/**
 * @brief Reuse the sixteen vertex hashes of a four-dimensional lattice cell.
 * @param base Minimum cell corner in modular coordinates.
 * @return Gradient selectors until this worker reuses the same hash bucket.
 */
const std::array<std::uint8_t, 16>& GradientCodes(
    const std::array<std::uint32_t, 4>& base) noexcept {
    /*
     * The active footprint includes the distortion axes and the three
     * color streams. A full tag comparison handles collisions regardless
     * of the lacunarity, number of fields or coordinate discontinuities.
     */
    constexpr std::size_t                                         kSlots = 64;
    thread_local std::array<std::array<std::uint32_t, 4>, kSlots> keys{};
    thread_local std::array<std::array<std::uint8_t, 16>, kSlots> codes{};
    thread_local std::uint64_t                                    ready = 0;
    const auto mix  = base[0] + 17u * base[1] + 37u * base[2] + 53u * base[3];
    const auto slot = (mix * 2654435769u) >> 26;
    const auto bit  = std::uint64_t{1} << slot;
    auto&      row  = codes[slot];
    if ((ready & bit) == 0 || keys[slot] != base) {
        keys[slot] = base;
        ready |= bit;
        for (unsigned i = 0; i < row.size(); ++i) {
            auto key = base;
            for (int axis = 0; axis < 4; ++axis) {
                key[axis] += (i >> axis) & 1u;
            }
            row[i] = static_cast<std::uint8_t>(Lattice<4>(key) & 31u);
        }
    }
    return row;
}

/**
 * @brief Evaluate the gradient at one vertex of a unit hypercube.
 * @tparam N Number of dimensions in the lattice.
 * @param code Selector from the lattice hash.
 * @param delta Signed displacement from this vertex.
 * @return Projection onto the gradient selected by the vertex hash.
 */
template <int N>
float Corner(std::uint32_t code, glm::vec4 delta) noexcept {
    /*
     * The gradient table is implicit. Low bits choose signs, higher bits
     * choose the participating axes or the length of a 1D gradient.
     */
    const auto signedTerm = [code](float value, unsigned mask) {
        return (code & mask) ? -value : value;
    };
    if constexpr (N == 1) {
        return signedTerm(delta.x * float(1u + (code & 7u)), 8);
    } else if constexpr (N == 2) {
        const int primary = (code >> 2) & 1;
        return signedTerm(delta[primary], 1) + signedTerm(2.f * delta[1 - primary], 2);
    } else if constexpr (N == 3) {
        const auto sector    = code & 15u;
        const int  secondary = sector < 4 ? 1 : (sector == 12u || sector == 14u) ? 0 : 2;
        return signedTerm(delta[(sector >> 3)], 1) + signedTerm(delta[secondary], 2);
    } else {
        const auto group = (code >> 3) & 3u;
        return signedTerm(delta[group == 3 ? 1 : 0], 1) + signedTerm(delta[group < 2 ? 1 : 2], 2) +
               signedTerm(delta[group == 0 ? 2 : 3], 4);
    }
}

/**
 * @brief Interpolate improved Perlin gradients in one through four dimensions.
 * @tparam N Number of active axes, with the 1D coordinate in X.
 * @param point Texture position after scale and octave transforms.
 * @return Signed field normalized for this dimension.
 */
template <int N>
float Gradient(glm::vec4 point) noexcept {
    /*
     * Bound integer conversion before computing vertex keys. Beyond a
     * million units restore a half-cell phase lost to binary32 precision.
     */
    constexpr std::array         kScale{0.25f, 0.6616f, 0.982f, 0.8344f};
    std::array<std::uint32_t, N> base{};
    glm::vec4                    local{}, fade{};
    for (int i = 0; i < N; ++i) {
        const auto p = point[i];
        if (!std::isfinite(p)) {
            return 0;
        }
        const auto bounded = std::abs(p) < 100000.f
                                 ? p
                                 : std::fmod(p, 100000.f) + (std::abs(p) >= 1000000.f ? 0.5f : 0.f);
        const auto origin  = std::floor(bounded);
        base[i]            = static_cast<std::uint32_t>(static_cast<std::int32_t>(origin));
        const auto t       = bounded - origin;
        local[i]           = t;
        fade[i]            = t * t * t * (t * (6.f * t - 15.f) + 10.f);
    }

    /*
     * Bit i selects the upper corner along axis i. Reduce adjacent pairs
     * in place so the interpolation order is X, Y, Z and finally W.
     */
    constexpr unsigned        kCount = 1u << N;
    std::array<float, kCount> dots;
    const auto*               codes = [&]() -> const std::uint8_t* {
        if constexpr (N == 4) {
            return GradientCodes(base).data();
        }
        return nullptr;
    }();
    for (unsigned index = 0; index < kCount; ++index) {
        auto key   = base;
        auto delta = local;
        for (int j = 0; j < N; ++j) {
            const auto side = (index >> j) & 1u;
            key[j] += side;
            delta[j] -= float(side);
        }
        dots[index] = Corner<N>(N == 4 ? codes[index] : Lattice<N>(key), delta);
    }
    for (int axis = 0; axis < N; ++axis) {
        const unsigned groups = kCount >> (axis + 1);
        for (unsigned i = 0; i < groups; ++i) {
            dots[i] = glm::mix(dots[2 * i], dots[2 * i + 1], fade[axis]);
        }
    }
    return dots.front() * kScale[N - 1];
}

/**
 * @brief Octave combination selected by a noise texture.
 */
enum class Fractal {
    /**
     * @brief Add independent bands with optional amplitude normalization.
     */
    FBM,
    /**
     * @brief Multiply successive positive-biased bands.
     */
    MULTIFRACTAL,
    /**
     * @brief Feed the previous band back into the next weight.
     */
    HYBRID,
    /**
     * @brief Square folded bands and mask their successors.
     */
    RIDGED,
    /**
     * @brief Modulate fine detail by accumulated elevation.
     */
    TERRAIN
};

/**
 * @brief Read the validated mode by reference, keeping the texel loop allocation-free.
 * @param inputs Current texture or wave node.
 * @return Requested combination rule. Wave distortion always uses fBM.
 */
Fractal Mode(const Inputs& inputs) noexcept {
    const auto it = inputs.node_.properties_.find("fractal");
    if (it == inputs.node_.properties_.end()) {
        return Fractal::FBM;
    }
    const auto& name = std::get<std::string>(it->second);
    if (name == "MULTIFRACTAL") {
        return Fractal::MULTIFRACTAL;
    }
    if (name == "HYBRID_MULTIFRACTAL") {
        return Fractal::HYBRID;
    }
    if (name == "RIDGED_MULTIFRACTAL") {
        return Fractal::RIDGED;
    }
    return name == "HETERO_TERRAIN" ? Fractal::TERRAIN : Fractal::FBM;
}

/**
 * @brief Texture controls shared across all requested color streams.
 */
struct Bands {
    /**
     * @brief Octave blending rule.
     */
    Fractal mode_;

    /**
     * @brief Additional complete octaves and the optional final fraction.
     */
    int   whole_;
    float fraction_;

    /**
     * @brief Per-octave amplitude and frequency multipliers.
     */
    float decay_, step_;

    /**
     * @brief Elevation bias and feedback gain.
     */
    float offset_, gain_;

    /**
     * @brief Remap fBM to a nominal zero-to-one range.
     */
    bool normalize_;
};

/**
 * @brief Evaluate fractional Brownian motion without displacing a reused coordinate.
 * @tparam N Active axes.
 * @param point Warped input position.
 * @param bands Fractal controls.
 * @return Interpolation of two consecutive octave sums.
 */
template <int N>
float Brownian(glm::vec4 point, const Bands& bands) noexcept {
    /*
     * Normalize each complete sum separately. Weighting just the last
     * octave before normalizing changes every earlier octave's amplitude.
     */
    float      sum = 0, weight = 0, amplitude = 1, frequency = 1;
    const auto finish = [&](float value, float total) {
        return bands.normalize_ ? 0.5f * value / total + 0.5f : value;
    };
    for (int level = 0; level <= bands.whole_; ++level) {
        sum += amplitude * Gradient<N>(point * frequency);
        weight += amplitude;
        amplitude *= bands.decay_;
        frequency *= bands.step_;
    }
    const float complete = finish(sum, weight);
    if (bands.fraction_ == 0 || amplitude == 0) {
        return complete;
    }
    const auto extra = amplitude * Gradient<N>(point * frequency);
    return glm::mix(complete, finish(sum + extra, weight + amplitude), bands.fraction_);
}

/**
 * @brief Evaluate a multifractal in ascending frequency order.
 * @tparam N Active axes.
 * @param point Sample coordinate after any domain warping.
 * @param bands Controls shared with the other color streams.
 * @return Unclipped scalar for this stream.
 */
template <int N>
float Sample(glm::vec4 point, const Bands& bands) noexcept {
    if (bands.mode_ == Fractal::FBM) {
        return Brownian<N>(point, bands);
    }

    /*
     * Ridged noise consumes only complete octaves. Other modes use
     * the fractional part as a multiplier on the final contribution.
     */
    const int last   = bands.whole_ + int(bands.fraction_ > 0 && bands.mode_ != Fractal::RIDGED);
    float     result = bands.mode_ == Fractal::MULTIFRACTAL ? 1.f : 0.f;
    float     mask = 1, amplitude = 1;
    for (int level = 0; level <= last; ++level) {
        if (bands.mode_ == Fractal::HYBRID && mask <= 0.001f) {
            break;
        }
        const auto  layer    = Gradient<N>(point);
        const float fraction = level > bands.whole_ ? bands.fraction_ : 1.f;
        switch (bands.mode_) {
        case Fractal::MULTIFRACTAL: result *= 1.f + fraction * amplitude * layer; break;
        case Fractal::TERRAIN:
            result += fraction * ((layer + bands.offset_) * amplitude * (level ? result : 1.f));
            break;
        case Fractal::HYBRID: {
            const float signal = (layer + bands.offset_) * amplitude;
            mask               = std::min(mask, 1.f);
            result += fraction * mask * signal;
            mask *= bands.gain_ * signal;
            break;
        }
        case Fractal::RIDGED: {
            const float ridge  = bands.offset_ - std::abs(layer);
            const float signal = ridge * ridge * mask;
            result += amplitude * signal;
            mask = std::clamp(signal * bands.gain_, 0.f, 1.f);
            break;
        }
        case Fractal::FBM: break;
        }
        point *= bands.step_;
        amplitude *= bands.decay_;
    }
    return result;
}

/**
 * @brief Apply a common distortion before evaluating the requested bands.
 * @tparam N Active coordinate dimensions.
 * @param point Scaled coordinate with the active axes in leading components.
 * @param bands Fractal controls.
 * @param distortion Signed strength of the domain warp.
 * @param color Whether to evaluate the additional green and blue streams.
 * @return RGB and primary scalar in W.
 */
template <int N>
glm::vec4 Streams(glm::vec4 point, const Bands& bands, float distortion, bool color) noexcept {
    /*
     * Sample all warp channels at the same original position. Updating
     * the domain between channels would feed X distortion into Y and Z.
     */
    static constexpr auto kOffsets = [] {
        std::array<glm::vec4, N + 2> offsets{};
        for (int i = 0; i < N + 2; ++i) {
            offsets[i] = Shift<N>(i);
        }
        return offsets;
    }();
    if (distortion != 0) {
        const auto source = point;
        for (int axis = 0; axis < N; ++axis) {
            point[axis] += distortion * Gradient<N>(source + kOffsets[axis]);
        }
    }
    const float primary = Sample<N>(point, bands);
    if (!color) {
        return glm::vec4{primary};
    }
    return {
        primary,
        Sample<N>(point + kOffsets[N], bands),
        Sample<N>(point + kOffsets[N + 1], bands),
        primary};
}

}  // namespace

/**
 * @brief Generate independent color channels from the original binary32 words.
 * @param point Texture coordinates with an independent W input.
 * @param dimensions Number of active axes, from one through four.
 * @param color Whether any consumer needs the two extra channels.
 * @return Scene-linear color and the common scalar value in W.
 */
glm::vec4 WhitePattern(glm::vec4 point, int dimensions, bool color) noexcept {
    /*
     * A one-dimensional texture consumes W. With a full four-word key,
     * permutations supply independent streams without discarding an axis.
     */
    const auto x = Bits(point.x), y = Bits(point.y), z = Bits(point.z), w = Bits(point.w);
    const auto hash = [&](int channel) {
        const auto seed = Bits(static_cast<float>(channel));
        switch (dimensions) {
        case 1: return channel == 0 ? Lattice<1>({w}) : Lattice<2>({w, seed});
        case 2: return channel == 0 ? Lattice<2>({x, y}) : Lattice<3>({x, y, seed});
        case 3: return channel == 0 ? Lattice<3>({x, y, z}) : Lattice<4>({x, y, z, seed});
        default:
            if (channel == 1) {
                return Lattice<4>({z, x, w, y});
            }
            return channel == 2 ? Lattice<4>({w, z, y, x}) : Lattice<4>({x, y, z, w});
        }
    };
    const float first = float(hash(0)) * 0x1p-32f;
    return color ? glm::vec4{first, float(hash(1)) * 0x1p-32f, float(hash(2)) * 0x1p-32f, first}
                 : glm::vec4{first};
}

/**
 * @brief Combine continuous signed gradient fields using fractional octave control.
 * @param inputs Noise or wave node with amplitude and frequency controls.
 * @param point Scaled input coordinates.
 * @param distortion Displacement magnitude before octave evaluation.
 * @param color Whether to generate the two extra independent channels.
 * @return Three linear noise channels followed by the primary scalar.
 * @throws std::domain_error For nonfinite detail or unresolved input bindings.
 */
glm::vec4 GradientPattern(const Inputs& inputs, glm::vec4 point, float distortion, bool color) {
    /*
     * Only detail is capped. In particular a linked roughness may exceed
     * one and a negative lacunarity flips alternating octaves.
     */
    const float detail = std::clamp(inputs.Scalar("detail", 2), 0.f, 15.f);
    if (!std::isfinite(detail)) {
        throw std::domain_error("Nonfinite noise detail");
    }
    const auto  mode = Mode(inputs);
    const Bands bands{
        mode,
        int(detail),
        glm::fract(detail),
        std::max(0.f, inputs.Scalar("roughness", 0.5f)),
        inputs.Scalar("lacunarity", 2),
        mode == Fractal::FBM || mode == Fractal::MULTIFRACTAL ? 0.f : inputs.Scalar("offset", 0),
        mode == Fractal::HYBRID || mode == Fractal::RIDGED ? inputs.Scalar("gain", 1) : 1.f,
        inputs.Property("normalize", true)};
    switch (inputs.Dimensions()) {
    case 1:  return Streams<1>({point.w, 0, 0, 0}, bands, distortion, color);
    case 2:  return Streams<2>(point, bands, distortion, color);
    case 4:  return Streams<4>(point, bands, distortion, color);
    default: return Streams<3>(point, bands, distortion, color);
    }
}

}  // namespace XOS::Nerion::Detail
