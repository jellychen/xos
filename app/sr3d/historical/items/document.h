/**
 * @file document.h
 * @brief Document and appended mesh history independent of GPU allocations.
 */

#ifndef APP_SR3D_HISTORICAL_ITEMS_DOCUMENT_H
#define APP_SR3D_HISTORICAL_ITEMS_DOCUMENT_H

#include "app/sr3d/components/module/base/edit-tool.h"
#include "app/sr3d/model/loader.h"
#include "app/sr3d/event/object-removal.h"
#include "transform.h"
#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep only the changed object rows, sharing geometry on insertion.
 * @details An insertion keeps one tail row. Removal stores just the affected rows
 *          and their original positions. Selection changes retain no object rows.
 */
class DocumentItem final {
public:

    /**
     * @brief Compact the two sides of one gesture independently of the live model.
     * @param before State immediately before the change.
     * @param after State at commit.
     * @param inserted Immutable source and geometry for repeatable insertion.
     * @param removal Removed scene roots for undo.
     * @param placement Optional transform of an inserted sibling.
     */
    DocumentItem(
        State                                 before,
        State                                 after,
        std::optional<ModelImport>            inserted,
        std::shared_ptr<ObjectRemoval>        removal   = {},
        std::shared_ptr<const SavedTransform> placement = {})
        : inserted_(std::move(inserted)),
          removal_(std::move(removal)),
          placement_(std::move(placement)),
          before_(std::move(before)),
          after_(std::move(after)) {
        auto& oldRows = before_.objects_;
        auto& newRows = after_.objects_;
        if (removal_ && removal_->insertion_) {
            for (int index : removal_->indices_) {
                pasted_.push_back(std::move(newRows.at(index)));
            }
            oldRows.clear();
            newRows.clear();
            return;
        }
        if (removal_) {
            ScenePages<SceneObject> removed;
            removed.reserve(removal_->indices_.size());
            for (int index : removal_->indices_) {
                removed.push_back(std::move(oldRows.at(index)));
            }
            oldRows = std::move(removed);
            newRows.clear();
            return;
        }
        const auto common = std::min(oldRows.size(), newRows.size());
        oldRows.VisitChanges(newRows, [&](auto i, const auto& oldRow, const auto& newRow) {
            rows_.push_back({i, oldRow, newRow});
            return true;
        });
        if (newRows.size() > common) {
            appended_ = std::move(newRows.back());
        }
        oldRows.clear();
        newRows.clear();
    }

    /**
     * @brief Materialize a replay without retaining a scene copy per history step.
     * @param current Live document at this cursor position.
     * @param redo Select the forward side.
     * @return Complete destination document.
     */
    [[nodiscard]] State Restore(const State& current, bool redo) const {
        auto state = redo ? after_ : before_;
        if (!pasted_.empty()) {
            state.objects_ = current.objects_;
            if (redo) {
                for (const auto& row : pasted_) {
                    state.objects_.push_back(row);
                }
            } else {
                state.objects_.resize(state.objects_.size() - pasted_.size());
            }
            return state;
        }
        if (removal_) {
            auto removed = std::move(state.objects_);
            state.objects_.clear();
            const auto count = current.objects_.size() + removed.size();
            state.objects_.reserve(redo ? count - removal_->indices_.size() : count);
            auto        next      = removal_->indices_.begin();
            std::size_t remaining = 0, revived = 0;
            for (std::size_t i = 0; i < count; ++i) {
                if (next != removal_->indices_.end() && std::size_t(*next) == i) {
                    if (!redo) {
                        state.objects_.push_back(std::move(removed.at(revived++)));
                    }
                    ++next;
                } else {
                    state.objects_.push_back(current.objects_.at(redo ? i : remaining++));
                }
            }
            return state;
        }
        state.objects_ = current.objects_;
        if (appended_) {
            if (redo) {
                state.objects_.push_back(*appended_);
            } else {
                state.objects_.pop_back();
            }
        }
        for (const auto& row : rows_) {
            state.objects_.at(row.index_) = redo ? row.after_ : row.before_;
        }
        // A geometry edit does not end the workplane session. Keep only live viewport
        // settings for the same exact part, never picks or an in-flight preview.
        if (current.SurfaceEditing() && state.SurfaceEditing() &&
            current.active_ == state.active_) {
            const auto& source = current.objects_[current.active_].version_->surface_->source_;
            if (source &&
                source ==
                    std::as_const(state).objects_[state.active_].version_->surface_->source_) {
                state.surface_ = current.surface_;
                state.surface_.Clear();
                // Piece deletion or a multi-body Boolean can renumber every later
                // body. Do not let a stale index hide a different part on replay.
                const auto& old = current.objects_[current.active_].version_->surface_;
                const auto& next = std::as_const(state).objects_[state.active_].version_->surface_;
                const auto& longer = old->history_.size() > next->history_.size() ? old : next;
                if (old->pieces_.size() != next->pieces_.size() ||
                    (!longer->history_.empty() && longer->history_.back().Boolean())) {
                    state.surface_.hidden_.clear();
                    state.surface_.before_isolate_.reset();
                }
            }
        }
        return state;
    }

    /** @brief Name the stored operation without materializing either scene. */
    [[nodiscard]] std::string_view CaptionKey() const noexcept {
        if (removal_) {
            return removal_->insertion_ ? "@scenePaste" : "@meshDelete";
        }
        if (appended_) {
            return appended_->kind_ < 0 ? "@import" : "@add";
        }
        if (before_.lighting_ != after_.lighting_) {
            return "@light";
        }
        if (rows_.empty()) {
            return before_.parts_ != after_.parts_ ||
                           before_.selected_objects_ != after_.selected_objects_
                       ? "@select"
                       : "";
        }
        if (rows_.front().before_.version_ != rows_.front().after_.version_) {
            if (before_.mode_ == Mode::SCULPT) {
                return "@sculpt";
            }
            return DescribeTool(before_.handle_tool_).title_;
        }
        return "";
    }

    /**
     * @brief Shared immutable mesh for import or creation only.
     */
    std::optional<ModelImport>     inserted_;
    std::shared_ptr<ObjectRemoval> removal_;
    /**
     * @brief Retain a pose only for positioned insertions. Never own a renderer node.
     */
    std::shared_ptr<const SavedTransform> placement_;

private:

    /**
     * @brief A changed generator, visibility, or lock at a stable scene index.
     */
    struct RowChange {
        std::size_t index_;
        SceneObject before_;
        SceneObject after_;
    };

    State                      before_;
    State                      after_;
    std::vector<RowChange>     rows_;
    std::optional<SceneObject> appended_;
    std::vector<SceneObject>   pasted_;
};

/**
 * @brief Discard a document tail after restoring the previous selection.
 */
struct TrimDocument {
    std::size_t count_;
};

/**
 * @brief Notify only the window that owns these actions.
 */
struct HistoryStatus {
    bool             undo_;
    bool             redo_;
    std::string_view undo_action_{};
    std::string_view redo_action_{};
};

}

#endif
