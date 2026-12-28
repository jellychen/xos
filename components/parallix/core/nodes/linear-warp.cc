/**
 * @file linear-warp.cc
 * @brief Resolve overloads on shaped numeric values before entering the flat Warp adapters.
 */

#include "linear-access.h"

#include "element.h"
#include "float16-access.h"
#include "float64-access.h"
#include "index.h"
#include "integer-access.h"
#include "linear.h"
#include "noise.h"
#include "rigid-access.h"
#include "scalar.h"
#include "texture.h"
#include "volume.h"
#include "../ir/recording.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace XOS::Parallix::Detail {

namespace {
/**
 * @brief Construct a vector or matrix from an optional dimension tuple and scalar operands.
 * @param matrix Select a rectangular matrix instead of a vector.
 * @param args Borrowed handles starting with an optional Dimensions argument.
 * @return A checked aggregate retaining its rank even for a single element.
 * @throws std::logic_error For an invalid rank, component count, type or scope.
 */
Value Construct(bool matrix, std::span<const Value> args) {
    auto& recording = Recording::Current();
    if (args.empty()) {
        throw std::invalid_argument("A linear constructor requires values or dimensions");
    }

    /*
     * Explicit dimensions support zero initialization and scalar broadcast.
     * Validate before allocating the backing list or converting signed extents.
     */
    if (recording.Holds<ArrayShape>(args.front())) {
        const auto shape = recording.Recall<ArrayShape>(args.front());
        if (shape.size() != (matrix ? 2u : 1u) ||
            std::ranges::any_of(shape, [](int size) { return size <= 0; })) {
            throw std::invalid_argument("Invalid vector or matrix dimensions");
        }
        const std::size_t rows = shape[0], columns = matrix ? shape[1] : 0;
        const auto        count = LinearCount(rows, matrix ? columns : 1);
        args                    = args.subspan(1);
        if (args.size() <= 1) {
            const auto fill = args.empty() ? Constant(0) : args.front();
            return PackLinear(rows, columns, std::vector<Value>(count, fill));
        }
        if (args.size() != count) {
            throw std::invalid_argument("Wrong number of linear constructor components");
        }
        return PackLinear(rows, columns, {args.begin(), args.end()});
    }

    /*
     * A copy preserves its original shape. A flat list can only infer a
     * square matrix. Rectangular lists require an explicit dimension tuple.
     */
    if (args.size() == 1 && IsLinear(args.front())) {
        const auto data = ReadLinear(args.front());
        if (data->kind_ != LinearKind::PLAIN || matrix != (data->columns_ != 0)) {
            throw std::invalid_argument("Linear copy requires the same rank");
        }
        return args.front();
    }
    if (!matrix) {
        return Vec(args);
    }
    (void)LinearCount(args.size(), 1);
    std::size_t order = 1;
    while (order * order < args.size()) {
        ++order;
    }
    return Mat(order, order, args);
}

/**
 * @brief Fold a floating classification across all elements of a linear value.
 * @param name One of isfinite, isinf or isnan.
 * @param value Vector or matrix in the current scope.
 * @return All lanes finite or any matching exceptional component.
 * @throws std::logic_error For a mismatched or expired value.
 */
Value Classify(std::string_view name, Value value) {
    /*
     * A u32 accumulator avoids depending on backend boolean storage.
     */
    const auto data = ReadLinear(value);
    const auto zero = UInt(0), one = UInt(1);
    auto       any = zero;
    for (auto x : data->elements_) {
        if (name == "isfinite") {
            any = Select(IsFinite(x), any, one);
        } else {
            any = Select(name == "isnan" ? IsNan(x) : IsInf(x), one, any);
        }
    }
    return name == "isfinite" ? any < one : zero < any;
}
}

/**
 * @brief Resolve shaped Warp calls without treating array or query handles as vectors.
 * @param name Unqualified Warp name.
 * @param args Borrowed arguments in call order.
 * @return A scalar or shaped result, or no result for a flat adapter.
 * @throws std::logic_error For invalid constructors, scope, operand types or arity.
 */
