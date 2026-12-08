/**
 * @file open-result.h
 * @brief Result of opening a node with the convenience interface.
 */

#ifndef XOS_MEMBERLIST_OPEN_RESULT_H
#define XOS_MEMBERLIST_OPEN_RESULT_H

#include <memory>
#include <system_error>

namespace XOS::Memberlist {

class Memberlist;

/**
 * @brief Owns a running node or the reason startup failed.
 */
struct OpenResult {
    /**
     * @brief Running node, present on success.
     */
    std::unique_ptr<Memberlist> node_;

    /**
     * @brief Creation, worker startup, or seed join error.
     */
    std::error_code error_;

    /**
     * @brief Takes ownership of a started node.
     * @param node Started node, possibly null on failure.
     * @param error Failure status, or zero on success.
     */
    OpenResult(std::unique_ptr<Memberlist>&& node, const std::error_code& error);

    /**
     * @brief Shuts down and disposes of an owned node.
     */
    ~OpenResult();

    /**
     * @brief Transfers ownership and startup status.
     * @param other Previous owner of the result.
     */
    OpenResult(OpenResult&& other) noexcept;

    /**
     * @brief Replaces the current node ownership and status.
     * @param other Previous owner of the replacement.
     * @return This result.
     */
    OpenResult& operator=(OpenResult&& other) noexcept;

    /**
     * @brief Checks whether the node started and joined the requested seed.
     * @return True when a node is available.
     */
    [[nodiscard]] explicit operator bool() const noexcept;

    /**
     * @brief Borrows the opened node.
     * @return Node pointer valid while this result retains ownership, or null on failure.
     */
    [[nodiscard]] Memberlist* operator->() const noexcept;
};

}

#endif
