/**
 * @file volume.cc
 * @brief Lower dense volume sampling to ordinary checked graph expressions.
 */

#include "volume.h"

#include "atomic.h"
#include "float64-access.h"
#include "float64.h"
#include "linear.h"
#include "scalar.h"
#include "../ir/kernel.h"
#include "../ir/recording.h"
#include "../volume-layout.h"

#include <array>
#include <optional>
#include <stdexcept>
#include <vector>

namespace XOS::Parallix {

namespace {

using namespace Detail::VolumeLayout;

/**
 * @brief Validate the packed format tag and advertised scalar count.
 * @param table Volume word binding.
 * @param format Packed voxel type identifier.
 * @return Number of complete addressable values, zero for a truncated table.
 * @throws std::logic_error For an invalid graph binding.
 */
Value CountVoxels(Value table, Value format) {
    const auto count = ReadWord(table, UInt(kCount));
    const auto zero = UInt(0), one = UInt(1);
    const auto scalar = Select(
        (format ^ UInt(kFloat)) < one, count, Select((format ^ UInt(kInt)) < one, count, zero));
    const auto vector  = Select(count <= UInt((UINT32_MAX - kData) / 3), count * UInt(3), zero);
    const auto words   = Select((format ^ UInt(kVector)) < one, vector, scalar);
    const auto invalid = ((UInt(kData) + words) ^ WordCount(table)) | (count >> UInt(31));
    return Select(zero < words, Select(invalid < one, count, zero), zero);
}

/**
 * @brief Cache immutable header expressions across all eight trilinear corners.
 */
class Lattice final {
public:

    /**
     * @brief Use scalar data from the packed lattice.
     * @param table Volume word binding.
     * @throws std::logic_error For invalid graph operands or scope.
     */
    explicit Lattice(Value table)
        : table_(table),
          format_(ReadWord(table, UInt(0))),
          x_(ReadWord(table, UInt(kShape))),
          y_(ReadWord(table, UInt(kShape + 1))),
          z_(ReadWord(table, UInt(kShape + 2))),
          count_(CountVoxels(table, format_)) {
    }

    /**
     * @brief Override the scalar data with a separate read-only array.
     * @param table Volume word binding.
     * @param input Float array indexed by linear voxel ID.
     * @param background Float value for out-of-range reads.
     * @throws std::logic_error For invalid graph operands or scope.
     */
    Lattice(Value table, Value input, Value background) : Lattice(table) {
        if (Detail::Recording::Current().Resolve(input).op_ != Op::INPUT ||
            Detail::Recording::Current().Resolve(background).type_ != "f32") {
            throw std::logic_error("Expected a read-only volume input and f32 background");
        }
        input_          = input;
        background_     = background;
        const auto size = Size(input);
        count_          = Select(count_ < size, count_, size);
    }

    /**
     * @brief Disallow reverse reads after potentially mutating the volume.
     * @throws std::logic_error For atomic tables without a saved forward snapshot.
     */
    void CheckReplay() const {
        if (Detail::Recording::Current().Resolve(table_).op_ != Op::TABLE) {
            throw std::logic_error("Volume gradients require a read-only table");
        }
    }

    /**
     * @brief Get the differentiable background of an external field.
     * @return The caller's scalar or an empty handle for embedded voxels.
     */
    [[nodiscard]] std::optional<Value> Background() const {
        return input_ ? std::optional{background_} : std::nullopt;
    }

    /**
     * @brief Validate the three axes independently before accepting a flat ID.
     * @param i X coordinate in signed word representation.
     * @param j Y coordinate in signed word representation.
     * @param k Z coordinate in signed word representation.
     * @return Z-contiguous voxel index or UINT32_MAX outside the active field.
     * @throws std::logic_error For invalid graph operands or scope.
     */
    [[nodiscard]] Value Index(Value i, Value j, Value k) const {
        const auto flat    = (i * y_ + j) * z_ + k;
        const auto miss    = UInt(UINT32_MAX);
        const auto bounded = Select(flat < count_, flat, miss);
        return Select(i < x_, Select(j < y_, Select(k < z_, bounded, miss), miss), miss);
    }

