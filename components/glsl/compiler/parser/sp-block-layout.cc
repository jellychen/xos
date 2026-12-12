/**
 * @file sp-block-layout.cc
 * @brief Resolves storage layouts and interstage locations for declared blocks.
 */

#include "sp-state.h"
#include "../ast/ir-block-layout.h"

#include <algorithm>
#include <limits>

namespace GLSL {

namespace {

using B = IrBasicType;
using M = IrLayoutMatrix;
using P = IrLayoutPacking;
using Q = IrStorageQualifier;

constexpr auto kNoLocation = IrQualifier{}.layout_location_;
constexpr auto kMaxOffset  = static_cast<std::uint64_t>(std::numeric_limits<int>::max());

/**
 * @brief Maps block storage to the corresponding default layout slot.
 * @param storage Storage class of the block or standalone qualifier.
 * @return Layout slot, or three when the storage class has no offset layout defaults.
 */
constexpr unsigned LayoutSlot(Q storage) noexcept {
    switch (storage) {
    case Q::EvqUniform: return 0;
    case Q::EvqBuffer:  return 1;
    case Q::EvqShared:  return 2;
    default:            return 3;
    }
}

/**
 * @brief Counts the consecutive locations consumed by a block field.
 * @param type Member type, including any array dimensions.
 * @param vertex_input Whether a wide double vector uses one vertex input location.
 * @param remaining Limits expanded traversal of repeated structure types.
 * @return Location count, capped at the unrepresentable-location sentinel.
 */
unsigned LocationCount(const IrType& type, bool vertex_input, unsigned& remaining) noexcept {
    if (remaining == 0) {
        return kNoLocation;
    }
    --remaining;

    unsigned count = 0;
    if (type.structure_ != nullptr) {
        for (const auto& member : *type.structure_) {
            count += LocationCount(*member.type_, vertex_input, remaining);
            if (count >= kNoLocation) {
                return kNoLocation;
            }
        }
    } else {
        const auto width   = type.matrix_cols_ == 0 ? type.vector_size_ : type.matrix_rows_;
        const auto columns = std::max(type.matrix_cols_, 1u);
        count = columns * (type.basic_type_ == B::EbtDouble && width > 2 && !vertex_input ? 2 : 1);
    }
    if (type.array_sizes_ != nullptr) {
        for (const auto& dim : type.array_sizes_->sizes_) {
            const auto length = std::max(dim.size_, 1u);
            if (count > kNoLocation / length) {
                return kNoLocation;
            }
            count *= length;
        }
    }
    return count;
}

}

/**
 * @brief Remembers matrix order and packing independently for each block storage class.
 * @param qualifier Global standalone layout declaration.
 */
void ParserState::RememberBlockLayout(const IrQualifier& qualifier) noexcept {
    const auto slot = LayoutSlot(qualifier.storage_);
    if (slot == block_matrix_.size()) {
        return;
    }
    if (qualifier.layout_matrix_ != M::ElmNone) {
        block_matrix_[slot] = qualifier.layout_matrix_;
    }
    if (qualifier.layout_packing_ != P::ElpNone) {
        block_packing_[slot] = qualifier.layout_packing_;
    }
}

/**
 * @brief Resolves layout metadata before declaring the block instance or binding its members.
 * @param block Parsed interface block whose field types receive the effective layout.
 */
void ParserState::NormalizeBlockLayout(IrType& block) const noexcept {
    auto&       q                 = block.qualifier_;
    const auto  slot              = LayoutSlot(q.storage_);
    const auto& fields            = *block.structure_;
    const bool  inherited_packing = q.layout_packing_ == P::ElpNone && !q.layout_push_constant_ &&
                                   !q.layout_shader_record_ && !q.per_task_nv_;
    if (slot < block_matrix_.size()) {
        if (q.layout_matrix_ == M::ElmNone) {
            q.layout_matrix_ = block_matrix_[slot];
        }
    }
    if (q.layout_packing_ == P::ElpNone) {
        if (q.layout_push_constant_ || q.layout_shader_record_ || q.per_task_nv_) {
            q.layout_packing_ = P::ElpStd430;
        } else if (slot < block_packing_.size()) {
            q.layout_packing_ = block_packing_[slot];
        }
    }

    // A block with member locations exposes locations on each member rather than on the block.
    const bool locate = std::any_of(fields.begin(), fields.end(), [](const IrTypeLocation& member) {
        return member.type_->qualifier_.layout_location_ != kNoLocation;
    });
    auto       next_location = q.layout_location_;
    if (locate) {
        q.layout_location_ = kNoLocation;
    }
    const bool vertex_input =
        stage_ == IrShaderStage::EShLangVertex && q.storage_ == Q::EvqVaryingIn;
    const auto packing = q.layout_packing_;
    bool       fixed   = (slot < block_matrix_.size() || q.per_task_nv_) &&
                 (packing == P::ElpStd140 || packing == P::ElpStd430 || packing == P::ElpScalar);
    std::uint64_t next_offset = 0;
    unsigned      remaining   = 16384;
    for (const auto& field : fields) {
        auto& member = field.type_->qualifier_;
        if (member.layout_matrix_ == M::ElmNone) {
            member.layout_matrix_ = q.layout_matrix_;
        }
        if (member.layout_packing_ == P::ElpNone) {
            member.layout_packing_ = packing;
        }
        if (member.layout_align_ < 0) {
            member.layout_align_ = q.layout_align_;
        }
        if (locate) {
            if (member.layout_location_ == kNoLocation) {
                member.layout_location_ = std::min(next_location, kNoLocation);
            }
            next_location =
                member.layout_location_ + LocationCount(*field.type_, vertex_input, remaining);
        }
        if (fixed) {
            const auto layout =
                IrBlockLayout::Measure(*field.type_, packing, q.layout_matrix_, remaining);
            if (layout.alignment_ == 0) {
                fixed = false;
                continue;
            }
            const auto requested_alignment =
                static_cast<unsigned>(std::max(member.layout_align_, 0));
            auto       offset    = next_offset;
            const auto alignment = std::max<std::uint64_t>(layout.alignment_, requested_alignment);
            if (member.layout_offset_ >= 0) {
                const auto requested = static_cast<unsigned>(member.layout_offset_);
                if (inherited_packing) {
                    // An explicit offset in an inherited layout is already a byte position.
                    next_offset = requested + layout.bytes_;
                    continue;
                }
                // SPIR-V allows explicitly packed members to be placed out of declaration order.
                offset = target_ == GLSL_TARGET_SOURCE ? std::max<std::uint64_t>(offset, requested)
                                                       : requested;
            }
            const auto aligned = IrBlockLayout::Align(offset, alignment);
            if (aligned > kMaxOffset) {
                fixed = false;
                continue;
            }
            member.layout_offset_ = static_cast<int>(aligned);
            next_offset           = aligned + layout.bytes_;
        }
    }
}

/**
 * @brief Measures the distance between adjacent physical buffer references.
 * @param reference Scalar reference whose layout has already been resolved.
 * @return Byte stride, or zero for a forward declaration or unresolved layout.
 */
std::uint64_t ParserState::BufferReferenceStride(const IrType& reference) const noexcept {
    const auto* block = reference.referent_type_;
    if (block == nullptr || block->structure_ == nullptr || block->structure_->empty()) {
        return 0;
    }
    const auto* last = block->structure_->back().type_;
    if (last == nullptr || last->qualifier_.layout_offset_ < 0 ||
        (last->array_sizes_ != nullptr && last->array_sizes_->sizes_.front().size_ == 0)) {
        return 0;
    }
    unsigned   remaining = 16384;
    const auto layout    = IrBlockLayout::Measure(
        *last, block->qualifier_.layout_packing_, block->qualifier_.layout_matrix_, remaining);
    if (layout.alignment_ == 0) {
        return 0;
    }
    const auto exponent  = block->qualifier_.layout_buffer_reference_align_;
    const auto alignment = exponent < 32 ? (std::uint64_t{1} << exponent) : 16;
    return IrBlockLayout::Align(
        static_cast<unsigned>(last->qualifier_.layout_offset_) + layout.bytes_, alignment);
}

}
