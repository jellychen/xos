/**
 * @file random.h
 * @brief Build reproducible per-lane PCG sampling expressions.
 */

#ifndef PARALLIX_CORE_NODES_RANDOM_H
#define PARALLIX_CORE_NODES_RANDOM_H

#include "index.h"
#include "tile-view.h"
#include "vector.h"
#include "vector2.h"

namespace XOS::Parallix {

/**
 * @brief Initialize the stream for a single unsigned seed.
 * @param seed Unsigned seed word.
 * @return Mutable u32 local state.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Value RandInit(Value seed);

/**
 * @brief Initialize one stream per logical index.
 * @param seed Unsigned seed word.
 * @param offset Unsigned stream offset, usually Tid().
 * @return Mutable u32 local state.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Value RandInit(Value seed, Value offset);

/**
 * @brief Advance the generator by one sample.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return Unsigned word from the advanced state.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Value RandU(Value state);

/**
 * @brief Sample a bounded unsigned interval.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @param low Inclusive lower bound.
 * @param high Exclusive upper bound greater than low.
 * @return Integer in the given interval.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Value RandU(Value state, Value low, Value high);

/**
 * @brief Sample a uniform f32 from the high 24 bits.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return A value in [0, 1).
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Value RandF(Value state);

/**
 * @brief Scale a uniform sample to the supplied interval.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @param low Lower endpoint.
 * @param high Upper endpoint.
 * @return Interpolated value.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Value RandF(Value state, Value low, Value high);

/**
 * @brief Sample a uniform signed integer.
 * @param state Mutable stream advanced once.
 * @return A signed integer represented as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value RandI(Value state);

/**
 * @brief Sample a bounded signed integer.
 * @param state Mutable stream advanced once.
 * @param low Inclusive lower endpoint.
 * @param high Exclusive upper endpoint greater than low.
 * @return A signed integer represented as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value RandI(Value state, Value low, Value high);

/**
 * @brief Sample a uniform signed integer per tile lane.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @return A signed integer represented as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value TileRandI(Value state);

/**
 * @brief Sample a uniform signed integer per tile lane.
 * @param shape Static extents of up to 64 elements in row-major order.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @return Shared tile with one sample per active element.
 * @throws std::invalid_argument For invalid extents.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value TileRandI(const TileShape& shape, Value state);

/**
 * @brief Sample a bounded signed integer per tile lane.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @param low Inclusive lower endpoint.
 * @param high Exclusive upper endpoint greater than low.
 * @return A signed integer represented as a two's complement u32 word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value TileRandI(Value state, Value low, Value high);

/**
 * @brief Sample a bounded signed integer per tile lane.
 * @param shape Static extents of up to 64 elements in row-major order.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @param low Inclusive lower endpoint.
 * @param high Exclusive upper endpoint greater than low.
 * @return Shared tile with one sample per active element.
 * @throws std::invalid_argument For invalid extents.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value TileRandI(const TileShape& shape, Value state, Value low, Value high);

/**
 * @brief Sample a uniform float per tile lane.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @return An f32 sample in [0, 1).
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value TileRandF(Value state);

/**
 * @brief Sample a uniform float per tile lane.
 * @param shape Static extents of up to 64 elements in row-major order.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @return Shared tile with one sample per active element.
 * @throws std::invalid_argument For invalid extents.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value TileRandF(const TileShape& shape, Value state);

/**
 * @brief Sample a bounded float per tile lane.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @param low Inclusive lower endpoint.
 * @param high Exclusive upper endpoint greater than low.
 * @return An f32 sample in the requested interval.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value TileRandF(Value state, Value low, Value high);

/**
 * @brief Sample a bounded float per tile lane.
 * @param shape Static extents of up to 64 elements in row-major order.
 * @param state Read-only RandInit local or unsigned word shared by the group.
 * @param low Inclusive lower endpoint.
 * @param high Exclusive upper endpoint greater than low.
 * @return Shared tile with one sample per active element.
 * @throws std::invalid_argument For invalid extents.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value TileRandF(const TileShape& shape, Value state, Value low, Value high);

/**
 * @brief Draw a Poisson event count from a mutable per-thread stream.
 * @param state Mutable local from RandInit.
 * @param rate Nonnegative finite f32 mean below 2^32.
 * @return An unsigned count, zero without a draw for a zero or unsupported mean.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value Poisson(Value state, Value rate);

/**
 * @brief Draw a standard normal variate by Box-Muller transformation.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return A scalar sample consuming two successive random words.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Value RandN(Value state);

/**
 * @brief Sample the surface of a unit sphere.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return A uniformly distributed direction.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Vector3 SampleUnitSphereSurface(Value state);

/**
 * @brief Sample the interior of a unit sphere.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return A point uniform in volume.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Vector3 SampleUnitSphere(Value state);

/**
 * @brief Sample the unit cube centered at the origin.
 * @param state Mutable local created by RandInit. Each call advances its stream.
 * @return Three independent centered coordinates.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Vector3 SampleUnitCube(Value state);

/**
 * @brief Draw a discrete index from a cumulative distribution.
 * @param state Local stream from RandInit, advanced once.
 * @param cdf Nondecreasing one-dimensional f32 input ending at one.
 * @return Sampled unsigned index.
 * @throws std::logic_error For invalid operand kinds or scope.
 */
[[nodiscard]] Value SampleCdf(Value state, Value cdf);

/**
 * @brief Sample uniform triangle area.
 * @param state Mutable stream created by RandInit.
 * @return First two weights. The last is one minus their sum.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Vector2 SampleTriangle(Value state);

/**
 * @brief Sample the unit circle.
 * @param state Mutable stream created by RandInit.
 * @return A unit planar direction.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Vector2 SampleUnitRing(Value state);

/**
 * @brief Sample uniform area inside the unit disk.
 * @param state Mutable stream created by RandInit.
 * @return A point on the closed disk.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Vector2 SampleUnitDisk(Value state);

/**
 * @brief Sample the unit square centered at the origin.
 * @param state Mutable stream created by RandInit.
 * @return Independent coordinates in [-0.5, 0.5).
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Vector2 SampleUnitSquare(Value state);

/**
 * @brief Sample the upper hemisphere uniformly in solid angle.
 * @param state Mutable stream created by RandInit.
 * @return A unit direction with nonnegative z.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Vector3 SampleUnitHemisphereSurface(Value state);

/**
 * @brief Sample uniform volume inside the upper half ball.
 * @param state Mutable stream created by RandInit.
 * @return A point inside the unit ball with nonnegative z.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Vector3 SampleUnitHemisphere(Value state);

namespace Detail {

/**
 * @brief Capture a read-only stream without advancing it.
 * @param state Mutable RandInit local or an unsigned expression.
 * @return Current u32 seed word.
 * @throws std::logic_error For invalid graph operands or scope.
 */
[[nodiscard]] Value RandomState(Value state);

}  // namespace Detail

}  // namespace XOS::Parallix

#endif
