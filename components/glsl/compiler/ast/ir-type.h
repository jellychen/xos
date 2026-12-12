/**
 * @file ir-type.h
 * @brief Preserves complete node type metadata independently of the frontend allocator.
 */

#ifndef GLSL_IR_TYPE_H
#define GLSL_IR_TYPE_H

#include <cstdint>
#include <memory_resource>
#include <string>
#include <vector>
#include "ir-array-sizes.h"
#include "ir-qualifier.h"
#include "ir-sampler.h"
#include "ir-source-location.h"

namespace GLSL {

/**
 * @brief Extended SPIR-V type information defined in ir-spirv.h.
 */
struct IrSpirvType;

/**
 * @brief Forward declaration for shared and recursive structure/reference type graphs.
 */
struct IrType;

/**
 * @brief Structure member type paired with its original source coordinates.
 */
struct IrTypeLocation {
    /**
     * @brief Borrowed complete member type; shared graph identity is retained.
     */
    IrType* type_ = nullptr;

    /**
     * @brief Original source location of the structure member.
     */
    IrSourceLocation location_ = {};
};

/**
 * @brief Parameterized cooperative matrix, vector, tensor or SPIR-V type data.
 */
struct IrTypeParameters {
    /**
     * @brief Parameterized scalar component type.
     */
    IrBasicType basic_type_ = IrBasicType::EbtVoid;

    /**
     * @brief Borrowed parameter dimensions and specialization expressions.
     */
    IrArraySizes* array_sizes_ = nullptr;

    /**
     * @brief Borrowed explicit SPIR-V parameter type.
     */
    IrSpirvType* spirv_type_ = nullptr;
};

/**
 * @brief Complete TType data; borrowed graph links must outlive every referencing node.
 */
struct IrType {
    /**
     * @brief Scalar, opaque, structure, block, reference or extension type.
     */
    IrBasicType basic_type_ = IrBasicType::EbtVoid;

    /**
     * @brief Scalar or vector width; vector1_ disambiguates width one.
     */
    std::uint32_t vector_size_ = 1;

    /**
     * @brief Matrix column count, or zero for a nonmatrix.
     */
    std::uint32_t matrix_cols_ = 0;

    /**
     * @brief Matrix row count, or zero for a nonmatrix.
     */
    std::uint32_t matrix_rows_ = 0;

    /**
     * @brief Distinguishes a one-component vector from a scalar.
     */
    bool vector1_ = false;

    /**
     * @brief NV cooperative matrix flag.
     */
    bool coopmat_nv_ = false;

    /**
     * @brief KHR cooperative matrix flag.
     */
    bool coopmat_khr_ = false;

    /**
     * @brief KHR matrix use: A, B or accumulator.
     */
    std::uint32_t coopmat_khr_use_ = 0;

    /**
     * @brief Whether the matrix use has been assigned.
     */
    bool coopmat_khr_use_valid_ = false;

    /**
     * @brief NV cooperative vector flag.
     */
    bool coopvec_nv_ = false;

    /**
     * @brief QCOM tile attachment flag.
     */
    bool tile_attachment_qcom_ = false;

    /**
     * @brief ARM tensor rank; zero means not a tensor.
     */
    std::uint32_t tensor_rank_arm_ = 0;

    /**
     * @brief Complete storage, memory, precision, layout and decoration data.
     */
    IrQualifier qualifier_ = {};

    /**
     * @brief Borrowed array dimensions; null means a nonarray type.
     */
    IrArraySizes* array_sizes_ = nullptr;

    /**
     * @brief Borrowed structure/block members; null for other basic types.
     */
    std::pmr::vector<IrTypeLocation>* structure_ = nullptr;

    /**
     * @brief Borrowed reference target; null unless basic_type_ is EbtReference.
     */
    IrType* referent_type_ = nullptr;

    /**
     * @brief Borrowed mutable member name; null means absent.
     */
    const std::string* field_name_ = nullptr;

    /**
     * @brief Borrowed mutable structure type name; null means absent.
     */
    const std::string* type_name_ = nullptr;

    /**
     * @brief Complete sampler/image/texture subtype information.
     */
    IrSampler sampler_ = {};

    /**
     * @brief Borrowed parameterized type arguments.
     */
    IrTypeParameters* type_parameters_ = nullptr;

    /**
     * @brief Borrowed spirv_type instruction and parameters.
     */
    IrSpirvType* spirv_type_ = nullptr;
};

}  // namespace GLSL

#endif