std::optional<Value> TryLinear(std::string_view name, std::span<const Value> args) {
    /*
     * Keep packed UV and UVW coordinates intact until the texture
     * routine validates its actual dimensionality and channel count.
     */
    if (name == "texture_sample" && args.size() >= 2 && IsLinear(args[1])) {
        const auto point = ReadLinear(args[1]);
        if (args.size() > 3 || point->columns_ || (point->rows_ != 2 && point->rows_ != 3)) {
            throw std::invalid_argument("Expected UV or UVW and an optional LOD");
        }
        const auto values = TextureSample(
            args.front(),
            point->elements_,
            args.size() == 3 ? std::optional{args[2]} : std::nullopt);
        return values.size() == 1 ? values.front() : Vec(values);
    }

    /*
     * Volume transforms accept a vec3 or three flat coordinates. Resolve
     * both precisions here before the legacy FP32 component adapter.
     */
    if (name == "volume_index_to_world" || name == "volume_world_to_index" ||
        name == "volume_index_to_world_dir" || name == "volume_world_to_index_dir") {
        if (args.size() != 2 && args.size() != 4) {
            throw std::invalid_argument("Expected a volume and three coordinates");
        }
        const auto input = args.size() == 2 ? args[1] : Vec(args.subspan(1));
        const auto shape = ReadLinear(input);
        if (shape->rows_ != 3 || shape->columns_ ||
            (!IsFloat64(input[0]) && Recording::Current().Resolve(input[0]).type_ != "f32")) {
            throw std::invalid_argument("Expected a vec3f or vec3d coordinate");
        }
        const Vector3 point{input[0], input[1], input[2]};
        const auto    result =
            name == "volume_index_to_world"       ? VolumeIndexToWorld(args[0], point)
            : name == "volume_index_to_world_dir" ? VolumeIndexToWorldDir(args[0], point)
            : name == "volume_world_to_index"     ? VolumeWorldToIndex(args[0], point)
                                                  : VolumeWorldToIndexDir(args[0], point);
        return Vec({result.x_, result.y_, result.z_});
    }
    if (const auto spatial = TrySpatial(name, args)) {
        return spatial;
    }
    if (const auto rigid = TryRigid(name, args)) {
        return rigid;
    }
    if (name == "vector" || name == "matrix") {
        return Construct(name == "matrix", args);
    }
    if (name == "identity" && args.size() == 1) {
        const auto& dim = Recording::Current().Resolve(args.front());
        if (dim.op_ != Op::UINT) {
            throw std::invalid_argument("Identity requires a static unsigned dimension");
        }
        return Identity(dim.data_);
    }
    if (!std::ranges::any_of(args, IsLinear)) {
        return std::nullopt;
    }

    /*
     * Preserve vector arguments in the Warp form. The flat adapter below
     * handles calls that already expanded their position into scalars.
     */
    if (args.size() >= 2 && IsLinear(args[1])) {
        if (name == "pnoise") {
            return PNoise(args[0], args[1], args.subspan(2));
        }
        if (name == "noise" && args.size() == 2) {
            return Noise(args[0], args[1]);
        }
        if (name == "curlnoise" && args.size() <= 5) {
            const auto octaves    = args.size() > 2 ? args[2] : UInt(1);
            const auto lacunarity = args.size() > 3 ? args[3] : Constant(2);
            const auto gain       = args.size() > 4 ? args[4] : Constant(0.5f);
            return CurlNoise(args[0], args[1], octaves, lacunarity, gain);
        }
    }

    /*
     * Use the regular quotient on portable devices. Only the shaped
     * scalar broadcasts have an approximate division overload.
     */
    if (name == "div_approx" && args.size() == 2 && IsLinear(args[0]) != IsLinear(args[1])) {
        const auto shape = ReadLinear(IsLinear(args[0]) ? args[0] : args[1]);
        if (IsInteger(shape->elements_.front())) {
            throw std::invalid_argument("Approximate division requires floating operands");
        }
        return args[0] / args[1];
    }
    if (name == "matrix_from_rows") {
        return MatrixFromRows(args);
    }
    if (name == "matrix_from_cols") {
        return MatrixFromColumns(args);
    }

    /*
     * The norm family accepts a default delta. Validate the explicit
     * scalar first so a matrix contraction cannot stand in for scaling.
     */
    const auto a = args.front();
    if ((args.size() == 1 || args.size() == 2) &&
        (name == "norm_huber" || name == "norm_pseudo_huber" || name == "smooth_normalize")) {
        const auto delta = args.size() == 1 ? Constant(1) : args[1];
        if (Recording::Current().Resolve(delta).type_ != "f32") {
            throw std::invalid_argument("Expected an f32 delta");
        }
        if (name == "norm_huber") {
            return NormHuber(a, delta);
        }
        return name == "norm_pseudo_huber" ? NormPseudoHuber(a, delta) : SmoothNormalize(a, delta);
    }
    if (args.size() == 1) {
        if (name == "pos") {
            (void)ReadLinear(a);
            return a;
        }
        if (name == "len") {
            return Extent(a, 0);
        }
        if (name == "sign") {
            auto elements = Components(a);
            if (ReadLinear(a)->columns_) {
                throw std::invalid_argument("Expected a vector for sign");
            }
            std::ranges::transform(elements, elements.begin(), Sign);
            return Vec(elements);
        }
        if (name == "isfinite" || name == "isinf" || name == "isnan") {
            return Classify(name, a);
        }
        if (name == "length" || name == "norm_l2") {
            return Length(a);
        }
        if (name == "inverse" || name == "inverse_approx") {
            return Inverse(a);
        }
        if (name == "min") {
            return Min(a);
        }
        if (name == "max") {
            return Max(a);
        }
        if (name == "argmin") {
            return ArgMin(a);
        }
        if (name == "argmax") {
            return ArgMax(a);
        }
        if (name == "skew") {
            return Skew(a);
        }
        if (name == "length_sq") {
            return LengthSquared(a);
        }
        if (name == "norm_l1") {
            return NormL1(a);
        }
        if (name == "normalize") {
            return Normalize(a);
        }
        if (name == "diag") {
            return Diag(a);
        }
        if (name == "get_diag") {
            return GetDiag(a);
        }
        if (name == "transpose") {
            return Transpose(a);
        }
        if (name == "trace") {
            return Trace(a);
        }
        if (name == "determinant") {
            return Determinant(a);
        }
    }
    if (args.size() == 2) {
        const auto b = args[1];
        if (name == "div_approx") {
            return a / b;
        }
        if (name == "cw_div") {
            return CwDiv(a, b);
        }
        if (name == "cw_mul") {
            return CwMul(a, b);
        }
        if (name == "cross") {
            return Cross(a, b);
        }
        if (name == "dot") {
            return Dot(a, b);
        }
        if (name == "ddot") {
            return DDot(a, b);
        }
        if (name == "outer") {
            return Outer(a, b);
        }
    }
    if (args.size() == 3 && name == "lerp") {
        const auto data = ReadLinear(a);
        const auto b = args[1], t = args[2];
        const auto weight = FloatLike(data->elements_.front(), 1) - t;
        const auto result = a * weight + b * t;
        if (data->kind_ != LinearKind::PLAIN) {
            return result;
        }

        /*
         * The interpolation parameter contracts both endpoints before
         * subtraction. Matrix lerp uses fused DDot even though scaling does not.
         */
        return Recording::Current().WithPullbacks(std::array{a, b, t}, result, [=](Value seed) {
            const auto product =
                data->columns_ ? DDot(b, seed) - DDot(a, seed) : Dot(b, seed) - Dot(a, seed);
            return std::vector<Value>{seed * weight, seed * t, product};
        });
    }

    /*
     * Ordinary operators such as add and neg already use the shared
     * checked Emit path. Their flat arity is also the shaped arity.
     */
    return std::nullopt;
}

}  // namespace XOS::Parallix::Detail
