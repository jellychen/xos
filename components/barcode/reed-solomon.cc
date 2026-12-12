/**
 * @file reed-solomon.cc
 * @brief Implements QR error correction using syndromes and Berlekamp–Massey.
 */

#include "qr-support.h"

#if XOS_BARCODE_HAS_QR
#include "reed-solomon.h"

#include <algorithm>
#include <array>

namespace XOS::Barcode::Detail {
namespace {

/**
 * @brief Maximum parity symbols and maximum correctable errors in one QR block.
 */
constexpr int kParity    = 30;
constexpr int kMaxErrors = kParity / 2;

/**
 * @brief Immutable logarithm and exponent tables for the QR field polynomial 0x11d.
 */
struct Field {
    /**
     * @brief Inverse exponent lookup and doubled exponent table for multiplication without modulo.
     */
    std::array<std::uint8_t, 256> log_{};
    std::array<std::uint8_t, 510> exp_{};

    /**
     * @brief Generates the field by repeated multiplication by two.
     */
    constexpr Field() noexcept {
        unsigned term = 1;
        for (int i = 0; i < 255; ++i) {
            exp_[i] = exp_[i + 255] = static_cast<std::uint8_t>(term);
            log_[term]              = static_cast<std::uint8_t>(i);
            term <<= 1;
            if (term & 256) {
                term ^= 0x11d;
            }
        }
    }
};

/**
 * @brief QR generation field, shared read-only across scans.
 */
constexpr Field kField;

/**
 * @brief Multiplies two field elements.
 * @param a First factor.
 * @param b Second factor.
 * @return Product in GF(256).
 */
std::uint8_t Multiply(std::uint8_t a, std::uint8_t b) noexcept {
    return a == 0 || b == 0 ? 0 : kField.exp_[kField.log_[a] + kField.log_[b]];
}

/**
 * @brief Takes the multiplicative inverse of a nonzero field element.
 * @param value Nonzero element.
 * @return Multiplicative inverse in GF(256).
 */
std::uint8_t Inverse(std::uint8_t value) noexcept {
    return kField.exp_[255 - kField.log_[value]];
}

/**
 * @brief Calculates the syndromes from successive roots of the generator polynomial.
 * @param block Received or repaired symbols in transmission order.
 * @param syndromes Output values at alpha^0 through alpha^(parity-1).
 * @return True if every syndrome is zero.
 */
bool CalculateSyndromes(
    std::span<const std::uint8_t> block,
    std::span<std::uint8_t>       syndromes) noexcept {
    // The first root is one, so its evaluation is just the XOR of the whole block.
    std::uint8_t first = 0;
    for (auto symbol : block) {
        first ^= symbol;
    }
    syndromes[0]     = first;
    unsigned nonzero = first;
    for (std::size_t i = 1; i < syndromes.size(); ++i) {
        std::uint8_t value = 0;
        for (auto symbol : block) {
            value = value == 0 ? symbol : kField.exp_[kField.log_[value] + i] ^ symbol;
        }
        syndromes[i] = value;
        nonzero |= value;
    }
    return nonzero == 0;
}

/**
 * @brief Finds the shortest recurrence for the syndromes.
 * @param syndromes Values obtained by evaluating the received polynomial.
 * @param locator Coefficients of the error locator, in ascending degree order.
 * @return The locator degree, equal to the number of errors for a correctable block.
 */
int FindLocator(
    std::span<const std::uint8_t>          syndromes,
    std::array<std::uint8_t, kParity + 1>& locator) noexcept {
    // Keep the last recurrence that increased the degree and its nonzero discrepancy.
    std::array<std::uint8_t, kParity + 1> previous{};
    previous[0] = locator[0] = 1;
    int          degree      = 0;
    int          gap         = 1;
    std::uint8_t scale       = 1;
    for (int i = 0; i < static_cast<int>(syndromes.size()); ++i) {
        auto discrepancy = syndromes[i];
        for (int j = 1; j <= degree; ++j) {
            discrepancy ^= Multiply(locator[j], syndromes[i - j]);
        }
        if (discrepancy == 0) {
            ++gap;
            continue;
        }
        const auto current = locator;
        const auto factor  = Multiply(discrepancy, Inverse(scale));
        for (int j = 0; j + gap <= kParity; ++j) {
            locator[j + gap] ^= Multiply(factor, previous[j]);
        }
        if (2 * degree <= i) {
            degree   = i + 1 - degree;
            previous = current;
            scale    = discrepancy;
            gap      = 1;
        } else {
            ++gap;
        }
    }
    return degree;
}

/**
 * @brief Solves for the error magnitudes using the known error positions.
 * @param syndromes First errorCount syndromes of the received block.
 * @param powers Field exponents corresponding to the affected positions.
 * @param magnitudes Output corrections in the same order as powers.
 * @return True if the coefficient matrix can be solved.
 */
bool SolveMagnitudes(
    std::span<const std::uint8_t> syndromes,
    std::span<const int>          powers,
    std::span<std::uint8_t>       magnitudes) noexcept {
    const auto count = powers.size();
    // The coefficients form a Vandermonde matrix. Include the syndrome as the final column.
    std::array<std::array<std::uint8_t, kMaxErrors + 1>, kMaxErrors> matrix{};
    for (std::size_t row = 0; row < count; ++row) {
        for (std::size_t col = 0; col < count; ++col) {
            matrix[row][col] = kField.exp_[row * powers[col] % 255];
        }
        matrix[row][count] = syndromes[row];
    }
    for (std::size_t col = 0; col < count; ++col) {
        auto pivot = col;
        while (pivot < count && matrix[pivot][col] == 0) {
            ++pivot;
        }
        if (pivot == count) {
            return false;
        }
        std::swap(matrix[pivot], matrix[col]);
        const auto inverse = Inverse(matrix[col][col]);
        for (std::size_t j = col; j <= count; ++j) {
            matrix[col][j] = Multiply(matrix[col][j], inverse);
        }
        for (std::size_t row = 0; row < count; ++row) {
            if (row == col) {
                continue;
            }
            const auto factor = matrix[row][col];
            for (std::size_t j = col; j <= count; ++j) {
                matrix[row][j] ^= Multiply(factor, matrix[col][j]);
            }
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        magnitudes[i] = matrix[i][count];
    }
    return true;
}

}  // namespace

/**
 * @brief Verifies a clean block quickly and corrects a damaged block when possible.
 * @param block Received symbols in transmission order.
 * @param parity Number of parity symbols.
 * @return True when all syndromes vanish after processing.
 */
bool CorrectQrBlock(std::span<std::uint8_t> block, int parity) noexcept {
    std::array<std::uint8_t, kParity> storage{};
    auto                              syndromes = std::span(storage).first(parity);
    if (CalculateSyndromes(block, syndromes)) {
        return true;
    }

    // Locate errors by evaluating the locator at the inverse of each symbol's field position.
    std::array<std::uint8_t, kParity + 1> locator{};
    const int                             degree = FindLocator(syndromes, locator);
    if (degree == 0 || degree > parity / 2) {
        return false;
    }
    std::array<int, kMaxErrors> powers{};
    int                         found = 0;
    for (int power = 0; power < static_cast<int>(block.size()) && found < degree; ++power) {
        const auto root  = kField.exp_[255 - power];
        auto       value = locator[degree];
        for (int j = degree - 1; j >= 0; --j) {
            value = Multiply(value, root) ^ locator[j];
        }
        if (value == 0) {
            powers[found++] = power;
        }
    }
    std::array<std::uint8_t, kMaxErrors> magnitudes{};
    if (found != degree ||
        !SolveMagnitudes(
            syndromes, std::span(powers).first(found), std::span(magnitudes).first(found))) {
        return false;
    }
    for (int i = 0; i < found; ++i) {
        block[block.size() - 1 - powers[i]] ^= magnitudes[i];
    }
    return CalculateSyndromes(block, syndromes);
}

}  // namespace XOS::Barcode::Detail

#endif  // XOS_BARCODE_HAS_QR
