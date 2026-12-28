/**
 * @file noise.cc
 * @brief Lower lattice gradients and octave sums to portable scalar expressions.
 */

#include "noise.h"
#include "linear-access.h"
#include "linear.h"
#include "random.h"
#include "scalar.h"
#include "../ir/kernel.h"
#include "../ir/recording.h"

#include <algorithm>

#include <array>
#include <stdexcept>
#include <vector>

namespace XOS::Parallix {

namespace {

/**
 * @brief Compute the signed lattice coordinate and its successor as unsigned words.
 * @param x Integral f32 coordinate representable as i32.
 * @param period Positive period in cells, or null for an unbounded field.
 * @return Two lattice coordinates using Warp's signed remainder convention.
 * @throws std::logic_error For invalid graph operands or scope.
 */
std::array<Value, 2> Neighbors(Value x, const Value* period) {
    /*
     * Remainder keeps the sign of the dividend. In particular the
     * predecessor of cell zero has index -1, not period minus one.
     */
    const auto magnitude = ToUInt(Abs(x));
    const auto span      = period ? Select(UInt(0) < *period, *period, UInt(1)) : UInt(1);
    const auto index     = period ? magnitude % span : magnitude;
    const auto first     = Select(x < 0.0f, UInt(0) - index, index);
    const auto next      = first + UInt(1);
    return {first, period ? Select((next ^ span) < UInt(1), UInt(0), next) : next};
}

/**
 * @brief Derive a random lattice vector without modifying the caller's stream.
 * @param seed Permuted cell coordinates combined with the field seed.
 * @return One signed gradient or an N-dimensional unit vector.
 * @throws std::logic_error For invalid graph operands or scope.
 */
template <std::size_t N>
std::array<Value, N> Direction(Value seed) {
    const auto stream = Local(seed);
    if constexpr (N == 1) {
        return {RandF(stream, Constant(-1), Constant(1))};
    } else {
        std::array<Value, N> gradient{};
        for (auto& v : gradient) {
            v = RandF(stream) - 0.5f;
        }
        auto sum = gradient[0] * gradient[0];
        for (std::size_t i = 1; i < N; ++i) {
            sum = sum + gradient[i] * gradient[i];
        }

        /*
         * Preserve component-wise division order. A zero draw yields a
         * zero vector and must never execute a division by zero.
         */
        const auto length = Sqrt(sum);
        const auto safe   = Select(0.0f < length, length, Constant(1));
        for (auto& v : gradient) {
            v = v / safe;
        }
        return gradient;
    }
}

/**
 * @brief Immutable lattice intermediates retained by a scalar field's reverse rule.
 * @tparam N Number of coordinate axes, from one to four.
 */
template <std::size_t N>
struct Lattice {
    /**
     * @brief Fractional offsets and interpolation weights in axis order.
     */
    std::array<Value, N> fraction_, weight_;

    /**
     * @brief Corner directions ordered with the x bit varying fastest.
     */
    std::array<std::array<Value, N>, 1u << N> directions_;

    /**
     * @brief Right minus left child values, indexed by the parent in a binary heap.
     */
    std::array<Value, 1u << N> differences_;

