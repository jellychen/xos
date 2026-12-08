/**
 * @file open-result.cc
 * @brief Owns the optional node returned by the convenience factory.
 */

#include "open-result.h"
#include "memberlist.h"

#include <utility>

namespace XOS::Memberlist {

/**
 * @brief Stores the startup outcome and adopts the running node.
 * @param node Node to own, null if unavailable.
 * @param error Startup or join error.
 */
OpenResult::OpenResult(std::unique_ptr<Memberlist>&& node, const std::error_code& error)
    : node_(std::move(node)), error_(error) {
}

/**
 * @brief Releases the opened node if present.
 */
OpenResult::~OpenResult() = default;

/**
 * @brief Transfers the running node to a new result owner.
 * @param other Previous result owner.
 */
OpenResult::OpenResult(OpenResult&& other) noexcept = default;

/**
 * @brief Releases the existing node and takes ownership from another result.
 * @param other Previous result owner.
 * @return This result.
 */
OpenResult& OpenResult::operator=(OpenResult&& other) noexcept = default;

/**
 * @brief Reports whether a node remains accessible.
 * @return True for an owned node.
 */
OpenResult::operator bool() const noexcept {
    return node_ != nullptr;
}

/**
 * @brief Borrows the result's node for direct member access.
 * @return Node pointer, or null on failure.
 */
Memberlist* OpenResult::operator->() const noexcept {
    return node_.get();
}

}
