/**
 * @file cursor.h
 * @brief Allocation-free iterator over consecutive immutable leaves.
 */

#ifndef STRATA_FS_METADATA_CURSOR_H
#define STRATA_FS_METADATA_CURSOR_H

#include "run.h"

#include <array>

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Own the current row so cache eviction never invalidates a merge iterator.
 */
struct Cursor {
    /**
     * @brief Absolute leaf number and ordinal within its slot directory.
     */
    unsigned page_ = 0, slot_ = 0;

    /**
     * @brief Empty key denotes end. The deleted marker is distinct from an empty value.
     */
    StrataRecord row_;
    bool         removed_ = false;

    /**
     * @brief Conservative upper bound for reusing an inclusive predecessor.
     * @details A truncated successor sorts before the complete successor. A zero
     * length disables reuse after a scan, tree replacement or transaction spill.
     */
    std::array<char, 32> upper_;
    unsigned             upper_size_ = 0;

    /**
     * @brief Remember gaps on either side of a densely populated path range.
     * @details The predecessor is exact. Truncating the successor can only
     * narrow the open interval. Entries expire together with the immutable run.
     */
    std::array<std::array<char, 64>, 2> gaps_;
    std::array<unsigned, 2>             lower_size_{}, ceiling_size_{};
    unsigned                            victim_ = 0;

    /**
     * @brief Last verified leaf and slot per key namespace. A zero page disables the hint.
     * @details Store page numbers plus one. Lookups require the original
     * immutable run, a resident frame and a complete key comparison.
     */
    std::array<unsigned, 16> leaves_{}, positions_{};

    /**
     * @brief Test whether an inclusive predecessor search can skip this run.
     * @param prefix Required leading bytes of the probe.
     * @param key Inclusive upper bound beginning with prefix.
     * @return True only if the entire requested interval lies inside a verified gap.
     */
    bool Excludes(View prefix, View key) const noexcept {
        for (unsigned i = 0; i < gaps_.size(); ++i) {
            if (lower_size_[i] && prefix > View(gaps_[i].data(), lower_size_[i]) &&
                key < View(gaps_[i].data() + lower_size_[i], ceiling_size_[i])) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Capture a failed prefix probe without retaining a page reference.
     */
    void RememberGap() noexcept {
        const auto lower = Key();
        if (lower.empty() || !upper_size_ || lower.size() + upper_size_ > gaps_[0].size()) {
            return;
        }
        auto& slot = gaps_[victim_];
        std::memcpy(slot.data(), lower.data(), lower.size());
        std::memcpy(slot.data() + lower.size(), upper_.data(), upper_size_);
        lower_size_[victim_]   = static_cast<unsigned>(lower.size());
        ceiling_size_[victim_] = upper_size_;
        victim_ ^= 1;
    }

    /**
     * @brief Borrow the current key until the next seek or advance.
     * @return Empty at the end of the tree.
     */
    View Key() const noexcept {
        return {row_.data, row_.key_size};
    }

    /**
     * @brief Borrow the current payload until the next seek or advance.
     * @return Empty for both a deletion and an empty secondary key.
     */
    View Value() const noexcept {
        return {row_.data + row_.key_size, row_.value_size};
    }
};

}

#endif