    /**
     * @brief Final projection after blending all axes.
     */
    Value value_;
};

/**
 * @brief Blend the 2^N corner projections with quintic interpolation.
 * @param state Immutable u32 field seed.
 * @param position Coordinates in lattice units.
 * @param periods Optional positive periods in cells.
 * @return Forward field and immutable interpolation data for differentiation.
 * @throws std::logic_error For invalid graph operands or scope.
 */
template <std::size_t N>
Lattice<N> Sample(
    Value                       state,
    const std::array<Value, N>& position,
    const std::array<Value, N>* periods = nullptr) {
    /*
     * Precompute coordinate products once per axis. The seed is added to
     * the last axis product before combining the other axes by XOR.
     */
    constexpr std::array                kPrime{73856093u, 19349663u, 53471161u, 10000019u};
    constexpr std::size_t               kCorners = 1u << N;
    std::array<std::array<Value, 2>, N> hashes{}, delta{};
    for (std::size_t j = 0; j < N; ++j) {
        const auto x       = Floor(position[j]);
        const auto corners = Neighbors(x, periods ? &(*periods)[j] : nullptr);
        const auto t       = position[j] - x;
        delta[j]           = {t, t - 1.0f};
        for (std::size_t i = 0; i < 2; ++i) {
            const auto term = corners[i] * UInt(kPrime[j]);
            hashes[j][i]    = j + 1 == N ? term + state : term;
        }
    }

    /*
     * Corner bit zero selects the x neighbor, bit one the y neighbor.
     * Reducing adjacent pairs therefore interpolates x first.
     */
    std::array<Value, kCorners> values{};
    Lattice<N>                  cell{};
    auto&                       slopes = cell.directions_;
    for (std::size_t i = 0; i < kCorners; ++i) {
        auto hash = hashes[0][i & 1];
        for (std::size_t j = 1; j < N; ++j) {
            hash = hash ^ hashes[j][(i >> j) & 1];
        }
        slopes[i]       = Direction<N>(hash);
        auto projection = delta[0][i & 1] * slopes[i][0];
        for (std::size_t j = 1; j < N; ++j) {
            projection = projection + delta[j][(i >> j) & 1] * slopes[i][j];
        }
        values[i] = projection;
    }

    /*
     * Parent indices at each level occupy [pairs, 2 * pairs). Keep the
     * differences and the directions so a later Grad reuses every draw.
     */
    for (std::size_t j = 0; j < N; ++j) {
        const auto t      = delta[j][0];
        cell.fraction_[j] = t;
        cell.weight_[j]   = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
        const auto pairs  = kCorners >> (j + 1);
        for (std::size_t i = 0; i < pairs; ++i) {
            const auto left = values[2 * i], change = values[2 * i + 1] - left;
            cell.differences_[pairs + i] = change;
            values[i]                    = change * cell.weight_[j] + left;
        }
    }
    cell.value_ = values[0];
    return cell;
}

/**
 * @brief Differentiate the interpolation tree, optionally composing its symmetric Hessian.
 * @tparam Second Compute second partials for a curl reverse pass.
 * @tparam N Number of coordinate axes.
 * @param cell Snapshots of the corner field and its first-order blending terms.
 * @return Gradient for an ordinary field or a row-major Hessian for a curl derivative.
 * @throws std::logic_error For expired graph snapshots.
 */
template <bool Second, std::size_t N>
auto Derive(const Lattice<N>& cell) {
    /*
     * A corner projection is linear, with the sampled direction as its slope
     * and zero curvature. Only rows touched by a blend can become nonzero.
     */
    constexpr std::size_t kCorners = 1u << N;
    auto                  slopes   = cell.directions_;
    using Matrix                   = std::array<std::array<Value, N>, N>;
    std::array<Matrix, Second ? kCorners : 0> hessians{};
    const auto                                zero = Constant(0);
    for (std::size_t j = 0; j < N; ++j) {
        const auto t = cell.fraction_[j], weight = cell.weight_[j];
        const auto first = 30.0f * t * t * (t * (t - 2.0f) + 1.0f);
        Value      second{};
        if constexpr (Second) {
            second = 60.0f * t * (t * (t * 2.0f - 3.0f) + 1.0f);
        }
        const auto pairs = kCorners >> (j + 1);
        for (std::size_t i = 0; i < pairs; ++i) {
            /*
             * Warp's Hessian routine adds the base gradient before the
             * weight derivative. Its first-order routine adds it last.
             */
            const auto           left = 2 * i, right = left + 1;
            const auto           difference = cell.differences_[pairs + i];
            std::array<Value, N> delta{};
            for (std::size_t axis = 0; axis < N; ++axis) {
                const auto base = slopes[left][axis];
                delta[axis]     = slopes[right][axis] - base;
                auto change     = delta[axis] * weight;
                if constexpr (Second) {
                    change = base + change;
                }
                if (axis == j) {
                    change = change + difference * first;
                }
                slopes[i][axis] = Second ? change : change + base;
            }
            if constexpr (Second) {
                /*
                 * Only compute the upper triangle. The diagonal receives
                 * both product-rule terms, rounded separately before S''.
                 * The fourth diagonal never enters a spatial curl.
                 */
                for (std::size_t row = 0; row <= j && row < 3; ++row) {
                    for (std::size_t col = row; col < N; ++col) {
                        auto term = zero;
                        if (row < j) {
                            const auto a = hessians[left][row][col], b = hessians[right][row][col];
                            term = a + (b - a) * weight;
                        }
                        if (col == j) {
                            term = term + delta[row] * first;
                        }
                        if (row == j) {
                            term = term + delta[col] * first;
                            if (col == j) {
                                term = term + difference * second;
                            }
                        }
                        hessians[i][row][col] = term;
                        hessians[i][col][row] = term;
                    }
                }
            }
        }
    }
    if constexpr (Second) {
        return hessians[0];
    } else {
        return slopes[0];
    }
}

/**
 * @brief Snapshot the field seed and check coordinates before opening a loop scope.
 * @param state Random stream or unsigned scalar.
 * @param position Borrowed f32 coordinate snapshots.
 * @return Immutable u32 snapshot for the forward and reverse programs.
 * @throws std::logic_error For invalid operands or scope.
 */
Value FieldSeed(Value state, std::span<const Value> position) {
    const auto& graph = Detail::Recording::Current();
    const auto  seed  = Detail::RandomState(state);
    if (graph.Resolve(seed).type_ != "u32" ||
        std::ranges::any_of(position, [&](Value v) { return graph.Resolve(v).type_ != "f32"; })) {
        throw std::invalid_argument("Noise requires a u32 seed and f32 coordinates");
    }
    return seed;
}

/**
 * @brief Record an immutable Perlin field with an analytic coordinate derivative.
 * @tparam N Number of coordinates and, for a periodic field, periods.
 * @param state Seed or random stream sampled once before any later state changes.
 * @param position Finite f32 coordinates in lattice units.
 * @param periods Optional u32 cell periods, borrowed for this call.
 * @return Scalar field handle. Differentiation propagates only through coordinates.
 * @throws std::logic_error For invalid coordinates, periods or recording.
 */
template <std::size_t N>
Value Field(
    Value                       state,
    const std::array<Value, N>& position,
    const std::array<Value, N>* periods = nullptr) {
    const auto fieldSeed = FieldSeed(state, position);
    if (periods) {
        /*
         * Reject invalid static periods during recording. Dynamic periods
         * have a positive-value contract and use a guarded divisor.
         */
        for (auto width : *periods) {
            const auto& node = Detail::Recording::Current().Resolve(width);
            if (node.type_ != "u32" ||
                (node.op_ == Op::UINT && (!node.data_ || node.data_ > INT32_MAX))) {
                throw std::invalid_argument("Expected a positive noise period in i32 range");
            }
        }
    }
    const auto cell = Sample(fieldSeed, position, periods);
    return Detail::Recording::Current().WithPullbacks(position, cell.value_, [cell](Value seed) {
        /*
         * Start accumulation at positive zero, including a signed zero seed.
         * No second set of random numbers is consumed during differentiation.
         */
        const auto         gradient = Derive<false>(cell);
        const auto         zero     = Constant(0);
        std::vector<Value> result;
        result.reserve(N);
        for (auto slope : gradient) {
            result.push_back(zero + slope * seed);
        }
        return result;
    });
}

/**
 * @brief Evaluate each octave with Warp's seed schedule and rounding order.
 * @tparam N Position dimension, including time in the four-dimensional case.
 * @param state Immutable seed snapshot.
 * @param position Coordinates in lattice units.
 * @param octaves Number of frequencies as a u32 word.
 * @param lacunarity Frequency multiplier per octave.
 * @param gain Amplitude multiplier per octave.
 * @param evaluate Recording callback receiving the seed local, scaled position and both weights.
 * @throws std::logic_error For incompatible operands or recording scope.
 */
template <std::size_t N>
void Octaves(
    Value                       state,
    const std::array<Value, N>& position,
    Value                       octaves,
    Value                       lacunarity,
    Value                       gain,
    const auto&                 evaluate) {
    /*
     * The third spatial seed becomes the initial seed of the next octave.
     * Planar fields use the original seed at every frequency.
     */
    const auto one       = Constant(1);
    const auto frequency = Local(one), amplitude = Local(one), seed = Local(state);
    ForRange(octaves, [&](Value) {
        const auto           scale = frequency.Get(), weight = amplitude.Get();
        std::array<Value, N> pt{};
        for (std::size_t j = 0; j < N; ++j) {
            pt[j] = position[j] * scale;
        }
        evaluate(seed, pt, weight, scale);
        frequency.Set(scale * lacunarity);
        amplitude.Set(weight * gain);
    });
}

/**
 * @brief Route three potential fields into the signed terms of each spatial curl component.
 * @param seed Mutable octave seed, advanced twice.
 * @param evaluate Builds a single shared derivative computation for all three fields.
 * @param store Records one signed pair for the selected field.
 * @throws std::logic_error For invalid recording scopes.
 */
void Potentials(Value seed, const auto& evaluate, const auto& store) {
    /*
     * Keep one lattice calculation in the device loop even in four dimensions.
     * Each potential contributes to exactly two components of the curl.
     */
    ForRange(UInt(3), [&](Value id) {
        const auto derivatives = evaluate(seed.Get());
        for (unsigned j = 0; j < 3; ++j) {
            If((id ^ UInt(j)) < UInt(1), [&] {
                store(derivatives, (j + 1) % 3, (j + 2) % 3);
                if (j < 2) {
                    seed.Set(RandInit(seed.Get(), UInt(j == 0 ? 10019689u : 13112221u)).Get());
                }
            });
        }
    });
}

/**
 * @brief Contract each octave's Hessians with the vector output cotangent.
 * @tparam N Number of input axes, two to four.
 * @param state Initial seed snapshot.
 * @param position Original f32 coordinates.
 * @param octaves Unsigned octave count.
 * @param lacunarity Frequency multiplier, held fixed by Warp's adjoint.
 * @param gain Amplitude multiplier, also held fixed.
 * @param seed Two or three cotangent components.
 * @return One derivative per coordinate, including time when present.
 * @throws std::logic_error For invalid operands or recording.
 */
template <std::size_t N>
std::vector<Value> ReverseCurl(
    Value                       state,
    const std::array<Value, N>& position,
    Value                       octaves,
    Value                       lacunarity,
    Value                       gain,
    Value                       seed) {
    /*
     * Cotangents remain constant across octaves. Accumulate the contracted
     * Jacobian in frequency order instead of summing matrices first.
     */
    const auto         g    = Components(seed);
    const auto         zero = Constant(0);
    std::vector<Value> sums;
    for (std::size_t j = 0; j < N; ++j) {
        sums.push_back(Local(zero));
    }
    Octaves(
        state,
        position,
        octaves,
        lacunarity,
        gain,
        [&](Value stream, const auto& pt, Value weight, Value scale) {
            const auto k       = weight * scale;
            const auto hessian = [&](Value field) { return Derive<true>(Sample(field, pt)); };
            if constexpr (N == 2) {
                const auto h = hessian(stream.Get());
                for (unsigned c = 0; c < 2; ++c) {
                    const auto term = Detail::NativeNegate(h[1][c]) * g[0] + h[0][c] * g[1];
                    sums[c].Set(sums[c].Get() + k * term);
                }
            } else {
                /*
                 * The spatial curl has three outputs for both xyz and xyzt.
                 * Its fourth input affects all three differences via column t.
                 */
                std::array<std::array<Value, N>, 3> positive{}, negative{};
                for (unsigned j = 0; j < 3; ++j) {
                    for (std::size_t c = 0; c < N; ++c) {
                        positive[j][c] = Local(zero);
                        negative[j][c] = Local(zero);
                    }
                }
                Potentials(stream, hessian, [&](const auto& h, unsigned plus, unsigned minus) {
                    for (std::size_t c = 0; c < N; ++c) {
                        positive[plus][c].Set(h[minus][c]);
                        negative[minus][c].Set(h[plus][c]);
                    }
                });
                for (std::size_t c = 0; c < N; ++c) {
                    const auto term = [&](unsigned j) {
                        return g[j] * (positive[j][c].Get() - negative[j][c].Get());
                    };
                    sums[c].Set(sums[c].Get() + k * (term(0) + term(1) + term(2)));
                }
            }
        });
    for (auto& sum : sums) {
        sum = sum.Get();
    }
    return sums;
}

/**
 * @brief Record a planar or spatial curl with a joint derivative for all components.
 * @tparam N Position dimension, two to four.
 * @param state Immutable u32 field seed or RandInit local.
 * @param position Coordinates in lattice units.
 * @param octaves Unsigned number of frequencies.
 * @param lacunarity Frequency multiplier per octave.
 * @param gain Amplitude multiplier per octave.
 * @return Two or three consecutive f32 components in a vector handle.
 * @throws std::logic_error For invalid graph operands or scope.
 */
template <std::size_t N>
Value Curl(
    Value                       state,
    const std::array<Value, N>& position,
    Value                       octaves,
    Value                       lacunarity,
    Value                       gain) {
    const auto& graph = Detail::Recording::Current();
    if (graph.Resolve(octaves).type_ != "u32" || graph.Resolve(lacunarity).type_ != "f32" ||
        graph.Resolve(gain).type_ != "f32") {
        throw std::invalid_argument("CurlNoise requires u32 octaves and f32 scale and gain");
    }

    /*
     * Keep positive and negative terms separate until after the octave
     * sum to match the rounding of independent vector potentials.
     */
    const auto                        initial = FieldSeed(state, position), zero = Constant(0);
    std::array<Value, N == 2 ? 2 : 3> positive{}, negative{};
    for (unsigned j = 0; j < positive.size(); ++j) {
        positive[j] = Local(zero);
        if constexpr (N > 2) {
            negative[j] = Local(zero);
        }
    }
    Octaves(
        initial,
        position,
        octaves,
        lacunarity,
        gain,
        [&](Value stream, const auto& pt, Value weight, Value) {
            const auto gradient = [&](Value field) { return Derive<false>(Sample(field, pt)); };
            const auto add      = [&](Value sum, Value v) { sum.Set(sum.Get() + weight * v); };
            if constexpr (N == 2) {
                const auto slope = gradient(stream.Get());
                add(positive[0], slope[1]);
                add(positive[1], slope[0]);
            } else {
                Potentials(stream, gradient, [&](const auto& slope, unsigned plus, unsigned minus) {
                    add(positive[plus], slope[minus]);
                    add(negative[minus], slope[plus]);
                });
            }
        });

    /*
     * Finish all mutable reads before emitting consecutive result nodes.
     * The reverse pass sees one vector seed, including unused components.
     */
    Value result{};
    if constexpr (N == 2) {
        result = Vec({Detail::NativeNegate(positive[0].Get()), positive[1].Get()});
    } else {
        for (unsigned j = 0; j < 3; ++j) {
            positive[j] = positive[j].Get();
            negative[j] = negative[j].Get();
        }
        result =
            Vec({positive[0] - negative[0], positive[1] - negative[1], positive[2] - negative[2]});
    }
    return Detail::Recording::Current().WithPullbacks(position, result, [=](Value seed) {
        return ReverseCurl(initial, position, octaves, lacunarity, gain, seed);
    });
}

/**
 * @brief Validate a shaped noise argument and specialize by coordinate count.
 * @param p Ordinary f32 vector with two to four axes.
 * @param use Callback taking a fixed array of component snapshots.
 * @return Recorded field or curl.
 * @throws std::logic_error For matrices, other shapes, invalid types or scope.
 */
Value AtPosition(Value p, const auto& use) {
    const auto data = Detail::ReadLinear(p);
    if (data->kind_ != Detail::LinearKind::PLAIN || data->columns_ || data->rows_ < 2 ||
        data->rows_ > 4 ||
        Detail::Recording::Current().Resolve(data->elements_.front()).type_ != "f32") {
        throw std::invalid_argument("Noise requires a two to four component f32 vector");
    }
    const auto& a = data->elements_;
    if (a.size() == 2) {
        return use(std::array{a[0], a[1]});
    }
    if (a.size() == 3) {
        return use(std::array{a[0], a[1], a[2]});
    }
    return use(std::array{a[0], a[1], a[2], a[3]});
}

}  // namespace

/**
 * @brief Sample one through four dimensions of Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite f32 scalar or a two to four component f32 vector with i32 cell indices.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value Noise(Value state, Value p) {
    if (Detail::IsLinear(p)) {
        return AtPosition(p, [&](const auto& point) { return Field(state, point); });
    }
    return Field(state, std::array{p});
}

/**
 * @brief Evaluate 1D periodic Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @param px Positive x period in cells as a u32 word.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value PNoise(Value state, Value p, Value px) {
    const std::array periods{px};
    return Field(state, std::array{p}, &periods);
}

/**
 * @brief Sample a periodic field with one period per coordinate.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite f32 scalar or a two to four component f32 vector.
 * @param periods Positive u32 periods in axis order, borrowed during recording.
 * @return Interpolated scalar field with a coordinate derivative.
 * @throws std::logic_error For invalid types, dimensions or scope.
 */
Value PNoise(Value state, Value p, std::span<const Value> periods) {
    /*
     * A scalar uses one period. Shaped input retains its rank and must
     * supply every axis explicitly, including time for a four-vector.
     */
    if (!Detail::IsLinear(p)) {
        if (periods.size() != 1) {
            throw std::invalid_argument("Expected one noise period");
        }
        return PNoise(state, p, periods.front());
    }
    return AtPosition(p, [&]<std::size_t N>(const std::array<Value, N>& point) {
        if (periods.size() != N) {
            throw std::invalid_argument("Noise period count must match the vector length");
        }
        std::array<Value, N> widths{};
        std::ranges::copy(periods, widths.begin());
        return Field(state, point, &widths);
    });
}

/**
 * @brief Sample a periodic field with inline cell periods.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite f32 scalar or a two to four component f32 vector.
 * @param periods One positive u32 period per coordinate.
 * @return Interpolated scalar field with a coordinate derivative.
 * @throws std::logic_error For invalid types, dimensions or scope.
 */
Value PNoise(Value state, Value p, std::initializer_list<Value> periods) {
    return PNoise(state, p, std::span<const Value>(periods));
}

/**
 * @brief Evaluate a multiscale curl in the plane, in space or over time.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite f32 vector with two, three or four axes in lattice units.
 * @param octaves Unsigned number of frequencies. Zero gives a zero field.
 * @param lacunarity Frequency multiplier, held constant in the reverse pass.
 * @param gain Amplitude multiplier, held constant in the reverse pass.
 * @return A two-component vector for xy or three spatial components for xyz and xyzt.
 * @throws std::logic_error For invalid operands or scope.
 * @details Grad differentiates every coordinate, including time, using the vector seed.
 */
Value CurlNoise(Value state, Value p, Value octaves, Value lacunarity, Value gain) {
    return AtPosition(
        p, [&](const auto& point) { return Curl(state, point, octaves, lacunarity, gain); });
}

/**
 * @brief Evaluate one octave of curl noise at a vector position.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite f32 vector with two, three or four axes.
 * @return A planar or spatial vector with a joint coordinate derivative.
 * @throws std::logic_error For invalid operands or scope.
 */
Value CurlNoise(Value state, Value p) {
    return CurlNoise(state, p, UInt(1), Constant(2), Constant(0.5f));
}

/**
 * @brief Evaluate 2D Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value Noise(Value state, const Vector2& p) {
    return Field(state, std::array{p.x_, p.y_});
}

/**
 * @brief Evaluate 2D periodic Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @param px Positive x period in cells as a u32 word.
 * @param py Positive y period in cells as a u32 word.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value PNoise(Value state, const Vector2& p, Value px, Value py) {
    const std::array periods{px, py};
    return Field(state, std::array{p.x_, p.y_}, &periods);
}

/**
 * @brief Evaluate the 2D curl of a multiscale field.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @param octaves Number of frequencies as a u32 word.
 * @param lacunarity Frequency multiplier per octave.
 * @param gain Amplitude multiplier per octave.
 * @return Curl components in coordinate order.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector2 CurlNoise(Value state, const Vector2& p, Value octaves, Value lacunarity, Value gain) {
    const auto v = Curl(state, std::array{p.x_, p.y_}, octaves, lacunarity, gain);
    return {v[0], v[1]};
}

/**
 * @brief Evaluate the 2D curl of one noise octave.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @return Curl components in coordinate order.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector2 CurlNoise(Value state, const Vector2& p) {
    return CurlNoise(state, p, UInt(1), Constant(2), Constant(0.5f));
}

/**
 * @brief Evaluate 3D Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value Noise(Value state, const Vector3& p) {
    return Field(state, std::array{p.x_, p.y_, p.z_});
}

/**
 * @brief Evaluate 3D periodic Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @param px Positive x period in cells as a u32 word.
 * @param py Positive y period in cells as a u32 word.
 * @param pz Positive z period in cells as a u32 word.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value PNoise(Value state, const Vector3& p, Value px, Value py, Value pz) {
    const std::array periods{px, py, pz};
    return Field(state, std::array{p.x_, p.y_, p.z_}, &periods);
}

/**
 * @brief Evaluate the 3D curl of a multiscale field.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @param octaves Number of frequencies as a u32 word.
 * @param lacunarity Frequency multiplier per octave.
 * @param gain Amplitude multiplier per octave.
 * @return Curl components in coordinate order.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector3 CurlNoise(Value state, const Vector3& p, Value octaves, Value lacunarity, Value gain) {
    const auto v = Curl(state, std::array{p.x_, p.y_, p.z_}, octaves, lacunarity, gain);
    return {v[0], v[1], v[2]};
}

/**
 * @brief Evaluate the 3D curl of one noise octave.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @return Curl components in coordinate order.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector3 CurlNoise(Value state, const Vector3& p) {
    return CurlNoise(state, p, UInt(1), Constant(2), Constant(0.5f));
}

}  // namespace XOS::Parallix
