/**
 * @file sp-atomic-offset.cc
 * @brief Resolves implicit byte offsets of atomic counter declarations.
 */

#include "sp-state.h"
#include <algorithm>
#include <limits>

namespace GLSL {

/**
 * @brief Advances the default offset by the object's array of 32-bit counters.
 * @param type Atomic counter type and qualifier payload.
 * @param object Whether a symbol is declared at this offset.
 */
void ParserState::ResolveAtomicOffset(IrType& type, bool object) {
    auto&      q       = type.qualifier_;
    const auto binding = q.layout_binding_;
    if (binding == IrQualifier{}.layout_binding_ || (!object && q.layout_offset_ < 0)) {
        return;
    }

    if (atomic_offsets_ == nullptr) {
        atomic_offsets_ =
            arena_.Make<std::pmr::vector<std::pair<unsigned, int>>>(arena_.Resource());
    }
    auto& offsets = *atomic_offsets_;
    auto  entry   = std::find_if(offsets.begin(), offsets.end(), [binding](const auto& slot) {
        return slot.first == binding;
    });
    if (entry == offsets.end()) {
        offsets.emplace_back(binding, 0);
        entry = offsets.end() - 1;
    }
    if (!object) {
        entry->second = q.layout_offset_;
        return;
    }

    const auto offset        = q.layout_offset_ < 0 ? entry->second : q.layout_offset_;
    q.layout_offset_         = offset;
    constexpr unsigned max   = std::numeric_limits<int>::max();
    unsigned           bytes = 4;
    if (type.array_sizes_ != nullptr) {
        for (const auto& size : type.array_sizes_->sizes_) {
            if (size.size_ == 0 || bytes > max / size.size_) {
                return;
            }
            bytes *= size.size_;
        }
    }
    if (static_cast<unsigned>(offset) <= max - bytes) {
        entry->second = offset + static_cast<int>(bytes);
    }
}

}