    /**
     * @brief Sample one corner with the selected background policy.
     * @param i X coordinate.
     * @param j Y coordinate.
     * @param k Z coordinate.
     * @return Float voxel value or background.
     * @throws std::logic_error For invalid graph operands or scope.
     */
    [[nodiscard]] Value Read(Value i, Value j, Value k) const {
        const auto index = Index(i, j, k);
        if (input_) {
            return Select(index < count_, (*input_)[index], background_);
        }

        /*
         * Choose a valid word address first. Background reads and in-range
         * reads each require just one table access.
         */
        const auto address = Select(index < count_, UInt(kData) + index, UInt(kBackground));
        return AsFloat(
            Select((format_ ^ UInt(kFloat)) < UInt(1), ReadWord(table_, address), UInt(0)));
    }

    /**
     * @brief Preserve signed integer values as raw 32-bit words.
     * @param i X coordinate.
     * @param j Y coordinate.
     * @param k Z coordinate.
     * @return Voxel bits or background. A type mismatch yields zero.
     * @throws std::logic_error For invalid graph operands or scope.
     */
    [[nodiscard]] Value ReadInteger(Value i, Value j, Value k) const {
        const auto index   = Index(i, j, k);
        const auto address = Select(index < count_, UInt(kData) + index, UInt(kBackground));
        return Select((format_ ^ UInt(kInt)) < UInt(1), ReadWord(table_, address), UInt(0));
    }

    /**
     * @brief Read one interleaved xyz voxel with a shared address calculation.
     * @param i X coordinate.
     * @param j Y coordinate.
     * @param k Z coordinate.
     * @return Vector voxel or background. A type mismatch yields zero.
     * @throws std::logic_error For invalid graph operands or scope.
     */
    [[nodiscard]] Vector3 ReadVector(Value i, Value j, Value k) const {
        const auto index = Index(i, j, k);
        const auto address =
            Select(index < count_, UInt(kData) + index * UInt(3), UInt(kBackground));
        const auto valid     = (format_ ^ UInt(kVector)) < UInt(1);
        const auto component = [&](std::uint32_t offset) {
            return AsFloat(Select(valid, ReadWord(table_, address + UInt(offset)), UInt(0)));
        };
        return {component(0), component(1), component(2)};
    }

    /**
     * @brief Write one complete voxel without allowing addresses in the header.
     * @param i Signed x coordinate in word representation.
     * @param j Signed y coordinate in word representation.
     * @param k Signed z coordinate in word representation.
     * @param format Expected voxel type.
     * @param words One scalar word or three vector words in xyz order.
     * @throws std::logic_error For an immutable binding or invalid graph operands.
     */
    template <std::size_t Width>
    void Store(
        Value                           i,
        Value                           j,
        Value                           k,
        std::uint32_t                   format,
        const std::array<Value, Width>& words) const {
        /*
         * The accepted element count already bounds the full payload for
         * this type. Test before scaling, so UINT32_MAX cannot wrap around
         * and overwrite a header word or background component.
         */
        static_assert(Width == 1 || Width == 3);
        const auto index = Index(i, j, k);
        const auto typed = Select((format_ ^ UInt(format)) < UInt(1), index, count_);
        If(typed < count_, [&] {
            const auto address = UInt(kData) + typed * UInt(Width);
            for (std::uint32_t component = 0; component < Width; ++component) {
                (void)AtomicExchange(table_, address + UInt(component), words[component]);
            }
        });
    }

private:

    /**
     * @brief Borrowed packed lattice, voxel format and three xyz extents.
     */
    Value table_, format_, x_, y_, z_;

    /**
     * @brief Number of addressable voxels after checking the external input size.
     */
    Value count_;

