/**
 * @file gaussian.cc
 * @brief Lower Gaussian functions to shared f32 arithmetic.
 */

#include "gaussian.h"

#include "guarded.h"
#include "kernel.h"
#include "../nodes/index.h"
#include "../nodes/scalar.h"

#include <array>
#include <numbers>

namespace XOS::Parallix::Detail {

namespace {
/*
 * Interpolate at Chebyshev nodes and convert to monomials on [-1,1].
 * The generator lives in benchmark/parallix/gaussian-coefficients.py.
 */
/**
 * @brief erf(x) / x in the variable 2*x*x - 1.
 */
constexpr std::array kErf{
    8.95221353200380074e-12,
    -2.04555280235658385e-10,
    4.11636025150641927e-09,
    -7.51146770193718429e-08,
    1.22338226243101995e-06,
    -1.75371698764473731e-05,
    2.17517156208705664e-04,
    -2.28548556106914370e-03,
    1.98524966889606913e-02,
    -1.40536089022720412e-01,
    9.65468738669867932e-01};

/**
 * @brief x * exp(x*x) * erfc(x) in the variable 2/x - 1.125.
 */
constexpr std::array kTail{
    -5.61240265523036780e-07, 4.00879166783302631e-07,  3.30306548452691074e-06,
    -4.16383231928639103e-06, -3.72478690726740740e-06, 7.86546845710074075e-06,
    -4.39993814028961737e-06, 9.21045182984437391e-06,  -1.92745260052690677e-05,
    1.11316224710507620e-05,  3.47112575750187821e-05,  -1.38681114898673674e-04,
    3.04801233267383326e-04,  -4.26533993895972404e-04, 1.03166540055983733e-04,
    1.58325243776122381e-03,  -5.86666561055623759e-03, 1.16978565979567167e-02,
    -4.19138859401895110e-03, -8.52494238619204980e-02, 5.00224992453716100e-01};
}  // namespace

/**
 * @brief Reduce a positive normal logarithm to a symmetric series.
 * @param x Positive normal f32 value.
 * @return Natural logarithm of x.
 * @throws std::logic_error For invalid operand types or scope.
 */
Value PositiveLog(Value x) {
    /*
     * Scale to [sqrt(1/2),sqrt(2)] so |z| < 0.172. Split ln(2) to keep
     * the leading product exact for all exponents in the binary32 range.
     */
    const auto bits     = AsUInt(x);
    const auto m        = AsFloat((bits & UInt(0x7fffffu)) | UInt(0x3f800000u));
    const auto upper    = std::numbers::sqrt2_v<float> < m;
    const auto exponent = Float(bits >> UInt(23)) - Select(upper, Constant(126), Constant(127));
    const auto reduced  = Select(upper, m * 0.5f, m);
    const auto z        = (reduced - 1.0f) / (reduced + 1.0f);
    const auto square   = z * z;
    auto       series   = Constant(1.0f / 11.0f);
    for (auto divisor : {9, 7, 5, 3, 1}) {
        series = 1.0f / divisor + square * series;
    }
    return exponent * 0.693115234375f + (exponent * 3.194618494548e-5f + 2.0f * z * series);
}

/**
 * @brief Evaluate erf and erfc together before rounding the small tail.
 * @param x Source scalar.
 * @return Error function followed by its complement.
 * @throws std::logic_error For invalid operand types or scope.
 */
std::array<Value, 2> ErrorFunctions(Value x) {
    using namespace Guarded;

    /*
     * Use the original significand for tiny inputs. Their cubic term is
     * negligible, but multiplying the original subnormal may flush it.
     */
    const auto raw = AsUInt(x), mag = raw & UInt(0x7fffffffu);
    const auto negative = UInt(0x7fffffffu) < raw;
    const auto a        = AsFloat(mag);
    const auto small = Local(Constant(0)), complement = Local(Constant(0));
    If(mag <= UInt(0x3f800000u), [&] {
        const Pair u{a, Constant(0)};
        const auto z           = Sum(Product(Product(u, u), Split(2)), Split(-1));
        const auto central     = Product(u, Series(z, kErf));
        const auto signedValue = Choose(negative, central, Negate(central));
        small.Set(central.high_);
        complement.Set(Sum(Split(1), signedValue).high_);
    });
    If(UInt(0x3f800000u) < mag, [&] {
        /*
         * Retain the square and the reciprocal residuals in the tail.
         * Multiplication precedes exponent restoration to preserve erfc
         * on devices without arithmetic on subnormal binary32 values.
         */
        const Pair u{Min(a, 10.5f), Constant(0)};
        const auto t      = Quotient(Split(1), u);
        const auto z      = Sum(Product(t, Split(2)), Split(-1.125));
        const auto weight = Product(t, Series(z, kTail));
        const auto tail   = WeightedExp(Negate(Product(u, u)), weight);
        small.Set(Sum(Split(1), Negate(tail)).high_);
        complement.Set(Select(negative, Sum(Split(2), Negate(tail)).high_, tail.high_));
    });
    /*
     * Encode the scaled linear term in units of the smallest subnormal.
     * Values just above the normal threshold use the same spacing.
     */
    const auto tiny     = mag < UInt(0x800000u);
    const auto units    = Float(Select(tiny, mag, UInt(0)));
    const auto slope    = Product({units, Constant(0)}, Split(2 * std::numbers::inv_sqrtpi));
    const auto distance = Select(tiny, RoundUnits(slope), AsUInt(small.Get()));
    const auto result   = distance | (raw & UInt(0x80000000u));
    const auto nan      = UInt(0x7f800000u) < mag;
    const auto quiet    = raw | UInt(0x400000u);
    return {
        AsFloat(Select(nan, quiet, result)), AsFloat(Select(nan, quiet, AsUInt(complement.Get())))};
}

}  // namespace XOS::Parallix::Detail
