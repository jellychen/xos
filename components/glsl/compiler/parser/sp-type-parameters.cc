/**
 * @file sp-type-parameters.cc
 * @brief Parses a parameterized type's element type and angle-bracket argument list.
 */

#include "sp-state.h"
#include "sp-constant-value.h"

namespace GLSL {

/**
 * @brief Reads a leading element type when present, followed by unary constant expressions.
 * @param type Source type receiving ordered syntax and normalized parameter metadata.
 */
void ParserState::ParseTypeParameters(IrAggregate& type) {
    using K                  = LexTokenKind;
    const auto open          = Require(K::LESS);
    auto*      syntax        = Aggregate(open, IrSyntaxKind::TYPE_PARAMETERS);
    auto*      parameters    = arena_.Make<IrTypeParameters>();
    parameters->array_sizes_ = arena_.Make<IrArraySizes>(arena_.Resource());
    auto& dimensions         = parameters->array_sizes_->sizes_;
    if (type.type_.coopmat_khr_ || type.type_.coopmat_nv_) {
        dimensions.reserve(4);
    }
    const bool has_element_type = NamesType(current_);
    bool       has_values       = true;
    if (has_element_type) {
        auto* element           = ParseTypeSpecifier(false);
        parameters->basic_type_ = element->type_.basic_type_;
        parameters->spirv_type_ = element->type_.spirv_type_;
        Attach(*syntax, element);
        has_values = Match(K::COMMA);
    }

    if (has_values) {
        do {
            auto*      value = ParseUnary();
            unsigned   size  = 0;
            const bool known = SpUnsignedLiteral(value, size);
            if (value->type_.qualifier_.spec_constant_) {
                size = 1;
                if (const auto* symbol = value->As<IrSymbol>(); symbol != nullptr) {
                    SpUnsignedValue(symbol->const_array_, size);
                }
            }
            dimensions.push_back({size, known ? nullptr : value});
            Attach(*syntax, value);
        } while (Match(K::COMMA));
    }

    Require(K::GREATER);
    Finish(*syntax);
    Attach(type, syntax);

    auto& physical_type            = type.type_;
    physical_type.type_parameters_ = parameters;
    if (has_element_type && (physical_type.coopmat_khr_ || physical_type.coopvec_nv_ ||
                             physical_type.tensor_rank_arm_ != 0)) {
        physical_type.basic_type_ = parameters->basic_type_;
        if (parameters->spirv_type_ != nullptr) {
            physical_type.spirv_type_ = parameters->spirv_type_;
        }
        if (physical_type.coopmat_khr_ && dimensions.size() == 4 &&
            dimensions.back().node_ == nullptr) {
            physical_type.coopmat_khr_use_       = dimensions.back().size_;
            physical_type.coopmat_khr_use_valid_ = true;
        }

        if (physical_type.tensor_rank_arm_ != 0 && !dimensions.empty() &&
            dimensions.front().size_ != 0) {
            physical_type.tensor_rank_arm_ = dimensions.front().size_;
        }
    } else if (physical_type.coopmat_nv_ && !dimensions.empty()) {
        // NV takes component width as its first parameter. Retain the
        // written width as part of the type and resolve the scalar type.
        using B             = IrBasicType;
        const auto width    = dimensions.front().size_;
        auto&      basic    = physical_type.basic_type_;
        const auto original = basic;
        if (width == 16) {
            switch (basic) {
            case B::EbtFloat: basic = B::EbtFloat16; break;
            case B::EbtInt:   basic = B::EbtInt16; break;
            case B::EbtUint:  basic = B::EbtUint16; break;
            default:          break;
            }
        } else if (width == 8) {
            if (basic == B::EbtInt) {
                basic = B::EbtInt8;
            } else if (basic == B::EbtUint) {
                basic = B::EbtUint8;
            }
        }
        if (basic != original) {
            // The explicit component width replaces the original scalar precision.
            physical_type.qualifier_.precision_ = IrPrecisionQualifier::EpqNone;
        }
    }
}

}
