/**
 * @file pipe-limits.cc
 * @brief Calculates straight pipe and hose limits from gauge-plane dimensions.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "tolerance.h"
#include "catalogue.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Threads::Detail {

namespace {
/**
 * @brief Computes ISO 228 G and ISO 7 Rp classes in micrometres.
 * @param t Resolved pipe dimensions.
 * @param grade Pipe class.
 * @return Metric diameter intervals.
 */
Limits IsoPipe(const Specification& t, Grade grade) noexcept {
    const auto n = std::llround(25.4 / t.pitch_);
    const auto d = std::llround(t.external_.x * 1000.), e = std::llround(t.external_.y * 1000.),
               k    = std::llround(t.external_.z * 1000.);
    const int turns = t.pipe_size_ >= 40 ? 6 : 5;
    auto      width = (turns * 25400 + 32 * n) / (64 * n);
    Limits    out{grade.side_};
    if (t.item_ == Item::BSPT_R) {
        out.pitch_ = {(e - width) / 1000., (e + width) / 1000.};
        out.minor_ = {(k - width) / 1000., (k + width) / 1000.};
        return out;
    }
    if (n == 28) {
        width = 107;
    }
    if (n == 19) {
        width = 125;
    }
    if (n == 11 && t.pipe_size_ > 32) {
        width = 217;
    }
    if (grade.side_ == Side::INTERNAL) {
        const int amount = n == 28 ? 282 : n == 19 ? 445 : n == 14 ? 541 : 640;
        out.major_[0]    = d / 1000.;
        out.pitch_       = {e / 1000., (e + width) / 1000.};
        out.minor_       = {k / 1000., (k + amount) / 1000.};
    } else {
        out.major_    = {(d - 2 * width) / 1000., d / 1000.};
        out.pitch_    = {(e - (grade.name_ == "A" ? width : 2 * width)) / 1000., e / 1000.};
        out.minor_[1] = k / 1000.;
    }
    return out;
}

/**
 * @brief Constructs nipple and coupling limits from the basic pipe sizes.
 * @param row Basic pipe size.
 * @param side Nipple or coupling.
 * @return Native inch limits for sizes up to two inches.
 */
std::optional<Limits> Hose(const Size& row, Side side) noexcept {
    const auto x = Extra(row);
    if (x[2] <= 0.) {
        return {};
    }
    const auto halves = std::llround(2. / row.pitch_);
    const int  width  = halves == 28 ? 70 : 85;
    const auto d = std::llround(10000. * row.major_), e = std::llround(10000. * x[0]),
               minor = std::llround(10000. * x[1]);
    const auto shift = std::llround(10000. * (x[3] - x[0]));
    const auto root  = Even(649519LL * 22, 900 * halves);
    if (side == Side::EXTERNAL) {
        return Limits{
            side,
            {   (d - 2 * width) / 10000.,     d / 10000.},
            {       (e - width) / 10000.,     e / 10000.},
            {(e - width - root) / 10000., minor / 10000.}
        };
    }
    const auto top = e + shift + width;
    return Limits{
        side,
        {    (d + shift) / 10000.,                (top + root) / 10000.},
        {    (e + shift) / 10000.,                         top / 10000.},
        {(minor + shift) / 10000., (minor + shift + 2 * width) / 10000.}
    };
}

/**
 * @brief Evaluates the NPSM pitch tolerance and root tables.
 * @param key Pipe size in sixteenths.
 * @param halves Twice the threads per inch.
 * @param base Pitch diameter in ten-thousandths.
 * @param side Requested thread side.
 * @return Inch limits for a listed NPSM size.
 */
std::optional<Limits>
Mechanical(int key, std::int64_t halves, std::int64_t base, Side side) noexcept {
    constexpr std::array<std::array<int, 4>, 15> inputs{
        {{2, 36, 47, 364},
         {4, 44, 58, 481},
         {6, 45, 59, 612},
         {8, 51, 67, 759},
         {12, 53, 69, 970},
         {16, 58, 76, 1211},
         {20, 60, 78, 1555},
         {24, 61, 79, 1794},
         {32, 62, 81, 2268},
         {40, 74, 98, 2727},
         {48, 76, 99, 3353},
         {56, 77, 100, 3848},
         {64, 77, 100, 4346},
         {80, 79, 105, 5408},
         {96, 81, 105, 6464}}
    };
    for (auto [size, a, b, high] : inputs) {
        if (key != size) {
            continue;
        }
        Limits out{side};
        if (side == Side::EXTERNAL) {
            const auto top   = base - Even(3 * a, 10);
            const auto major = Even(100 * top * halves + 2 * 649525, 1000 * halves);
            const auto tol   = Even(
                std::llround(RoundEven(.06 * std::pow(2. / halves, 2. / 3.), 1.e12) * 1.e12),
                1000000000);
            out.major_ = {(major - tol) / 1000., major / 1000.};
            out.pitch_ = {(top - a) / 10000., top / 10000.};
        } else {
            out.pitch_ = {base / 10000., (base + b) / 10000.};
            out.minor_ = {
                Even(100 * base * halves - 2 * 433005, 1000 * halves) / 1000., high / 1000.};
        }
        return out;
    }
    return {};
}
}

/**
 * @brief Calculates pipe thread size limits.
 * @param thread Resolved thread.
 * @param grade Class to calculate.
 * @return Native limits for a supported class.
 */
std::optional<Limits> PipeLimits(const Specification& thread, Grade grade) noexcept {
    Item  item{};
    auto* row = Lookup(thread.name_, item);
    if (thread.item_ == Item::BSPT_R || thread.item_ == Item::BSPP_G) {
        if (!(thread.pitch_ >= .1 && thread.pitch_ <= 10. && thread.major_ > 0. &&
              thread.major_ <= 1000.)) {
            return {};
        }
        for (double x : {thread.external_.x, thread.external_.y, thread.external_.z}) {
            if (!(x > 0. && x <= 1000.)) {
                return {};
            }
        }
        return IsoPipe(thread, grade);
    }
    if (!row || item != thread.item_) {
        return {};
    }
    if (item == Item::NPSH) {
        return Hose(*row, grade.side_);
    }
    const auto x      = Extra(*row);
    const int  key    = int(x[4]);
    const auto halves = std::llround(2. / row->pitch_), d = std::llround(x[3] * 10000.);
    auto       length = std::llround(x[2] * 10000.);
    if (item == Item::NPSL && (key == 2 || key == 4)) {
        length = key == 2 ? 1800 : 2000;
    }
    /* E1 in ten-thousandths, expressed over the common denominator 80 times half TPI. */
    const auto den = 80 * halves, base = (80 * d + 5 * length) * halves - 8 * d - 1760000;
    if (item == Item::NPSM) {
        return Mechanical(key, halves, Even(base, den), grade.side_);
    }
    const auto step = Even(12500, halves);
    Limits     out{grade.side_};
    if (grade.side_ == Side::EXTERNAL) {
        const auto top = Even(base + 400000, den);
        out.pitch_     = {Even(top * 20 - 3 * step, 20) / 10000., top / 10000.};
        out.major_[1]  = Even(100 * top * halves + 2 * 666025, 1000 * halves) / 1000.;
    } else {
        const auto low = (base + 500000 + den / 2) / den;
        out.pitch_     = {low / 10000., Even(low * 20 + 3 * step, 20) / 10000.};
        out.minor_[0]  = Even(100 * low * halves - 2 * 666025, 1000 * halves) / 1000.;
    }
    return out;
}

}
