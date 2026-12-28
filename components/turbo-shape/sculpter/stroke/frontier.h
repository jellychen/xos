/**
 * @file frontier.h
 * @brief Schedule bounded surface paths without copying distances into the queue.
 */

#ifndef TS_SCULPTER_STROKE_FRONTIER_H
#define TS_SCULPTER_STROKE_FRONTIER_H

#include "surface/vertex.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <new>
#include <stop_token>
#include <utility>
#include <vector>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief A single writer drains distance bands in increasing order for one brush tip.
 * @details Bands only schedule work. The caller owns the exact double-precision
 * distances and keeps them current until the last band has drained.
 */
class Frontier final {
public:

    /**
     * @brief Allocate a reusable directory for a sequence of independent queries.
     * @param limit Positive maximum path length in model units.
     * @param candidates Approximate number of vertices in the initial gather.
     * @throws std::bad_alloc If the directory cannot be allocated.
     */
    explicit Frontier(double limit, std::size_t candidates)
        : limit_(limit), bands_(candidates < 512 ? 32 : 512) {
    }

    /**
     * @brief Queue links are local to a single traversal and cannot be copied.
     */
    Frontier(const Frontier&) = delete;

    /**
     * @brief Disallow sharing page links between two independent frontiers.
     */
    Frontier& operator=(const Frontier&) = delete;

    /**
     * @brief Schedule an improved path, merging duplicate pending visits.
     * @param vertex Vertex reached by an actual surface path.
     * @param cost New path length in the closed interval from zero to the limit.
     * @param previous Greater previous cost, or infinity on first discovery.
     * @throws std::bad_alloc If the destination band cannot grow.
     */
    void Push(Surface::Vertex vertex, double cost, double previous) {
        /*
         * A future band already contains this ID if only its cost changed.
         * In the current band the old entry may have been consumed, so always
         * reschedule it. Nonnegative edge costs preclude a move to a past band.
         */
        const auto index = Band(cost);
        if (index == current_ || previous > limit_ || index != Band(previous)) {
            /*
             * Only the tail accepts new IDs. The visitor may still be reading
             * the head, including when the two pointers refer to the same page.
             */
            auto& [head, tail] = bands_[index];
            if (!tail || tail->size_ == tail->ids_.size()) {
                auto* page = Acquire();
                if (tail) {
                    tail->next_ = page;
                } else {
                    head = page;
                }
                tail = page;
            }
            tail->ids_[tail->size_++] = vertex;
        }
    }

    /**
     * @brief Detect a stale ID after a shorter path moved it to an earlier band.
     * @param cost Latest accepted distance for the vertex being visited.
     * @return True if the vertex still belongs to the band being drained.
     */
    [[nodiscard]] bool Current(double cost) const noexcept {
        return Band(cost) == current_;
    }

    /**
     * @brief Process all pending IDs, retaining band capacity for the next tip.
     * @param visit Receives a vertex by value, checks Current and relaxes its edges.
     * @param stop On cancellation recycle the remaining pages without visiting their IDs.
     * @throws Propagates errors from the visitor. Discard the queue on failure.
     */
    void Drain(const auto& visit, const std::stop_token& stop = {}) {
        for (current_ = 0; current_ < bands_.size(); ++current_) {
            /*
             * Read size and next after callbacks. Relaxation can append to
             * this page or extend the active chain while it is being drained.
             */
            auto& [head, tail] = bands_[current_];
            while (head) {
                auto* page = head;
                if (!stop.stop_requested()) {
                    for (std::size_t i = 0; i < page->size_; ++i) {
                        const auto vertex = page->ids_[i];
                        visit(vertex);
                    }
                }
                head        = page->next_;
                page->next_ = free_;
                free_       = page;
            }
            tail = nullptr;
        }
        current_ = 0;
    }

private:

    /**
     * @brief Short FIFO segment shared by nonoverlapping waves of one query.
     */
    struct Page {
        /**
         * @brief Link in one queue or the free list, valid prefix length and vertex IDs.
         */
        Page*                            next_ = nullptr;
        std::size_t                      size_ = 0;
        std::array<Surface::Vertex, 128> ids_;
    };

    /**
     * @brief Borrow a drained segment or grow storage without moving any live pages.
     * @return Empty page owned by this frontier until its destruction.
     * @throws std::bad_alloc If storage cannot grow.
     */
    [[nodiscard]] Page* Acquire() {
        if (!free_) {
            return &pages_.emplace_back();
        }

        /*
         * The old IDs are overwritten before use. Reset just the list link and length.
         */
        auto* page  = free_;
        free_       = page->next_;
        page->next_ = nullptr;
        page->size_ = 0;
        return page;
    }

    /**
     * @brief Map a bounded cost to a monotone band, including the closed endpoint.
     * @param cost Finite distance in the closed interval from zero to the limit.
     * @return Valid index even when the normalized distance rounds up to one.
     */
    [[nodiscard]] std::size_t Band(double cost) const noexcept {
        /*
         * Normalize before scaling so tiny brush radii require no reciprocal.
         */
        const auto index = static_cast<std::size_t>((cost / limit_) * bands_.size());
        return std::min(index, bands_.size() - 1);
    }

    /**
     * @brief Maximum distance, active band index and per-band vertex queues.
     */
    double                               limit_;
    std::size_t                          current_ = 0;
    std::vector<std::pair<Page*, Page*>> bands_;

    /**
     * @brief Stable owner for borrowed head, tail and recycled page pointers.
     */
    std::deque<Page> pages_;
    Page*            free_ = nullptr;
};

}

#endif