    /**
     * @brief Optional external scalar array and its associated background.
     */
    std::optional<Value> input_;
    Value                background_{};
};

/**
 * @brief Convert an integral float coordinate without clamping negative positions to voxel zero.
 * @param value Rounded or floored component of the sample location.
 * @return Unsigned coordinate or the missing index sentinel.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value Coordinate(Value value) {
    return Select(0.0f <= value, ToUInt(value), UInt(UINT32_MAX));
}

/**
 * @brief Enumerate a trilinear cell, keeping Warp's x-major and z-fast order.
 * @param point Fractional location in voxel units.
 * @param visit Receives xyz indices, selected weights and their derivative signs.
 * @throws std::logic_error For invalid graph operands or scope.
 */
template <typename Visitor>
void VisitCorners(const Vector3& point, const Visitor& visit) {
    /*
     * Convert both neighbors separately so only the upper neighbor
     * of [-1,0) reaches coordinate zero.
     */
    const auto       x = Floor(point.x_), y = Floor(point.y_), z = Floor(point.z_);
    const auto       u = point.x_ - x, v = point.y_ - y, w = point.z_ - z;
    const std::array i{Coordinate(x), Coordinate(x + 1.0f)};
    const std::array j{Coordinate(y), Coordinate(y + 1.0f)};
    const std::array k{Coordinate(z), Coordinate(z + 1.0f)};
    const std::array wx{1.0f - u, u}, wy{1.0f - v, v}, wz{1.0f - w, w};
    for (unsigned tap = 0; tap < 8; ++tap) {
        const auto a = tap >> 2, b = (tap >> 1) & 1u, c = tap & 1u;
        visit(i[a], j[b], k[c], wx[a], wy[b], wz[c], a != 0, b != 0, c != 0);
    }
}

/**
 * @brief Sign a basis weight without losing the sign of an exact zero.
 * @param positive True for the upper corner of an axis.
 * @param weight Product of the remaining basis factors.
 * @return Derivative factor with the selected sign.
 * @throws std::logic_error For invalid graph operands.
 */
Value SignedWeight(bool positive, Value weight) {
    return positive ? weight : Detail::NativeNegate(weight);
}

/**
 * @brief Propagate an output seed through a scalar or vector volume sample.
 * @param grid Immutable packed field and optional external voxel array.
 * @param point Fractional coordinates used in the forward sample.
 * @param mode Unsigned interpolation mode from the same lane.
 * @param seed Scalar, three vector components or value followed by three slope weights.
 * @param scatter Optional atomic destination for external voxel derivatives.
 * @return Coordinate derivatives followed by the external background derivative if present.
 * @throws std::logic_error For mutable tables or invalid graph operands.
 */
template <bool Gradient, bool Vector>
std::vector<Value> DifferentiateSample(
    const Lattice&       grid,
    const Vector3&       point,
    Value                mode,
    Value                seed,
    std::optional<Value> scatter) {
    grid.CheckReplay();
    const auto zero = Constant(0);
    const auto x = Local(zero), y = Local(zero), z = Local(zero);
    const bool indexed    = grid.Background().has_value();
    const auto background = indexed ? Local(zero) : zero;
    const auto weight     = Gradient || Vector ? seed[0] : seed;
    const auto deposit    = [&](Value index, Value slope, Value sum) {
        /*
         * Index() uses UINT32_MAX for missing voxels. AtomicAddF checks its
         * bounds before writing. Missing taps contribute only to the background.
         */
        if (scatter) {
            (void)AtomicAddF(*scatter, index, slope);
        }
        return Select(index < UInt(UINT32_MAX), sum, sum + slope);
    };

    /*
     * Warp routes every non-linear mode through the rounded index on the
     * reverse pass, even for an unsupported mode whose forward result is zero.
     */
    const auto linear = (mode ^ UInt(1)) < UInt(1);
    if (indexed) {
        If(UInt(0) < (mode ^ UInt(1)), [&] {
            const auto nearest = grid.Index(
                Coordinate(Round(point.x_)),
                Coordinate(Round(point.y_)),
                Coordinate(Round(point.z_)));
            background.Set(deposit(nearest, weight, zero));
        });
    }
    If(linear, [&] {
        auto gx = zero, gy = zero, gz = zero, outside = zero;
        VisitCorners(
            point,
            [&](Value i, Value j, Value k, Value u, Value v, Value w, bool a, bool b, bool c) {
                /*
                 * Contract voxel channels before weighting the coordinate derivatives.
                 * Accumulating the forward gradient first changes rounding.
                 */
                const auto dx = SignedWeight(a, v) * w, dy = SignedWeight(b, u) * w;
                const auto dz = SignedWeight(c, u) * v;
                Value      voxel, scale;
                if constexpr (Vector) {
                    const auto field = grid.ReadVector(i, j, k);
                    scale            = field.x_ * seed[0] + field.y_ * seed[1] + field.z_ * seed[2];
                } else {
                    voxel = grid.Read(i, j, k);
                    scale = voxel * weight;
                }
                gx = gx + scale * dx;
                gy = gy + scale * dy;
                gz = gz + scale * dz;
                if constexpr (Gradient) {
                    /*
                     * Each basis function is linear along a single axis. Its Hessian
                     * has zero diagonal and three symmetric mixed partials.
                     */
                    const auto xy = SignedWeight(a == b, w), xz = SignedWeight(a == c, v);
                    const auto yz = SignedWeight(b == c, u);
                    const auto sx = voxel * seed[1], sy = voxel * seed[2], sz = voxel * seed[3];
                    gx = gx + (zero * sx + xy * sy + xz * sz);
                    gy = gy + (xy * sx + zero * sy + yz * sz);
                    gz = gz + (xz * sx + yz * sy + zero * sz);
                }
                if (indexed) {
                    auto slope = u * v * w * weight;
                    if constexpr (Gradient) {
                        slope = slope + (seed[1] * dx + seed[2] * dy + seed[3] * dz);
                    }
                    outside = deposit(grid.Index(i, j, k), slope, outside);
                }
            });
        x.Set(gx);
        y.Set(gy);
        z.Set(gz);
        if (indexed) {
            background.Set(outside);
        }
    });
    std::vector<Value> result{x.Get(), y.Get(), z.Get()};
    if (indexed) {
        result.push_back(background.Get());
    }
    return result;
}

/**
 * @brief Interpolate a field and optionally accumulate its three partial derivatives.
 * @param grid Header and scalar storage expressions for the current lane.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest sampling and one for trilinear sampling.
 * @param scatter Optional atomic destination for external voxel gradients.
 * @return Scalar with optional gradient, or a vector in the second slot.
 * @throws std::logic_error For invalid graph operands or scope.
 */
template <bool Gradient, bool Vector = false>
VolumeSample Sample(
    const Lattice&       grid,
    const Vector3&       point,
    Value                mode,
    std::optional<Value> scatter = std::nullopt) {
    auto& graph = Detail::Recording::Current();
    /*
     * Modes are per-lane. Closest sampling must never touch the eight-corner
     * neighborhood. Its gradient remains zero, including on half-integer ties.
     */
    const auto zero = Constant(0);
    static_assert(!Gradient || !Vector);
    const auto value = Vector ? zero : Local(zero);
    const auto dx    = (Gradient || Vector) ? Local(zero) : zero;
    const auto dy    = (Gradient || Vector) ? Local(zero) : zero;
    const auto dz    = (Gradient || Vector) ? Local(zero) : zero;
    If(mode < UInt(1), [&] {
        const auto i = Coordinate(Round(point.x_));
        const auto j = Coordinate(Round(point.y_));
        const auto k = Coordinate(Round(point.z_));
        if constexpr (Vector) {
            const auto nearest = grid.ReadVector(i, j, k);
            dx.Set(nearest.x_);
            dy.Set(nearest.y_);
            dz.Set(nearest.z_);
        } else {
            value.Set(grid.Read(i, j, k));
        }
    });
    If((mode ^ UInt(1)) < UInt(1), [&] {
        auto sum = zero, gx = zero, gy = zero, gz = zero;
        VisitCorners(
            point,
            [&](Value i, Value j, Value k, Value u, Value v, Value w, bool a, bool b, bool c) {
                const auto weight = u * v * w;
                if constexpr (Vector) {
                    const auto voxel = grid.ReadVector(i, j, k);
                    gx               = gx + weight * voxel.x_;
                    gy               = gy + weight * voxel.y_;
                    gz               = gz + weight * voxel.z_;
                } else {
                    const auto scalar = grid.Read(i, j, k);
                    sum               = sum + weight * scalar;
                    if constexpr (Gradient) {
                        gx = gx + scalar * (SignedWeight(a, v) * w);
                        gy = gy + scalar * (SignedWeight(b, u) * w);
                        gz = gz + scalar * (SignedWeight(c, u) * v);
                    }
                }
            });
        if constexpr (!Vector) {
            value.Set(sum);
        }
        if constexpr (Gradient || Vector) {
            dx.Set(gx);
            dy.Set(gy);
            dz.Set(gz);
        }
    });

    /*
     * One grouped rule sees all output seeds, including zeros for components
     * that are never read. Capture handles by value for deferred recording.
     */
    const auto scalar = Vector ? zero : value.Get();
    Value      output = scalar;
    if constexpr (Gradient) {
        output = Vec({scalar, dx.Get(), dy.Get(), dz.Get()});
    } else if constexpr (Vector) {
        output = Vec({dx.Get(), dy.Get(), dz.Get()});
    }
    std::vector<Value> targets{point.x_, point.y_, point.z_};
    if (const auto background = grid.Background()) {
        targets.push_back(*background);
    }
    const auto sampled = graph.WithPullbacks(targets, output, [=](Value seed) {
        return DifferentiateSample<Gradient, Vector>(grid, point, mode, seed, scatter);
    });
    if constexpr (Vector) {
        return {
            zero, {sampled[0], sampled[1], sampled[2]}
        };
    } else if constexpr (Gradient) {
        return {
            sampled[0], {sampled[1], sampled[2], sampled[3]}
        };
    }
    return {
        sampled, {zero, zero, zero}
    };
}

/**
 * @brief Apply the affine map or its linear part without inverting a matrix per thread.
 * @param table Packed volume.
 * @param point Source position or direction.
 * @param inverse Select the world-to-index coefficients.
 * @param direction Suppress translation for displacements.
 * @return Transformed vector in the destination space.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector3 MapCoordinates(Value table, const Vector3& point, bool inverse, bool direction) {
    /*
     * Coordinates and arithmetic keep their declared precision. The dense
     * format stores a single set of FP32 coefficients for both precisions.
     */
    const auto input = Vec({point.x_, point.y_, point.z_});
    const bool wide  = Detail::IsFloat64(point.x_);
    const auto read  = [&](std::uint32_t index) {
        const auto coefficient = AsFloat(ReadWord(table, UInt(index)));
        return wide ? Float64(coefficient) : coefficient;
    };
    std::array<Value, 9> coefficients;
    for (std::uint32_t i = 0; i < coefficients.size(); ++i) {
        coefficients[i] = read((inverse ? kInverse : kForward) + i);
    }
    const auto matrix = Mat(3, 3, coefficients);
    const auto offset =
        direction ? Value{}
                  : Vec({read(kTranslation), read(kTranslation + 1), read(kTranslation + 2)});
    const auto source = inverse && !direction ? input - offset : input;

