/** @file visibility.h
 * @brief Transient visibility of individual solids and sheets within one exact document.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_VISIBILITY_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_VISIBILITY_H

#include "m.h"
#include "app/sr3d/event/command.h"

namespace XOS::Sr3d::Detail {
enum class SurfaceHide {
    SELECTED,
    OTHERS,
    ALL_VISIBLE,
    INVERT
};

inline bool BodySelection(const SurfaceDraft& draft) {
    return draft.op_.domain_ == SurfaceDomain::BODY && !draft.op_.ids_.empty() &&
           !draft.op_.plane_ && !draft.op_.FromCurve();
}

inline bool ChangeVisibility(SurfaceDraft& draft, size_t size, Command action, int value) {
    if (!draft.ShortcutNumbers() || draft.InBoolean() || draft.dragging_ || draft.accept_) {
        return false;
    }
    auto flags = draft.hidden_;
    flags.resize(size);
    if (action == Command::SURFACE_SHOW_PIECE) {
        if (size_t(value) >= size) {
            return false;
        }
        flags[value] ^= 1;
    } else if (action == Command::SURFACE_ISOLATE && (value || draft.before_isolate_)) {
        if (!draft.before_isolate_) {
            return false;
        }
        flags = std::move(*draft.before_isolate_);
        draft.before_isolate_.reset();
        flags.resize(size);
    } else if (action == Command::SURFACE_HIDE && value == int(SurfaceHide::ALL_VISIBLE)) {
        std::fill(flags.begin(), flags.end(), 0);
        draft.before_isolate_.reset();
    } else if (action == Command::SURFACE_HIDE && value == int(SurfaceHide::INVERT)) {
        for (auto& f : flags) {
            f ^= 1;
        }
    } else {
        if (!BodySelection(draft)) {
            return false;
        }
        const bool solo = action == Command::SURFACE_ISOLATE;
        if (solo) {
            draft.before_isolate_ = draft.hidden_;
        }
        const bool others = solo || value == int(SurfaceHide::OTHERS);
        if (others) {
            std::fill(flags.begin(), flags.end(), 1);
        }
        for (auto id : draft.op_.ids_) {
            if (id < size) {
                flags[id] = !others;
            }
        }
    }
    while (!flags.empty() && !flags.back()) {
        flags.pop_back();
    }
    draft.hidden_ = std::move(flags);
    if (draft.Selected() &&
        (draft.op_.domain_ == SurfaceDomain::BODY
             ? std::ranges::any_of(draft.op_.ids_, [&](auto i) { return draft.Hidden(i); })
             : !draft.op_.FromCurve() && draft.Hidden(draft.op_.piece_))) {
        const auto page = draft.page_;
        draft.Clear();
        draft.page_ = page;
    }
    return true;
}

// Subtract only native indices removed by the edit. New bodies are appended.
inline std::vector<uint8_t> RemapVisibility(
    std::vector<uint8_t>    flags,
    const SurfaceOperation& op) {
    if (flags.empty()) {
        return flags;
    }
    if (op.tool_ == SurfaceTool::DELETE_PIECE) {
        if (op.piece_ < flags.size()) {
            flags.erase(flags.begin() + op.piece_);
        }
    } else if (op.Boolean()) {
        auto ids = op.ids_;
        if (op.keep_) {
            ids.resize(std::min<size_t>(ids.size(), op.targets_));
        }
        std::ranges::sort(ids, std::greater{});
        for (auto id : ids) {
            if (id != op.piece_ && id < flags.size()) {
                flags.erase(flags.begin() + id);
            }
        }
    }
    while (!flags.empty() && !flags.back()) {
        flags.pop_back();
    }
    return flags;
}

// Never substitute partial geometry into the document, export or CAD worker.
struct SurfaceDisplay {
    SurfaceVersion       source_, result_;
    std::vector<uint8_t> hidden_;

    SurfaceVersion Resolve(const SurfaceVersion& source, const std::vector<uint8_t>& hidden) {
        if (!source || hidden.empty()) {
            *this = {};
            return source;
        }
        if (source_ != source || hidden_ != hidden) {
            result_ = VisibleSurface(*source, hidden);
            source_ = source;
            hidden_ = hidden;
        }
        return result_;
    }
};
}
#endif
