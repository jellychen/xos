/**
 * @file hash-grid-layout.h
 * @brief Describe the packed grid shared by host construction and device traversal.
 */

#ifndef PARALLIX_CORE_HASH_GRID_LAYOUT_H
#define PARALLIX_CORE_HASH_GRID_LAYOUT_H

#include <cstdint>

namespace XOS::Parallix::Detail::Grid {

/**
 * @brief Format identifier.
 */
inline constexpr std::uint32_t kMagic = 0x50475831u;

/**
 * @brief Half grid, with one binary16 payload in the low bits of each word.
 */
inline constexpr std::uint32_t kHalfMagic = 0x50475832u;

/**
 * @brief Double grid, with two words per coordinate and a wider header.
 */
inline constexpr std::uint32_t kDoubleMagic = 0x50475833u;

/**
 * @brief First grid dimension address.
 */
inline constexpr std::uint32_t kDimX = 1;

/**
 * @brief Second grid dimension address.
 */
inline constexpr std::uint32_t kDimY = 2;

/**
 * @brief Third grid dimension address.
 */
inline constexpr std::uint32_t kDimZ = 3;

/**
 * @brief Inverse cell width address.
 */
inline constexpr std::uint32_t kScale = 4;

/**
 * @brief Point count address.
 */
inline constexpr std::uint32_t kSize = 5;

/**
 * @brief Group flag address.
 */
inline constexpr std::uint32_t kGrouped = 6;

/**
 * @brief Address of the offset to sorted IDs.
 */
inline constexpr std::uint32_t kIds = 7;

/**
 * @brief Start of the cell prefix sums, including one terminal entry.
 */
inline constexpr std::uint32_t kCells = 8;

/**
 * @brief Words per original point including its group.
 */
inline constexpr std::uint32_t kStride = 4;

/**
 * @brief Upper scale word in double grids only. Cell offsets follow this word.
 */
inline constexpr std::uint32_t kScaleHigh = kCells;

/**
 * @brief First double grid prefix sum.
 */
inline constexpr std::uint32_t kDoubleCells = kScaleHigh + 1;

/**
 * @brief Three low/high pairs and one group ID.
 */
inline constexpr std::uint32_t kDoubleStride = 7;

}  // namespace XOS::Parallix::Detail::Grid

#endif