    /*
     * Keep the final three sums consecutive for the grouped pullback.
     * Each row accumulates in x, y, z order without reassociation.
     */
    std::array<Value, 3> result;
    for (unsigned axis = 0; axis < 3; ++axis) {
        std::array<Value, 3> terms;
        for (unsigned row = 0; row < 3; ++row) {
            terms[row] = coefficients[row * 3 + axis] * source[axis];
        }
        for (unsigned row = 0; row < 3; ++row) {
            result[row] = axis ? result[row] + terms[row] : terms[row];
        }
    }
    const auto transformed = Vec(result);
    const auto output      = !inverse && !direction ? transformed + offset : transformed;

    /*
     * Warp 1.20.1 uses its direction transform directly for FP32 adjoints.
     * Its FP64 path instead applies the transpose, including for directions.
     */
    const auto mapped = Detail::Recording::Current().WithPullback(
        input, output, [=](Value seed) { return (wide ? Transpose(matrix) : matrix) * seed; });
    return {mapped[0], mapped[1], mapped[2]};
}

}  // namespace

/**
 * @brief Query the size of a dense volume.
 * @param table Packed Volume::Words() table binding.
 * @return Voxel count as u32, zero for an invalid header.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value VolumeVoxelCount(Value table) {
    return CountVoxels(table, ReadWord(table, UInt(0)));
}

/**
 * @brief Look up the linear index at one integer coordinate.
 * @param table Packed Volume::Words() table binding.
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @return Unsigned linear index or UINT32_MAX outside the volume.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value VolumeLookupIndex(Value table, Value i, Value j, Value k) {
    return Lattice(table).Index(i, j, k);
}

/**
 * @brief Read a stored scalar at one integer coordinate.
 * @param table Packed Volume::Words() table binding.
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @return Voxel value or the stored background.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value VolumeLookupF(Value table, Value i, Value j, Value k) {
    return Lattice(table).Read(i, j, k);
}

/**
 * @brief Read an i32 voxel at one integer coordinate.
 * @param table Packed Volume::Words() table binding.
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @return Signed voxel or background as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value VolumeLookupI(Value table, Value i, Value j, Value k) {
    return Lattice(table).ReadInteger(i, j, k);
}

/**
 * @brief Read a vec3f voxel at one integer coordinate.
 * @param table Packed Volume::Words() table binding.
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @return Vector voxel value or the stored background.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector3 VolumeLookupV(Value table, Value i, Value j, Value k) {
    return Lattice(table).ReadVector(i, j, k);
}

/**
 * @brief Sample a signed integer volume at the closest voxel.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @return Signed voxel or background as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value VolumeSampleI(Value table, const Vector3& point) {
    return Lattice(table).ReadInteger(
        Coordinate(Round(point.x_)), Coordinate(Round(point.y_)), Coordinate(Round(point.z_)));
}

/**
 * @brief Sample an interleaved vector volume at a fractional location.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest or one for linear.
 * @return Interpolated vector or zero for an unsupported mode.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector3 VolumeSampleV(Value table, const Vector3& point, Value mode) {
    return Sample<false, true>(Lattice(table), point, mode).second;
}

/**
 * @brief Sample the packed f32 field in index space.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest or one for linear. Other modes yield zero.
 * @return Interpolated scalar using the requested sampling mode.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value VolumeSampleF(Value table, const Vector3& point, Value mode) {
    return Sample<false>(Lattice(table), point, mode).first;
}

/**
 * @brief Sample the packed f32 field with its analytic gradient.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest or one for linear. Other modes yield zero.
 * @return Scalar and index-space gradient. Closest sampling yields zero gradient.
 * @throws std::logic_error For invalid graph operands or scope.
 */
