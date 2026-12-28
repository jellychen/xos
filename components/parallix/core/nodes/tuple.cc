/**
 * @file tuple.cc
 * @brief Preserve heterogeneous results and check lexical ownership.
 */

#include "tuple.h"

#include "index.h"
#include "tuple-access.h"
#include "../ir/recording.h"

#include <stdexcept>

namespace XOS::Parallix {

namespace {

/**
 * @brief Distinct recording type for fixed tuples, including empty tuples.
 */
struct Members {
    /**
     * @brief Handle list shared across constant-time projections.
     */
    std::shared_ptr<const std::vector<Value>> elements_;
};

}  // namespace

namespace Detail {

/**
 * @brief Return shared member storage, checking visibility for recognized tuples.
 * @param value Candidate graph handle.
 * @return Shared members for a tuple or a null pointer for another type.
 * @throws std::logic_error For an invalid recording or escaped tuple.
 */
std::shared_ptr<const std::vector<Value>> ReadTuple(Value value) {
    const auto& graph = Recording::Current();
    return graph.Holds<Members>(value) ? graph.Recall<Members>(value).elements_ : nullptr;
}

}  // namespace Detail

/**
 * @brief Retain immutable tuple membership independently of the original range.
 * @param elements Heterogeneous graph handles valid in this scope.
 * @return Tuple anchored in the current lexical region.
 * @throws std::logic_error For a stale member, unrepresentable length or invalid recording.
 */
Value Tuple(std::span<const Value> elements) {
    /*
     * Warp len returns an i32. Validate every referenced object before
     * creating the tuple's own anchor, including members of nested tuples.
     */
    auto& graph = Detail::Recording::Current();
    if (elements.size() > INT32_MAX) {
        throw std::length_error("Tuple exceeds Warp length range");
    }
    for (auto member : elements) {
        graph.CheckScope(member);
    }
    const auto items = std::make_shared<const std::vector<Value>>(elements.begin(), elements.end());
    return graph.Keep(Members{items}, UInt(static_cast<std::uint32_t>(elements.size())));
}

/**
 * @brief Group an inline list of graph handles.
 * @param elements Scoped members copied in order.
 * @return Immutable tuple handle.
 * @throws std::logic_error For invalid elements or recording.
 */
Value Tuple(std::initializer_list<Value> elements) {
    return Tuple(std::span<const Value>(elements));
}

/**
 * @brief Recover every heterogeneous member in declaration order.
 * @param tuple Recorded tuple.
 * @return Original graph handles, without device reads.
 * @throws std::logic_error For an invalid tuple or scope.
 */
std::vector<Value> Unpack(Value tuple) {
    const auto items = Detail::ReadTuple(tuple);
    if (!items) {
        throw std::invalid_argument("Expected a graph tuple");
    }
    return *items;
}

}  // namespace XOS::Parallix
