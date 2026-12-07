/**
 * @file qr-layout.h
 * @brief QR Model 2 symbol sizes and block layout from ISO/IEC 18004.
 */

#ifndef NXR_COMPONENTS_BARCODE_QR_LAYOUT_H
#define NXR_COMPONENTS_BARCODE_QR_LAYOUT_H

#include <array>
#include <cstdint>

namespace XOS::Barcode::Detail {

/**
 * @brief Largest symbol side and largest encoded codeword stream for QR Model 2.
 */
inline constexpr int kMaxQrSide      = 177;
inline constexpr int kMaxQrCodewords = 3706;

/**
 * @brief Number of Reed–Solomon blocks for versions 1–40, ordered L, M, Q, H.
 */
inline constexpr std::uint8_t kQrBlockCounts[40][4] = {
    { 1,  1,  1,  1},
    { 1,  1,  1,  1},
    { 1,  1,  2,  2},
    { 1,  2,  2,  4},
    { 1,  2,  4,  4},
    { 2,  4,  4,  4},
    { 2,  4,  6,  5},
    { 2,  4,  6,  6},
    { 2,  5,  8,  8},
    { 4,  5,  8,  8},
    { 4,  5,  8, 11},
    { 4,  8, 10, 11},
    { 4,  9, 12, 16},
    { 4,  9, 16, 16},
    { 6, 10, 12, 18},
    { 6, 10, 17, 16},
    { 6, 11, 16, 19},
    { 6, 13, 18, 21},
    { 7, 14, 21, 25},
    { 8, 16, 20, 25},
    { 8, 17, 23, 25},
    { 9, 17, 23, 34},
    { 9, 18, 25, 30},
    {10, 20, 27, 32},
    {12, 21, 29, 35},
    {12, 23, 34, 37},
    {12, 25, 34, 40},
    {13, 26, 35, 42},
    {14, 28, 38, 45},
    {15, 29, 40, 48},
    {16, 31, 43, 51},
    {17, 33, 45, 54},
    {18, 35, 48, 57},
    {19, 37, 51, 60},
    {19, 38, 53, 63},
    {20, 40, 56, 66},
    {21, 43, 59, 70},
    {22, 45, 62, 74},
    {24, 47, 65, 77},
    {25, 49, 68, 81},
};

/**
 * @brief Error correction codewords per block for versions 1–40, ordered L, M, Q, H.
 */
inline constexpr std::uint8_t kQrParityCounts[40][4] = {
    { 7, 10, 13, 17},
    {10, 16, 22, 28},
    {15, 26, 18, 22},
    {20, 18, 26, 16},
    {26, 24, 18, 22},
    {18, 16, 24, 28},
    {20, 18, 18, 26},
    {24, 22, 22, 26},
    {30, 22, 20, 24},
    {18, 26, 24, 28},
    {20, 30, 28, 24},
    {24, 22, 26, 28},
    {26, 22, 24, 22},
    {30, 24, 20, 24},
    {22, 24, 30, 24},
    {24, 28, 24, 30},
    {28, 28, 28, 28},
    {30, 26, 28, 28},
    {28, 26, 26, 26},
    {28, 26, 30, 28},
    {28, 26, 28, 30},
    {28, 28, 30, 24},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {26, 28, 30, 30},
    {28, 28, 28, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
    {30, 28, 30, 30},
};

/**
 * @brief Computes the alignment coordinates along either axis.
 * @param version Valid QR version in 1–40.
 * @param positions Destination for at most seven module coordinates.
 * @return Number of alignment coordinates produced.
 */
inline int AlignmentCoordinates(int version, std::array<int, 7>& positions) noexcept {
    if (version == 1) {
        return 0;
    }
    const int count = version / 7 + 2;
    const int step  = version == 32 ? 26 : 2 * ((4 * version + 2 * count + 1) / (2 * count - 2));
    positions[0]    = 6;
    for (int i = count - 1, position = 4 * version + 10; i > 0; --i, position -= step) {
        positions[i] = position;
    }
    return count;
}

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_QR_LAYOUT_H
