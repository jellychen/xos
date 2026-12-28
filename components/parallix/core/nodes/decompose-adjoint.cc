/**
 * @file decompose-adjoint.cc
 * @brief Record joint factor derivatives without differentiating the mutable Jacobi state.
 */

#include "decompose.h"

#include "decompose-forward.h"
#include "float16-access.h"
#include "float64-access.h"
#include "index.h"
#include "integer-access.h"
#include "linear-access.h"
#include "linear.h"
#include "scalar.h"
#include "../ir/recording.h"

#include <functional>
#include <vector>

namespace XOS::Parallix {
namespace {

using Detail::FloatLike;
using Detail::NativeNegate;

/**
 * @brief Check input shape and precision before starting a decomposition.
 * @param a Matrix handle from the current graph.
 * @param side Required row and column count.
 * @throws std::invalid_argument For non-floating or incorrectly shaped inputs.
 * @throws std::logic_error For invalid handles.
 */
void CheckSquare(Value a, unsigned side) {
    const auto matrix = Detail::ReadLinear(a);
    if (matrix->rows_ != side || matrix->columns_ != side ||
        Detail::IsInteger(matrix->elements_.front())) {
        throw std::invalid_argument("Expected a floating square matrix of the requested size");
    }
}

/**
 * @brief Collect a fixed three by three matrix without changing its scalar handles.
 * @param a Row-major components.
 * @return A matrix expression preserving component precision.
 * @throws std::logic_error For incompatible components.
 */
Value Pack(const Matrix3& a) {
    return Mat({
        {a.x_.x_, a.x_.y_, a.x_.z_},
        {a.y_.x_, a.y_.y_, a.y_.z_},
        {a.z_.x_, a.z_.y_, a.z_.z_}
    });
}

/**
 * @brief Recover a fixed matrix from a checked graph matrix.
 * @param a Three rows of three components.
 * @return Row-major scalar handles.
 * @throws std::logic_error For invalid matrix handles.
 */
Matrix3 MatrixOf(Value a) {
    const auto row = [](Value v) { return Vector3{v[0], v[1], v[2]}; };
    return {row(a[0]), row(a[1]), row(a[2])};
}

/**
 * @brief Reconstruct a square factor from a joint output or cotangent.
 * @param values Packed vector.
 * @param offset First coordinate.
 * @param n Side length.
 * @return Matrix view of the original handles.
 * @throws std::logic_error For invalid handles.
 */
Value Square(Value values, unsigned offset, unsigned n) {
    const auto data = Detail::ReadLinear(values);
    return Mat(n, n, std::span(data->elements_).subspan(offset, n * n));
}

/**
 * @brief Give all factor coordinates one reverse rule, including unused factors.
 * @param a Original input matrix.
 * @param parts Factors in return order.
 * @param derivative Analytic rule mapping all output weights to one input matrix.
 * @return Combined vector with a single pullback.
 * @throws std::logic_error For incompatible scopes or precisions.
 */
Value Joint(Value a, std::initializer_list<Value> parts, std::function<Value(Value)> derivative) {
    std::vector<Value> components;
    for (const auto part : parts) {
        const auto block = Detail::ReadLinear(part);
        components.insert(components.end(), block->elements_.begin(), block->elements_.end());
    }
    /*
     * Binary32 needs fresh adjacent outputs. Packed precisions get their
     * own adjacent words in the recorder. Preserve signs and NaN payloads.
     */
    if (!Detail::IsBinary16(components[0]) && !Detail::IsFloat64(components[0])) {
        for (auto& x : components) {
            x = AsUInt(x);
        }
        for (auto& x : components) {
            x = AsFloat(x);
        }
    }
    return Detail::Recording::Current().WithPullback(a, Vec(components), std::move(derivative));
}

/**
 * @brief Construct the skew matrix from its strict upper triangle.
 * @param a Entry at (0,1).
 * @param b Entry at (0,2).
 * @param c Entry at (1,2).
 * @return Antisymmetric three by three matrix.
 * @throws std::logic_error On incompatible scalar handles.
 */
Value SkewWeights(Value a, Value b, Value c) {
    const auto zero = FloatLike(a, 0);
    return Mat({
        {           zero,               a,    b},
        {NativeNegate(a),            zero,    c},
        {NativeNegate(b), NativeNegate(c), zero}
    });
}

/**
 * @brief Contract the eigenvectors and eigenvalues with their incoming weights.
 * @param q Orthogonal eigenbasis.
 * @param d Eigenvalues in basis order.
 * @param seed Joint basis and diagonal weights.
 * @return Unconstrained input matrix derivative.
 * @throws std::logic_error On incompatible graph operands.
 */
Value EigenGradient(Value q, Value d, Value seed) {
    const auto dq = Square(seed, 0, 3), diagonal = Diag(Vec({seed[9], seed[10], seed[11]}));
    const auto zero = FloatLike(d[0], 0), one = FloatLike(d[0], 1);
    const auto epsilon = Detail::IsFloat64(d[0]) ? Float64(1e-6) : FloatLike(d[0], 1e-6f);
    /*
     * Eigenvalues alone need no reciprocal gaps. With eigenvector
     * weights, clamp small nonzero gaps but retain exact degeneracies.
     */
    auto active = zero;
    for (unsigned i = 0; i < 9; ++i) {
        active = Select(Abs(seed[i]) <= zero, active, one);
    }
    const auto gap = [&](Value x) {
        const auto finiteGap =
            Select(x < zero, Min(x, NativeNegate(epsilon)), Select(zero < x, Max(x, epsilon), x));
        return one / Select(zero < active, finiteGap, one);
    };
    const auto f     = SkewWeights(gap(d[1] - d[0]), gap(d[2] - d[0]), gap(d[2] - d[1]));
    const auto qt    = Transpose(q);
    const auto inner = diagonal + CwMul(f, qt * dq);
    return q * (Select(zero < active, inner, diagonal) * qt);
}

/**
 * @brief Compute the planar SVD derivative with separate rotation modes.
 * @param u Left basis.
 * @param d Singular values.
 * @param v Right basis.
 * @param seed Joint U, singular value and V cotangents.
 * @return Matrix cotangent in working precision.
 * @throws std::logic_error On incompatible graph operands.
 */
Value PlanarGradient(Value u, Value d, Value v, Value seed) {
    const auto weight = [&](Value basis, unsigned start) {
        const auto m = Transpose(basis) * Square(seed, start, 2);
        return 0.5 * (m[0][1] - m[1][0]);
    };
    const auto left = weight(u, 0), right = weight(v, 6);
    const auto mean = 0.5 * d[0] + 0.5 * d[1], delta = d[0] - d[1];
    const auto zero = FloatLike(mean, 0), one = FloatLike(mean, 1);
    const auto eps = Detail::IsFloat64(mean) ? Float64(1e-12) : Constant(1e-6f);
    /*
     * Only the symmetric term vanishes at repeated nonzero singular
     * values. Guard the denominators even on eagerly evaluated devices.
     */
    const auto rotate = zero < mean, separate = 2.0 * eps * mean < delta;
    const auto spin = Select(rotate, 0.5 * (left - right) / Select(rotate, mean, one), zero);
    const auto turn =
        Select(separate, NativeNegate(left + right) / Select(separate, delta, one), zero);
    const auto local = Mat({
        {    seed[4], spin + turn},
        {turn - spin,     seed[5]}
    });
    return u * (local * Transpose(v));
}

/**
 * @brief Compute the signed spatial SVD derivative in the original contraction order.
 * @param u Left basis.
 * @param d Signed singular values.
 * @param v Right basis.
 * @param seed Joint U, signed singular value and V cotangents.
 * @return Input matrix derivative.
 * @throws std::logic_error On incompatible graph operands.
 */
Value SpatialGradient(Value u, Value d, Value v, Value seed) {
    const auto one   = FloatLike(d[0], 1);
    const auto bound = Detail::IsFloat64(d[0]) ? Float64(-1e-12) : FloatLike(d[0], -1e-6f);
    const auto x = d[0] * d[0], y = d[1] * d[1], z = d[2] * d[2];
    const auto f =
        SkewWeights(one / Min(y - x, bound), one / Min(z - x, bound), one / Min(z - y, bound));
    const auto skew = [&](Value basis, Value adjoint) {
        const auto product = Transpose(basis) * adjoint;
        return CwMul(f, product - Transpose(product));
    };
    const auto vt = Transpose(v), s = Diag(d);
    const auto left     = (u * (skew(u, Square(seed, 0, 3)) * s)) * vt;
    const auto right    = u * (s * (skew(v, Square(seed, 12, 3)) * vt));
    const auto diagonal = u * (Diag(Vec({seed[9], seed[10], seed[11]})) * vt);
    return left + right + diagonal;
}

}  // namespace

/**
 * @brief Factor a typed square matrix into orthogonal and triangular factors.
 * @param a Three by three floating matrix.
 * @return Q and R in the input precision.
 * @throws std::logic_error For invalid operands or scope.
 */
std::pair<Value, Value> Qr3(Value a) {
    CheckSquare(a, 3);
    const auto [basis, triangle] = Detail::ForwardQr3(MatrixOf(a));
    const auto q = Pack(basis), r = Pack(triangle);
    const auto result = Joint(a, {q, r}, [=](Value g) {
        const auto dq = Square(g, 0, 3), dr = Square(g, 9, 3);
        const auto m    = r * Transpose(dr) - Transpose(dq) * q;
        const auto copy = Mat({
            {m[0][0], m[1][0], m[2][0]},
            {m[1][0], m[1][1], m[2][1]},
            {m[2][0], m[2][1], m[2][2]}
        });
        return (dq + q * copy) * Inverse(Transpose(r));
    });
    return {Square(result, 0, 3), Square(result, 9, 3)};
}

/**
 * @brief Diagonalize a typed symmetric matrix.
 * @param a Three by three floating matrix.
 * @return Matrix of eigenvectors and vector of eigenvalues.
 * @throws std::logic_error For invalid operands or scope.
 */
std::pair<Value, Value> Eig3(Value a) {
    CheckSquare(a, 3);
    const auto [basis, values] = Detail::ForwardEig3(MatrixOf(a));
    const auto q = Pack(basis), d = Vec({values.x_, values.y_, values.z_});
    const auto result = Joint(a, {q, d}, [=](Value g) { return EigenGradient(q, d, g); });
    return {Square(result, 0, 3), Vec({result[9], result[10], result[11]})};
}

/**
 * @brief Compute a typed planar SVD with full single precision work for half inputs.
 * @param a Two by two floating matrix.
 * @return Left basis, singular values and right basis.
 * @throws std::logic_error For invalid operands or scope.
 */
std::tuple<Value, Value, Value> Svd2(Value a) {
    CheckSquare(a, 2);
    const bool    half   = Detail::IsBinary16(a[0][0]);
    const auto    extend = [&](Value x) { return half ? Float(x) : x; };
    const Matrix2 source{
        {{extend(a[0][0]), extend(a[0][1])}, {extend(a[1][0]), extend(a[1][1])}}
    };
    const auto [left, values, right] = Detail::ForwardSvd2(source);
    const auto pack                  = [](const Matrix2& block) {
        return Mat({
            {block[0][0], block[0][1]},
            {block[1][0], block[1][1]}
        });
    };
    const auto u = pack(left), d = Vec({values.x_, values.y_}), v = pack(right);
    const auto result =
        Joint(pack(source), {u, d, v}, [=](Value g) { return PlanarGradient(u, d, v, g); });
    const auto at = [&](unsigned i) { return half ? Float16(result[i]) : result[i]; };
    return {
        Mat({{at(0), at(1)}, {at(2), at(3)}}
        ),
        Vec({         at(4),          at(5)}
        ),
        Mat({{at(6), at(7)}, {at(8), at(9)}}
        )
    };
}

/**
 * @brief Compute a typed signed spatial SVD.
 * @param a Three by three floating matrix.
 * @return Left basis, signed singular values and right basis.
 * @throws std::logic_error For invalid operands or scope.
 */
std::tuple<Value, Value, Value> Svd3(Value a) {
    CheckSquare(a, 3);
    const auto [left, values, right] = Detail::ForwardSvd3(MatrixOf(a));
    const auto u = Pack(left), d = Vec({values.x_, values.y_, values.z_}), v = Pack(right);
    const auto result = Joint(a, {u, d, v}, [=](Value g) { return SpatialGradient(u, d, v, g); });
    return {Square(result, 0, 3), Vec({result[9], result[10], result[11]}), Square(result, 12, 3)};
}

/**
 * @brief Decompose a real 3 by 3 matrix with three Givens rotations.
 * @param matrix Row-major floating input.
 * @return Q and R such that Q R approximates the input. The final diagonal may be negative.
 * @throws std::logic_error For invalid graph operands.
 */
QrFactors Qr3(const Matrix3& matrix) {
    const auto [q, r] = Qr3(Pack(matrix));
    return {MatrixOf(q), MatrixOf(r)};
}

/**
 * @brief Write Qr3 factors to distinct graph handles.
 * @param a Input matrix.
 * @param q Orthogonal basis.
 * @param r Triangular factor.
 * @throws std::logic_error For invalid operands or scope.
 */
void Qr3(Value a, Value& q, Value& r) {
    std::tie(q, r) = Qr3(a);
}

/**
 * @brief Compute the eigensystem of a real symmetric 3 by 3 matrix.
 * @param matrix Symmetric row-major floating input.
 * @return Eigenvectors as columns and corresponding unsorted eigenvalues.
 * @throws std::logic_error For invalid graph operands.
 */
EigenFactors Eig3(const Matrix3& matrix) {
    const auto [q, d] = Eig3(Pack(matrix));
    return {
        MatrixOf(q), Vector3{d[0], d[1], d[2]}
    };
}

/**
 * @brief Write Eig3 factors to distinct graph handles.
 * @param a Input matrix.
 * @param q Orthogonal basis.
 * @param d Eigenvalues.
 * @throws std::logic_error For invalid operands or scope.
 */
void Eig3(Value a, Value& q, Value& d) {
    std::tie(q, d) = Eig3(a);
}

/**
 * @brief Compute the singular value decomposition of a real 2 by 2 matrix.
 * @param matrix Row-major floating input.
 * @return U, two nonnegative singular values in descending order, and V.
 * @throws std::logic_error For invalid graph operands.
 */
Svd2Factors Svd2(const Matrix2& matrix) {
    const auto [u, d, v] = Svd2(Mat({
        {matrix[0][0], matrix[0][1]},
        {matrix[1][0], matrix[1][1]}
    }));
    const auto unpack    = [](Value m) {
        return Matrix2{
            {{m[0][0], m[0][1]}, {m[1][0], m[1][1]}}
        };
    };
    return {
        unpack(u), Vector2{d[0], d[1]},
         unpack(v)
    };
}

/**
 * @brief Write Svd2 factors to distinct graph handles.
 * @param a Input matrix.
 * @param u Left basis.
 * @param sigma Singular values.
 * @param v Right basis.
 * @throws std::logic_error For invalid operands or scope.
 */
void Svd2(Value a, Value& u, Value& sigma, Value& v) {
    std::tie(u, sigma, v) = Svd2(a);
}

/**
 * @brief Compute a signed singular value decomposition of a real 3 by 3 matrix.
 * @param matrix Row-major floating input.
 * @return U, signed singular values in descending magnitude, and V, with A approximately U diag(s)
 * V transpose.
 * @throws std::logic_error For invalid graph operands.
 */
Svd3Factors Svd3(const Matrix3& matrix) {
    const auto [u, d, v] = Svd3(Pack(matrix));
    return {
        MatrixOf(u), Vector3{d[0], d[1], d[2]},
         MatrixOf(v)
    };
}

/**
 * @brief Write Svd3 factors to distinct graph handles.
 * @param a Input matrix.
 * @param u Left basis.
 * @param sigma Singular values.
 * @param v Right basis.
 * @throws std::logic_error For invalid operands or scope.
 */
void Svd3(Value a, Value& u, Value& sigma, Value& v) {
    std::tie(u, sigma, v) = Svd3(a);
}

}  // namespace XOS::Parallix