VolumeSample VolumeSampleGradF(Value table, const Vector3& point, Value mode) {
    return Sample<true>(Lattice(table), point, mode);
}

/**
 * @brief Sample an external f32 field in index space.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest or one for linear. Other modes yield zero.
 * @param input Read-only f32 array in linear voxel order.
 * @param background Scalar value used outside the lattice or supplied array.
 * @param voxelAdjoint Optional atomic FP32 buffer matching the input length, cleared before
 * accumulation. Each reverse traversal adds to this buffer. Overlapping updates can round
 * differently across devices. Use a read-only table for differentiation.
 * @return Interpolated scalar using the requested sampling mode.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value VolumeSampleIndex(
    Value                table,
    const Vector3&       point,
    Value                mode,
    Value                input,
    Value                background,
    std::optional<Value> voxelAdjoint) {
    if (voxelAdjoint) {
        Detail::Recording::Current().RequireAdjoint(input, *voxelAdjoint);
    }
    return Sample<false>(Lattice(table, input, background), point, mode, voxelAdjoint).first;
}

/**
 * @brief Sample an external f32 field with its analytic gradient.
 * @param table Packed Volume::Words() table binding.
 * @param point Fractional index-space coordinates.
 * @param mode Unsigned zero for closest or one for linear. Other modes yield zero.
 * @param input Read-only f32 array in linear voxel order.
 * @param background Scalar value used outside the lattice or supplied array.
 * @param voxelAdjoint Optional atomic FP32 buffer matching the input length, cleared before
 * accumulation. Each reverse traversal adds to this buffer. Overlapping updates can round
 * differently across devices. Use a read-only table for differentiation.
 * @return Scalar and index-space gradient. Closest sampling yields zero gradient.
 * @throws std::logic_error For invalid graph operands or scope.
 */
