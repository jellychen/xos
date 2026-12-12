/**
 * @file fields.h
 * @brief Defines the field order and defaults of the version-one AST wire format.
 */

#ifndef GLSL_AST_BUNDLE_FIELDS_H
#define GLSL_AST_BUNDLE_FIELDS_H

#include "../ir-nodes.h"
#include <cstdint>
#include <type_traits>

namespace GLSL {
namespace AstBundleFormat {

/**
 * @brief Encodes changes from documented AST defaults as a presence mask and ordered values.
 * @tparam Archive Wire reader or writer.
 * @tparam Object Record containing the fields.
 * @param archive Active binary archive.
 * @param object Record being transferred.
 * @param members Ordered fields covered by this mask. Changed Boolean fields need no value bytes.
 */
template <typename Archive, typename Object, typename... Members>
void Fields(Archive& archive, Object& object, Members... members) {
    using T = std::remove_cv_t<Object>;
    static_assert(sizeof...(members) != 0 && sizeof...(members) < 64);
    static const T defaults{};

    std::uint64_t mask = 0;
    if constexpr (Archive::kReading) {
        mask = archive.Mask(sizeof...(members));
    } else {
        std::size_t index = 0;
        ((mask |= static_cast<std::uint64_t>(object.*members != defaults.*members) << index++),
         ...);
        archive.Number(mask);
    }

    std::size_t index    = 0;
    const auto  transfer = [&](auto member) {
        using Field = std::decay_t<decltype(object.*member)>;
        if ((mask & (std::uint64_t{1} << index++)) != 0) {
            if constexpr (std::is_same_v<Field, bool>) {
                if constexpr (Archive::kReading) {
                    object.*member = !(defaults.*member);
                }
            } else {
                archive.Value(object.*member);
            }
        }
    };
    (transfer(members), ...);
}

/**
 * @brief Transfers a logical source location independently of physical byte offsets.
 * @param archive Active binary archive.
 * @param location Logical file, source number, line and column.
 */
template <typename A, typename T>
void Location(A& archive, T& location) {
    using L = IrSourceLocation;
    Fields(archive, location, &L::name_, &L::string_, &L::line_, &L::column_);
}

/**
 * @brief Transfers the logical location and physical byte range of a node or edge.
 * @param archive Active binary archive.
 * @param node Semantic node or physical occurrence.
 */
template <typename A, typename T>
void Position(A& archive, T& node) {
    using S = IrSourceSpan;
    Location(archive, node.location_);
    Fields(archive, node.span_, &S::offset_, &S::length_);
}

/**
 * @brief Transfers qualified type properties in fixed order with default elision.
 * @param archive Active binary archive.
 * @param qualifier Complete AST qualifier.
 */
template <typename A, typename T>
void Qualifier(A& archive, T& qualifier) {
    using Q = IrQualifier;
    Fields(
        archive,
        qualifier,
        &Q::semantic_name_,
        &Q::storage_,
        &Q::built_in_,
        &Q::declared_built_in_,
        &Q::precision_,
        &Q::invariant_,
        &Q::centroid_,
        &Q::smooth_,
        &Q::flat_,
        &Q::spec_constant_,
        &Q::non_uniform_,
        &Q::explicit_offset_,
        &Q::default_block_,
        &Q::no_contraction_,
        &Q::nopersp_,
        &Q::explicit_interp_,
        &Q::pervertex_nv_,
        &Q::pervertex_ext_,
        &Q::per_primitive_nv_,
        &Q::per_view_nv_,
        &Q::per_task_nv_,
        &Q::patch_,
        &Q::sample_,
        &Q::restrict_,
        &Q::readonly_,
        &Q::writeonly_,
        &Q::coherent_,
        &Q::volatil_,
        &Q::nontemporal_,
        &Q::devicecoherent_,
        &Q::queuefamilycoherent_,
        &Q::workgroupcoherent_,
        &Q::subgroupcoherent_,
        &Q::shadercallcoherent_,
        &Q::nonprivate_,
        &Q::null_init_,
        &Q::spirv_by_reference_,
        &Q::spirv_literal_,
        &Q::non_coherent_color_attachment_read_,
        &Q::non_coherent_depth_attachment_read_,
        &Q::non_coherent_stencil_attachment_read_,
        &Q::layout_matrix_,
        &Q::layout_packing_,
        &Q::layout_offset_);
    Fields(
        archive,
        qualifier,
        &Q::layout_align_,
        &Q::layout_location_,
        &Q::layout_component_,
        &Q::layout_set_,
        &Q::layout_binding_,
        &Q::layout_index_,
        &Q::layout_stream_,
        &Q::layout_xfb_buffer_,
        &Q::layout_xfb_stride_,
        &Q::layout_xfb_offset_,
        &Q::layout_attachment_,
        &Q::layout_spec_constant_id_,
        &Q::layout_buffer_reference_align_,
        &Q::layout_format_,
        &Q::layout_push_constant_,
        &Q::layout_buffer_reference_,
        &Q::layout_passthrough_,
        &Q::layout_viewport_relative_,
        &Q::layout_secondary_viewport_relative_offset_,
        &Q::layout_shader_record_,
        &Q::layout_full_quads_,
        &Q::layout_quad_deriv_,
        &Q::layout_hit_object_shader_record_nv_,
        &Q::spirv_storage_class_,
        &Q::spirv_decorate_,
        &Q::layout_bindless_sampler_,
        &Q::layout_bindless_image_,
        &Q::layout_tile_attachment_qcom_,
        &Q::origin_upper_left_,
        &Q::pixel_center_integer_,
        &Q::layout_override_coverage_,
        &Q::fragment_depth_,
        &Q::fragment_stencil_);
}

/**
 * @brief Transfers one non-array type together with references to its shared payloads.
 * @param archive Active binary archive.
 * @param type Detached or node-owned AST type.
 */
template <typename A, typename T>
void Type(A& archive, T& type) {
    using V = IrType;
    using S = IrSampler;
    Fields(
        archive,
        type,
        &V::basic_type_,
        &V::vector_size_,
        &V::matrix_cols_,
        &V::matrix_rows_,
        &V::vector1_,
        &V::coopmat_nv_,
        &V::coopmat_khr_,
        &V::coopmat_khr_use_,
        &V::coopmat_khr_use_valid_,
        &V::coopvec_nv_,
        &V::tile_attachment_qcom_,
        &V::tensor_rank_arm_,
        &V::array_sizes_,
        &V::structure_,
        &V::referent_type_,
        &V::field_name_,
        &V::type_name_,
        &V::type_parameters_,
        &V::spirv_type_);
    Qualifier(archive, type.qualifier_);
    Fields(
        archive,
        type.sampler_,
        &S::type_,
        &S::dim_,
        &S::arrayed_,
        &S::shadow_,
        &S::ms_,
        &S::image_,
        &S::combined_,
        &S::sampler_,
        &S::tile_qcom_,
        &S::vector_size_,
        &S::struct_return_index_,
        &S::external_,
        &S::yuv_);
}

/**
 * @brief Transfers an explicit SPIR-V instruction referenced by a type or operation.
 * @param archive Active binary archive.
 * @param instruction Borrowed set name and instruction number.
 */
template <typename A, typename T>
void Instruction(A& archive, T& instruction) {
    using I = IrSpirvInstruction;
    Fields(archive, instruction, &I::set_, &I::id_);
}

/**
 * @brief Transfers fields specific to each concrete semantic node family.
 * @param archive Active binary archive.
 * @param node Semantic node whose payload follows its directory entry.
 */
template <typename A, typename T>
void Node(A& archive, T& node) {
    using K = IrNodeKind;
    Position(archive, node);
    switch (node.GetKind()) {
    case K::SYMBOL: {
        using S      = IrSymbol;
        auto& symbol = *node.template As<S>();
        Fields(
            archive,
            symbol,
            &S::id_,
            &S::flatten_subset_,
            &S::name_,
            &S::stage_,
            &S::redeclaration_,
            &S::mangled_name_,
            &S::const_subtree_);
        archive.ConstantArray(symbol.const_array_);
        break;
    }
    case K::CONSTANT_UNION: {
        using C = IrConstantUnion;
        Fields(archive, *node.template As<C>(), &C::literal_);
        break;
    }
    case K::UNARY: {
        using U     = IrUnary;
        auto& unary = *node.template As<U>();
        Fields(archive, unary, &U::op_, &U::operation_precision_);
        Instruction(archive, unary.spirv_inst_);
        break;
    }
    case K::BINARY: {
        using B = IrBinary;
        Fields(archive, *node.template As<B>(), &B::op_, &B::operation_precision_);
        break;
    }
    case K::AGGREGATE: {
        using G         = IrAggregate;
        auto& aggregate = *node.template As<G>();
        Fields(
            archive,
            aggregate,
            &G::op_,
            &G::operation_precision_,
            &G::syntax_,
            &G::name_,
            &G::user_defined_,
            &G::builtin_output_argument_,
            &G::resolved_function_,
            &G::optimize_,
            &G::debug_,
            &G::spirv_module_,
            &G::link_type_,
            &G::initializer_no_contraction_);
        archive.Sequence(aggregate.qualifier_);
        archive.Pragmas(aggregate.pragma_table_);
        Instruction(archive, aggregate.spirv_inst_);
        Location(archive, aggregate.end_location_);
        break;
    }
    case K::SELECTION: {
        using S = IrSelection;
        Fields(
            archive, *node.template As<S>(), &S::short_circuit_, &S::flatten_, &S::dont_flatten_);
        break;
    }
    case K::SWITCH: {
        using S = IrSwitch;
        Fields(archive, *node.template As<S>(), &S::flatten_, &S::dont_flatten_);
        break;
    }
    case K::LOOP: {
        using L = IrLoop;
        Fields(
            archive,
            *node.template As<L>(),
            &L::first_,
            &L::unroll_,
            &L::dont_unroll_,
            &L::dependency_,
            &L::min_iterations_,
            &L::max_iterations_,
            &L::iteration_multiple_,
            &L::peel_count_,
            &L::partial_count_);
        break;
    }
    case K::BRANCH: {
        using B = IrBranch;
        Fields(archive, *node.template As<B>(), &B::flow_op_);
        break;
    }
    case K::METHOD: {
        using M = IrMethod;
        Fields(archive, *node.template As<M>(), &M::method_, &M::link_type_);
        break;
    }
    case K::CHILD_OCCURRENCE: break;
    }
    archive.Children(node);
}

/**
 * @brief Transfers specialization-aware array dimensions.
 * @param archive Active binary archive.
 * @param array Shape record.
 */
template <typename A, typename T>
void Array(A& archive, T& array) {
    using D = IrArraySizes;
    using E = IrArraySize;
    Fields(archive, array, &D::implicit_array_size_, &D::implicitly_sized_, &D::variably_indexed_);
    archive.Sequence(
        array.sizes_, [&](auto& dimension) { Fields(archive, dimension, &E::size_, &E::node_); });
}

/**
 * @brief Transfers structure members in source order, including their original locations.
 * @param archive Active binary archive.
 * @param structure Ordered AST member list.
 */
template <typename A, typename T>
void Structure(A& archive, T& structure) {
    archive.Sequence(structure, [&](auto& member) {
        archive.Value(member.type_);
        Location(archive, member.location_);
    });
}

/**
 * @brief Transfers shader-scope SPIR-V declarations and execution modes.
 * @param archive Active binary archive.
 * @param module Module metadata.
 */
template <typename A, typename T>
void Module(A& archive, T& module) {
    // The PMR record has no default constructor. All three flags are independently packed.
    archive.Flags(
        module.vulkan_memory_model_, module.replicated_composites_, module.invariant_outputs_);
    archive.Set(module.requirements_.extensions_);
    archive.Set(module.requirements_.capabilities_);
    archive.Operands(module.execution_modes_.modes_);
    archive.Operands(module.execution_modes_.mode_ids_);
}

/**
 * @brief Transfers all three SPIR-V decoration forms.
 * @param archive Active binary archive.
 * @param decorate Decoration metadata.
 */
template <typename A, typename T>
void Decorate(A& archive, T& decorate) {
    archive.Operands(decorate.decorates_);
    archive.Operands(decorate.decorate_ids_);
    archive.Operands(decorate.decorate_strings_);
}

/**
 * @brief Transfers explicit SPIR-V type operands with their variant tags.
 * @param archive Active binary archive.
 * @param type SPIR-V type record.
 */
template <typename A, typename T>
void SpirvType(A& archive, T& type) {
    Instruction(archive, type.spirv_inst_);
    archive.Sequence(type.type_params_, [&](auto& operand) { archive.Variant(operand); });
}

}
}

#endif
