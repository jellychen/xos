/**
 * @file layout.h
 * @brief One continuous row. Shared fractional edges avoid accumulating pixel-rounding errors.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_TABS_LAYOUT_H
#define APP_SR3D_COMPONENTS_MODULE_TABS_LAYOUT_H

#include "../base/metrics.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {

struct TabLayout {
    int   count_{};
    float left_{};
    float width_{};
    int   active_{};
    float extra_{};
    float room_{};

    /** @brief A readable current title, with every remaining page sharing the rest equally. */
    [[nodiscard]] float Left(int index) const {
        return left_ + width_ * index + (index > active_ ? extra_ : 0);
    }

    [[nodiscard]] float Width(int index) const {
        return width_ + (index == active_ ? extra_ : 0);
    }

    [[nodiscard]] int Hit(float x) const {
        if (x < left_ || x >= Left(count_)) {
            return -1;
        }
        if (x >= Left(active_) && x < Left(active_ + 1)) {
            return active_;
        }
        const float local = x - left_ - (x >= Left(active_ + 1) ? extra_ : 0);
        return std::clamp(int(local / width_), 0, count_ - 1);
    }

    /**
     * @brief Hit the full client height of a tab, including the space above its rounded top.
     * @param x Horizontal position in strip points.
     * @param y Vertical position in strip points.
     * @return Document slot or -1 for the surrounding controls and workspace.
     */
    [[nodiscard]] int HitTab(float x, float y) const {
        return y >= 0 && y < kTabHeight ? Hit(x) : -1;
    }

    [[nodiscard]] int Insertion(float x) const {
        const int item = Hit(x);
        if (item < 0) {
            return x < left_ ? 0 : count_;
        }
        return item + (x >= Left(item) + Width(item) * .5f);
    }

    /**
     * @brief Cross the midpoint of the next neighbour, accounting for the grabbed tab's width.
     * @param source Index of the grabbed tab.
     * @param leading Left edge of the dragged tab in strip coordinates.
     * @param previous Last preview boundary or -1 on the initial motion.
     * @return Insertion boundary before removal, in the range [0, count_].
     */
    [[nodiscard]] int SortSlot(int source, float leading, int previous = -1) const {
        const auto resolve = [&](float left) {
            if (left <= Left(source)) {
                return Insertion(left);
            }
            const int slot = Insertion(left + Width(source));
            return slot == source + 1 ? source : slot;
        };
        /*
         * A small reverse tolerance prevents tremor at an already crossed
         * midpoint. Scale it down for compressed ticks so none is skipped.
         */
        const int   next      = resolve(leading);
        const float tolerance = std::min(3.f, width_ * .10f);
        if (previous > source && next < previous) {
            return std::min(previous, resolve(leading + tolerance));
        }
        if (previous >= 0 && previous < source && next > previous) {
            return std::max(previous, resolve(leading - tolerance));
        }
        return next;
    }

    /**
     * @brief Resolve the destination against the original order, even after multiple swaps.
     * @param source Initial visual index.
     * @param leading Horizontal position of the card, in logical points.
     * @param previous Current document index after previous swaps, or -1 for a fresh press.
     * @return Final zero-based index after removing and reinserting the grabbed page.
     */
    [[nodiscard]] int Destination(int source, float leading, int previous = -1) const {
        const int boundary = SortSlot(source, leading, previous + (previous > source));
        return boundary - (boundary > source);
    }

    /**
     * @brief Translate only the neighbours traversed by the grabbed card.
     * @param index Index of the neighbour to place.
     * @param source Original index of the dragged tab.
     * @param slot Insertion boundary before removal.
     * @return Signed horizontal displacement in logical points.
     */
    [[nodiscard]] float Shift(int index, int source, int slot) const {
        if (source < 0) {
            return 0;
        }
        if (index > source && index < slot) {
            return -Width(source);
        }
        if (index < source && index >= slot) {
            return Width(source);
        }
        return 0;
    }

    /**
     * @brief Reserve exactly the width the arriving page will occupy after activation.
     * @param slot Insertion boundary in the unmodified row.
     * @return Projected layout including the incoming page, with the same control clearance.
     */
    [[nodiscard]] TabLayout WithIncoming(int slot) const {
        return Fit(left_, room_, count_ + 1, std::clamp(slot, 0, count_));
    }

    /**
     * @brief Choose the nearest future tab centre and hold it through small reversals.
     * @param x Pointer in receiving strip coordinates.
     * @param previous Last preview slot, or -1 on first entry.
     * @return Boundary in the original page list, also used for release.
     */
    [[nodiscard]] int IncomingSlot(float x, int previous = -1) const {
        const auto  row     = WithIncoming(0);
        const float start   = row.left_ + row.extra_ * .5f;
        const float end     = start + count_ * row.width_;
        const auto  resolve = [&](float position) {
            if (position <= start) {
                return 0;
            }
            if (position >= end) {
                return count_;
            }
            return std::clamp(int((position - start) / row.width_), 0, count_);
        };
        const int next = resolve(x);
        if (previous < 0 || previous > count_ || previous == next) {
            return next;
        }
        const float hold = std::min(4.f, row.width_ * .14f);
        return next > previous ? std::max(previous, resolve(x - hold))
                               : std::min(previous, resolve(x + hold));
    }

    /**
     * @brief Detach after one strip height of vertical travel, regardless of horizontal motion.
     * @param startY Pointer position at press in logical points.
     * @param y Current pointer position in logical points.
     * @return Whether the gesture has reached the detach threshold.
     */
    [[nodiscard]] static bool ShouldDetach(float startY, float y) {
        return std::abs(y - startY) >= kTabHeight;
    }

    /**
     * @brief Reattach only inside the strip, never while resting at the detach threshold.
     * @param y Vertical position in the original client.
     * @return True for the inner portion of the tab row.
     */
    [[nodiscard]] static bool ShouldReattach(float y) {
        return y >= 3 && y < kTabHeight - 3;
    }

    [[nodiscard]] static TabLayout Fit(float left, float available, int total, int current) {
        const float room   = std::max(1.f, available);
        const float normal = std::min(196.f, room / std::max(1, total));
        const float active = total > 1 ? std::max(normal, std::min(116.f, room * .3f)) : normal;
        const float width  = active > normal ? (room - active) / (total - 1) : normal;
        return {total, left, width, std::max(current, 0), active - width, room};
    }
};
}
#endif