VolumeSample VolumeSampleGradIndex(
    Value                table,
    const Vector3&       point,
    Value                mode,
    Value                input,
    Value                background,
    std::optional<Value> voxelAdjoint) {
    if (voxelAdjoint) {
        Detail::Recording::Current().RequireAdjoint(input, *voxelAdjoint);
    }
    return Sample<true>(Lattice(table, input, background), point, mode, voxelAdjoint);
}

/**
 * @brief Transform a position from index space to world space.
 * @param table Packed Volume::Words() table binding.
 * @param point Index-space position.
 * @return World-space position.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector3 VolumeIndexToWorld(Value table, const Vector3& point) {
    return MapCoordinates(table, point, false, false);
}

/**
 * @brief Transform a direction from index space to world space.
 * @param table Packed Volume::Words() table binding.
 * @param point Index-space direction.
 * @return World-space direction.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector3 VolumeIndexToWorldDir(Value table, const Vector3& point) {
    return MapCoordinates(table, point, false, true);
}

/**
 * @brief Transform a position from world space to index space.
 * @param table Packed Volume::Words() table binding.
 * @param point World-space position.
 * @return Index-space position.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector3 VolumeWorldToIndex(Value table, const Vector3& point) {
    return MapCoordinates(table, point, true, false);
}

/**
 * @brief Transform a direction from world space to index space.
 * @param table Packed Volume::Words() table binding.
 * @param point World-space direction.
 * @return Index-space direction.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Vector3 VolumeWorldToIndexDir(Value table, const Vector3& point) {
    return MapCoordinates(table, point, true, true);
}

/**
 * @brief Store one f32 voxel, skipping coordinates outside the lattice.
 * @param table Writable AtomicBuffer bound to Volume::MutableWords().
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @param value Scalar float expression.
 * @throws std::logic_error For an immutable binding or invalid graph operands.
 * @details A mismatched volume format leaves storage unchanged. Use a single
 * writer per voxel. The atomicity guarantee applies to each word separately.
 */
