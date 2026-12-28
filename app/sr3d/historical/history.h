/**
 * @file history.h
 * @brief Bounded per-window undo and redo without any shared state.
 */

#ifndef APP_SR3D_HISTORICAL_HISTORY_H
#define APP_SR3D_HISTORICAL_HISTORY_H

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <list>
#include <optional>
#include <utility>

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep committed transactions on the UI thread in chronological order.
 * @tparam Item Value owning both directions of a reversible operation.
 */
template <class Item>
class History final {
public:

    /**
     * @brief Per-window capacity for each of model edits and workspace changes.
     */
    static constexpr std::size_t kDefaultLimit = 64;

    /**
     * @brief Start with no undo or redo available.
     * @param limit Maximum retained gestures per category. Zero disables recording.
     */
    explicit History(std::size_t limit = kDefaultLimit) : limit_(limit) {
    }

    /**
     * @brief Bound each category separately without moving the saved revision.
     * @param limit Retained entries per category across undo and redo.
     */
    void SetLimit(std::size_t limit) {
        limit_ = limit;
        Trim();
    }

    /**
     * @brief Retain pending model edits across navigation and workspace changes.
     * @param item Completed transaction owned by this document.
     * @param content True when the change advances the saved document revision.
     */
    void Push(Item item, bool content = true) {
        const auto next = content ? ++generation_ : revision_;
        if (!limit_) {
            revision_ = next;
            return;
        }

        /*
         * A new workspace gesture supersedes pending view snapshots. The model
         * still has the exact revision expected by the next content transaction.
         */
        if (content) {
            redo_.clear();
        } else {
            redo_.remove_if([](const Entry& entry) { return !entry.Content(); });
        }
        undo_.push_back({std::move(item), revision_, next});
        revision_ = next;
        Trim();
    }

    /**
     * @brief Inspect the next transaction without moving it.
     * @param redo True for forward replay.
     * @return Borrowed value valid until history changes, or null at a boundary.
     */
    [[nodiscard]] const Item* Peek(bool redo) const noexcept {
        const auto& source = redo ? redo_ : undo_;
        return source.empty() ? nullptr : &source.back().item_;
    }

    /**
     * @brief Read undo availability.
     * @return True when the last change can be reversed.
     */
    [[nodiscard]] bool CanUndo() const noexcept {
        return !undo_.empty();
    }

    /**
     * @brief Read redo availability.
     * @return True when an undone change can be applied again.
     */
    [[nodiscard]] bool CanRedo() const noexcept {
        return !redo_.empty();
    }

    /**
     * @brief Transfer a history node without copying its mesh or allocating.
     * @param redo True to replay forward, false to undo.
     * @return Borrowed item until the next modification, null at a boundary.
     */
    [[nodiscard]] const Item* Step(bool redo) noexcept {
        auto& from = redo ? redo_ : undo_;
        auto& to   = redo ? undo_ : redo_;
        if (from.empty()) {
            return nullptr;
        }
        const auto& entry = from.back();
        revision_         = redo ? entry.after_ : entry.before_;
        to.splice(to.end(), from, std::prev(from.end()));
        return &entry.item_;
    }

    /** @brief Remember the exact saved content, independent of selection and navigation. */
    void MarkSaved(bool recovered = false) noexcept {
        if (recovered) {
            saved_.reset();
        } else {
            saved_ = revision_;
        }
    }

    /** @brief A redo branch at the same cursor depth can represent different geometry. */
    [[nodiscard]] bool Dirty() const noexcept {
        return !saved_ || *saved_ != revision_;
    }

    /**
     * @brief Release every stored change on window teardown or reuse.
     */
    void Clear() noexcept {
        undo_.clear();
        redo_.clear();
        revision_ = generation_ = 0;
        saved_                  = revision_;
    }

private:

    /**
     * @brief Keep a gesture and the content revisions on either side of it.
     */
    struct Entry {
        Item          item_;
        std::uint64_t before_;
        std::uint64_t after_;

        /**
         * @brief Identify transactions that change the document.
         * @return True when the two revisions differ.
         */
        [[nodiscard]] bool Content() const noexcept {
            return before_ != after_;
        }
    };

    /**
     * @brief Keep the nearest operations in each category on both sides.
     * @details Prefer undo entries when reducing the budget. Retaining the
     *          nearest content edits keeps replay on a continuous revision path.
     */
    void Trim() {
        std::size_t edits = 0;
        std::size_t views = 0;
        for (auto* stack : {&undo_, &redo_}) {
            auto it = stack->end();
            while (it != stack->begin()) {
                --it;
                if (it->Content()) {
                    if (++edits > limit_) {
                        /*
                         * Older selections may reference geometry on the far side
                         * of the removed transaction. They must expire with it.
                         */
                        stack->erase(stack->begin(), std::next(it));
                        break;
                    }
                } else if (++views > limit_) {
                    it = stack->erase(it);
                }
            }
        }
    }

    /**
     * @brief Unique revision counter, active revision and saved document marker.
     */
    std::uint64_t                generation_ = 0;
    std::uint64_t                revision_   = 0;
    std::optional<std::uint64_t> saved_      = 0;

    /**
     * @brief The nearest action is at the back of each bounded stack.
     */
    std::list<Entry>             undo_;
    std::list<Entry>             redo_;
    std::size_t                  limit_;
};

}

#endif
