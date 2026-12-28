/**
 * @file noise.h
 * @brief Expose seeded Perlin fields and their analytic curl in recorded kernels.
 */

#ifndef PARALLIX_CORE_NODES_NOISE_H
#define PARALLIX_CORE_NODES_NOISE_H

#include "vector.h"
#include "vector2.h"

#include <initializer_list>
#include <span>

namespace XOS::Parallix {

/**
 * @brief Sample one through four dimensions of Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite f32 scalar or a two to four component f32 vector with i32 cell indices.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value Noise(Value state, Value p);

/**
 * @brief Evaluate 1D periodic Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @param px Positive x period in cells as a u32 word.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value PNoise(Value state, Value p, Value px);

/**
 * @brief Sample a periodic field with one period per coordinate.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite f32 scalar or a two to four component f32 vector.
 * @param periods Positive u32 periods in axis order, borrowed during recording.
 * @return Interpolated scalar field with a coordinate derivative.
 * @throws std::logic_error For invalid types, dimensions or scope.
 */
[[nodiscard]] Value PNoise(Value state, Value p, std::span<const Value> periods);

/**
 * @brief Sample a periodic field with inline cell periods.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite f32 scalar or a two to four component f32 vector.
 * @param periods One positive u32 period per coordinate.
 * @return Interpolated scalar field with a coordinate derivative.
 * @throws std::logic_error For invalid types, dimensions or scope.
 */
[[nodiscard]] Value PNoise(Value state, Value p, std::initializer_list<Value> periods);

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
[[nodiscard]] Value CurlNoise(Value state, Value p, Value octaves, Value lacunarity, Value gain);

/**
 * @brief Evaluate one octave of curl noise at a vector position.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite f32 vector with two, three or four axes.
 * @return A planar or spatial vector with a joint coordinate derivative.
 * @throws std::logic_error For invalid operands or scope.
 */
[[nodiscard]] Value CurlNoise(Value state, Value p);

/**
 * @brief Evaluate 2D Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value Noise(Value state, const Vector2& p);

/**
 * @brief Evaluate 2D periodic Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @param px Positive x period in cells as a u32 word.
 * @param py Positive y period in cells as a u32 word.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value PNoise(Value state, const Vector2& p, Value px, Value py);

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
[[nodiscard]] Vector2
CurlNoise(Value state, const Vector2& p, Value octaves, Value lacunarity, Value gain);

/**
 * @brief Evaluate the 2D curl of one noise octave.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @return Curl components in coordinate order.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Vector2 CurlNoise(Value state, const Vector2& p);

/**
 * @brief Evaluate 3D Perlin noise.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @return Interpolated scalar field.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value Noise(Value state, const Vector3& p);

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
[[nodiscard]] Value PNoise(Value state, const Vector3& p, Value px, Value py, Value pz);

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
[[nodiscard]] Vector3
CurlNoise(Value state, const Vector3& p, Value octaves, Value lacunarity, Value gain);

/**
 * @brief Evaluate the 3D curl of one noise octave.
 * @param state RandInit local or u32 seed, left unchanged.
 * @param p Finite lattice coordinates with i32 cell indices.
 * @return Curl components in coordinate order.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Vector3 CurlNoise(Value state, const Vector3& p);

}  // namespace XOS::Parallix

#endif
