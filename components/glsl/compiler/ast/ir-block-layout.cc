/**
 * @file ir-block-layout.cc
 * @brief Computes alignment and occupied bytes for standard buffer layouts.
 */

#include "ir-block-layout.h"
#include "ir-typed.h"

#include <algorithm>
#include <limits>

namespace GLSL {

namespace {

using B                   = IrBasicType;
using M                   = IrLayoutMatrix;
using P                   = IrLayoutPacking;
constexpr auto kMaxOffset = static_cast<std::uint64_t>(std::numeric_limits<int>::max());

/**
 * @brief Measures the component width for the supported physical scalar types.
 * @param type Ordinary scalar, vector or matrix element type.
 * @return Storage width in bytes, or zero for an unsupported type.
 */
constexpr unsigned ComponentBytes(B type) noexcept {
    switch (type) {
    case B::EbtFloatE5M2:
    case B::EbtFloatE4M3:
    case B::EbtInt8:
    case B::EbtUint8:     return 1;
    case B::EbtFloat16:
    case B::EbtBFloat16:
    case B::EbtInt16:
    case B::EbtUint16:    return 2;
    case B::EbtFloat:
    case B::EbtInt:
    case B::EbtUint:
    case B::EbtBool:      return 4;
    case B::EbtDouble:
    case B::EbtInt64:
    case B::EbtUint64:
    case B::EbtReference: return 8;
    default:              return 0;
    }
}

}

/**
 * @brief Sizes a standard buffer layout without materializing an expanded array or type graph.
 * @param type Member type at this level.
 * @param packing Effective block packing.
 * @param matrix Inherited matrix orientation, before applying a member override.
 * @param remaining Limits expanded traversal of repeatedly nested structure types.
 * @return Natural layout, with zero alignment when the shape is unresolved or too large.
 */
IrBlockLayout
IrBlockLayout::Measure(const IrType& type, P packing, M matrix, unsigned& remaining) noexcept {
    if (remaining == 0 || type.type_parameters_ != nullptr) {
        return {};
    }
    --remaining;

    const bool std140 = packing == P::ElpStd140;
    const bool scalar = packing == P::ElpScalar;
    if (type.qualifier_.layout_matrix_ != M::ElmNone) {
        matrix = type.qualifier_.layout_matrix_;
    }

    IrBlockLayout result;
    if (type.basic_type_ == B::EbtStruct) {
        if (type.structure_ == nullptr || type.structure_->empty()) {
            return {};
        }
        result.alignment_ = std140 ? 16 : 1;
        for (const auto& member : *type.structure_) {
            if (member.type_ == nullptr) {
                return {};
            }
            const auto child = Measure(*member.type_, packing, matrix, remaining);
            if (child.alignment_ == 0) {
                return {};
            }

            result.alignment_ = std::max(result.alignment_, child.alignment_);
            result.bytes_     = Align(result.bytes_, child.alignment_) + child.bytes_;
            if (result.bytes_ > kMaxOffset) {
                return {};
            }
        }
        if (!scalar) {
            result.bytes_ = Align(result.bytes_, result.alignment_);
        }
    } else {
        const auto component = ComponentBytes(type.basic_type_);
        if (component == 0) {
            return {};
        }
        const bool rows  = matrix == M::ElmRowMajor;
        const auto major = rows ? type.matrix_rows_ : type.matrix_cols_;
        const auto width = major == 0 ? type.vector_size_
                           : rows     ? type.matrix_cols_
                                      : type.matrix_rows_;
        if (width == 0 || width > 4 || major > 4) {
            return {};
        }

        const auto alignment_width = scalar ? 1 : width == 3 ? 4 : width;
        result                     = {component * alignment_width, component * width};
        if (major != 0) {
            if (std140) {
                result.alignment_ = std::max<std::uint64_t>(16, result.alignment_);
            }
            result.bytes_ = Align(result.bytes_, result.alignment_) * major;
        }
    }

    if (type.array_sizes_ != nullptr) {
        const auto& sizes = type.array_sizes_->sizes_;
        for (auto dim = sizes.rbegin(); dim != sizes.rend(); ++dim) {
            if (dim->node_ != nullptr &&
                (dim->size_ == 0 || dim->node_->type_.qualifier_.spec_constant_)) {
                return {};
            }
            if (std140) {
                result.alignment_ = std::max<std::uint64_t>(16, result.alignment_);
            }
            const auto count = std::max(dim->size_, 1u);
            const auto step  = Align(result.bytes_, result.alignment_);
            if (step > kMaxOffset / count) {
                return {};
            }
            result.bytes_ = scalar ? step * (count - 1) + result.bytes_ : step * count;
        }
    }
    return result.bytes_ <= kMaxOffset ? result : IrBlockLayout{};
}

}
