/**
 * @file map.h
 * @brief Provide one-call array expressions without an explicit graph or bindings.
 */

#ifndef PARALLIX_CORE_MAP_H
#define PARALLIX_CORE_MAP_H

#include "device.h"
#include "nodes/math.h"

#include <functional>
#include <span>

namespace XOS::Parallix {

/**
 * @brief Evaluate an expression on each input element.
 * @param input Borrowed source array.
 * @param expression Called once to record the scalar operation.
 * @param device Requested target or a backend selecting ordinal zero.
 * @return Synchronous host snapshot. Original arrays stay unchanged.
 * @throws std::logic_error For invalid graphs, sizes or device selection.
 * @throws std::runtime_error For backend failures.
 */
[[nodiscard]] std::vector<float> MapHost(
    std::span<const float>             input,
    const std::function<Value(Value)>& expression,
    const Device&                      device = Backend::CPU);

/**
 * @brief Evaluate a binary expression on two equal-length arrays.
 * @param left First array.
 * @param right Second array with matching extent.
 * @param expression Called once to record the scalar operation.
 * @param device Requested target or a backend selecting ordinal zero.
 * @return Synchronous host snapshot. Original arrays stay unchanged.
 * @throws std::logic_error For invalid graphs, sizes or device selection.
 * @throws std::runtime_error For backend failures.
 */
[[nodiscard]] std::vector<float> MapHost(
    std::span<const float>                    left,
    std::span<const float>                    right,
    const std::function<Value(Value, Value)>& expression,
    const Device&                             device = Backend::CPU);

/**
 * @brief Evaluate in double precision an expression on each input element.
 * @param input Borrowed source array.
 * @param expression Called once to record the scalar operation.
 * @param device Requested target or a backend selecting ordinal zero.
 * @return Synchronous host snapshot. Original arrays stay unchanged.
 * @throws std::logic_error For invalid graphs, sizes or device selection.
 * @throws std::runtime_error For backend failures.
 */
[[nodiscard]] std::vector<double> MapHost(
    std::span<const double>            input,
    const std::function<Value(Value)>& expression,
    const Device&                      device = Backend::CPU);

/**
 * @brief Evaluate in double precision a binary expression on two equal-length arrays.
 * @param left First array.
 * @param right Second array with matching extent.
 * @param expression Called once to record the scalar operation.
 * @param device Requested target or a backend selecting ordinal zero.
 * @return Synchronous host snapshot. Original arrays stay unchanged.
 * @throws std::logic_error For invalid graphs, sizes or device selection.
 * @throws std::runtime_error For backend failures.
 */
[[nodiscard]] std::vector<double> MapHost(
    std::span<const double>                   left,
    std::span<const double>                   right,
    const std::function<Value(Value, Value)>& expression,
    const Device&                             device = Backend::CPU);

}  // namespace XOS::Parallix

#endif