void VolumeStoreF(Value table, Value i, Value j, Value k, Value value) {
    Lattice(table).Store(i, j, k, Detail::VolumeLayout::kFloat, std::array{AsUInt(value)});
}

/**
 * @brief Store one signed i32 voxel, skipping coordinates outside the lattice.
 * @param table Writable AtomicBuffer bound to Volume::MutableWords().
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @param value Signed integer in two's complement u32 representation.
 * @throws std::logic_error For an immutable binding or invalid graph operands.
 * @details A mismatched volume format leaves storage unchanged. Use a single
 * writer per voxel. The atomicity guarantee applies to each word separately.
 */
void VolumeStoreI(Value table, Value i, Value j, Value k, Value value) {
    Lattice(table).Store(i, j, k, Detail::VolumeLayout::kInt, std::array{value});
}

/**
 * @brief Store one vec3f voxel, skipping coordinates outside the lattice.
 * @param table Writable AtomicBuffer bound to Volume::MutableWords().
 * @param i Unsigned word for the signed x coordinate.
 * @param j Unsigned word for the signed y coordinate.
 * @param k Unsigned word for the signed z coordinate.
 * @param value Three floating components in xyz order.
 * @throws std::logic_error For an immutable binding or invalid graph operands.
 * @details A mismatched volume format leaves storage unchanged. Use a single
 * writer per voxel. The atomicity guarantee applies to each word separately.
 */
void VolumeStoreV(Value table, Value i, Value j, Value k, const Vector3& value) {
    Lattice(table).Store(
        i,
        j,
        k,
        Detail::VolumeLayout::kVector,
        std::array{AsUInt(value.x_), AsUInt(value.y_), AsUInt(value.z_)});
}

}  // namespace XOS::Parallix
