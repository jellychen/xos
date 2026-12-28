/**
 * @file view-compiler.h
 * @brief Track ray-dependent expressions independently from UV texture bindings.
 */

#ifndef NXR_NERION_RENDER_SVM_VIEW_COMPILER_H
#define NXR_NERION_RENDER_SVM_VIEW_COMPILER_H

#include "compiler.h"
#include "closure-branch.h"
#include "nodes/inputs.h"
#include "view-response.h"
#include "signal-domain.h"
#include "signal-use.h"

#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Nerion::Detail {

struct CompiledGraph;

/**
 * @brief Lower view-dependent edges into compact material parameters.
 * @details Construct once per graph compilation. Each key includes the source socket
 * so both Layer Weight outputs may feed different inputs of the same closure.
 */
class ViewCompiler final {
public:

    /**
     * @brief Retain a single rendering mode for every weight, leaf and shared program.
     * @param forward Use the realtime material evaluation rules.
     */
    explicit ViewCompiler(bool forward) noexcept : forward_(forward) {
    }

    /**
     * @brief Select live UV expressions independently of texture-only consumers.
     * @param graph Immutable graph sorted by dependencies.
     * @param uses Reachability and mask ownership for this material variant.
     * @return Execution requirements in dense producer order, empty for nonspatial graphs.
     */
    [[nodiscard]] std::span<const SignalDomain> PlanSignals(
        const CompiledGraph&       graph,
        std::span<const SignalUse> uses);

    /**
     * @brief Emit primary UVs and any requested Generated output in the same program.
     * @param index Dense UV Map or Texture Coordinate node in the current graph.
     * @throws std::domain_error When virtual operand space is exhausted.
     */
    void PrimaryUv(std::size_t index);

    /**
     * @brief Recognize ray-dependent sources and affine color mappings.
     * @param index Dense index of the current instruction.
     * @param inputs Frozen node and previously evaluated operands.
     * @param graph Frozen attribute and layer names shared by both compiler passes.
     * @return True when evaluation must be deferred to the shading point.
     * @throws std::domain_error For unsupported ray-dependent expressions.
     */
    bool Lower(std::size_t index, const Inputs& inputs, const CompiledGraph& graph);

    /**
     * @brief Extract ray-dependent inputs and replace them by neutral multipliers.
     * @param node Local copy of a closure declaration.
     * @return Shared response data or null for ordinary material bindings.
     * @throws std::domain_error For an unsupported destination.
     */
    [[nodiscard]] std::shared_ptr<const ViewResponse> Bind(ShaderNode& node);

    /**
     * @brief Merge compatible scattering channels before emitting register programs.
     * @param inputs Add Shader or Mix Shader and its preceding material operands.
     * @param dynamic Whether a factor varies with the surface point or ray.
     * @return Merged closure or null for a spatial mask to bake.
     * @throws std::domain_error For unsupported opacity or factor bindings.
     */
    [[nodiscard]] std::shared_ptr<MeshStandardMaterial> Layer(const Inputs& inputs, bool dynamic);

    /**
     * @brief Allocate physical registers for final channels of the output surface only.
     * @param surface Final closure owned by this compilation.
     * @throws std::domain_error For executable expressions beyond device limits.
     */
    void Publish(MeshStandardMaterial& surface);

    /**
     * @brief Expose one filtered image to numeric consumers of both output sockets.
     * @param index Dense image node index.
     * @param view Immutable image with the selected UV coordinates and sampler.
     * @param coordinates Borrowed vector socket, null to sample the native image view.
     * @throws std::domain_error For unavailable coordinates or an exhausted virtual address range.
     */
    void Image(
        std::size_t                           index,
        const std::shared_ptr<const Texture>& view,
        const ShaderLink*                     coordinates = nullptr);

    /**
     * @brief Check if a source has a deferred value in either representation.
     * @param link Source node and socket.
     * @return True for dynamic values and compact bindings.
     */
    [[nodiscard]] bool Deferred(const ShaderLink& link) const;

    /**
     * @brief Lower a scalar expression used exclusively by closure weights.
     * @param index Dense output index.
     * @param inputs Scalar node with resolved upstream signals.
     * @param fields Spatial operands baked independently of the incoming ray.
     * @throws std::domain_error For unsupported numeric expressions.
     */
    void LowerWeight(
        std::size_t                                                 index,
        const Inputs&                                               inputs,
        const std::map<ShaderLink, std::shared_ptr<const Texture>>& fields);

    /**
     * @brief Extract the spatial part of a texture multiplied by a per-hit factor.
     * @param factor Original socket driving Mix Shader.
     * @return Spatial source if the input was split, otherwise the original link.
     */
    [[nodiscard]] const ShaderLink& MaskSource(const ShaderLink& factor) const noexcept {
        const auto entry = textures_.find(factor);
        return entry == textures_.end() ? factor : entry->second;
    }

    /**
     * @brief Register a baked mask when the two branches require distinct BSDFs.
     * @param inputs Current spatial mix with two resolved material operands.
     * @param mask Immutable texture used as the scalar weight.
     * @return Layered result or a native texture blend for identical scattering laws.
     * @throws std::domain_error For unsupported masking or excessive program size.
     */
    [[nodiscard]] std::shared_ptr<MeshStandardMaterial> SpatialLayer(
        const Inputs&                         inputs,
        const std::shared_ptr<const Texture>& mask);

private:

    /**
     * @brief Filter image-backed adjustments only for forward draws.
     */
    const bool forward_;

    /**
     * @brief Shared evaluation requirements in dependency order, empty for uniform graphs.
     */
    std::vector<SignalDomain> signals_;

    /**
     * @brief Find a native response slot without binding a UV-only consumer.
     * @param type Material closure name.
     * @param port Input name.
     * @return Native response slot or COUNT for an unsupported destination.
     */
    [[nodiscard]] static ViewResponse::Slot SlotFor(
        std::string_view type,
        std::string_view port) noexcept;

    /**
     * @brief Resolve a deferred input or leave an independent UV consumer for sampling.
     * @param type Material closure name.
     * @param port Input name.
     * @param source Connected producer.
     * @return Native response slot or COUNT for a UV field.
     * @throws std::domain_error For a ray-dependent link with no supported binding.
     */
    [[nodiscard]] ViewResponse::Slot
    Destination(std::string_view type, std::string_view port, const ShaderLink& source) const;

    /**
     * @brief Check whether a UV field and a hit signal can be multiplied at the destination.
     * @param inputs Original expression and its declared operation.
     * @return True for an unclamped binary product with two connected operands.
     */
    [[nodiscard]] static bool SeparableProduct(const Inputs& inputs);

    /**
     * @brief Compile the daylight distribution for a varying surface direction.
     * @param node Frozen sky parameters and optional vector connection.
     * @param forward Select raster angles and signed linear RGB.
     * @return Scene-linear RGB expressions sharing the same angular terms.
     * @throws std::domain_error For a missing fit or an unavailable input expression.
     */
    [[nodiscard]] SvmChannels SkyTexture(const ShaderNode& node, bool forward);

    /**
     * @brief Compile a nonuniform photometric distribution over a live vector.
     * @param profile Measured radiometric intensities in the local photometric frame.
     * @param direction Vector from a material program, not necessarily normalized.
     * @return Nonnegative intensity before the scalar strength multiplier.
     * @throws std::domain_error For an unrepresentable grid or instruction stream.
     */
    [[nodiscard]] SvmValue Photometry(const IesProfile& profile, const SvmChannels& direction);

    /**
     * @brief Emit all named sockets with one shared source binding.
     * @param index Dense node index.
     * @param inputs Requested attribute and domain.
     * @param graph Graph-local attribute table.
     * @param forward Use the raster scalar conversion.
     * @throws std::domain_error If the binding cannot be represented.
     */
    void
    Attribute(std::size_t index, const Inputs& inputs, const CompiledGraph& graph, bool forward);

    /**
     * @brief Lower a space conversion into scalar operations with draw-time coefficients.
     * @param index Frozen destination node.
     * @param inputs Linked or constant input vector and validated properties.
     * @param forward Select direction-based normals for the raster material.
     * @throws std::domain_error If the input cannot be represented by live expressions.
     */
    void VectorTransform(std::size_t index, const Inputs& inputs, bool forward);

    /**
     * @brief Apply a draw-time transform to three existing program operands.
     * @param vector Input components, including any folded literals.
     * @param from Validated source space.
     * @param to Validated destination space.
     * @param type POINT, VECTOR or NORMAL.
     * @param forward Use direction-based normals in the forward variant.
     * @return Transformed scalar operands in axis order.
     * @throws std::domain_error If the program exceeds the virtual address limit.
     */
    [[nodiscard]] SvmChannels Transform(
        SvmChannels      vector,
        std::string_view from,
        std::string_view to,
        std::string_view type,
        bool             forward);

    /**
     * @brief Multiply three live operands by a bound affine matrix.
     * @param vector Source in XYZ order.
     * @param matrix Symbolic matrix slot.
     * @param transpose Transpose only the linear part for normal transformations.
     * @param point Include translation for positional inputs.
     * @return Three transformed lanes.
     * @throws std::domain_error For exhausted virtual operands.
     */
    [[nodiscard]] SvmChannels
    ApplyMatrix(const SvmChannels& vector, ObjectField matrix, bool transpose, bool point);

    /**
     * @brief Compile the radial or UV variant of a tangent input.
     * @param inputs Validated direction, axis and UV name.
     * @param forward Use raster tangent conventions.
     * @param uvLayers Nonempty UV names in the graph's binding order.
     * @return Direction in world coordinates.
     * @throws std::domain_error For exhausted virtual operands.
     */
    [[nodiscard]] SvmChannels
    Tangent(const Inputs& inputs, bool forward, std::span<const std::string> uvLayers);

    /**
     * @brief Resolve a three-channel offset against the UV frame or object axes.
     * @param inputs Color, scale, neutral value and coordinate selector.
     * @param midlevel Shared neutral sample.
     * @param scale Distance per unit of signed displacement.
     * @param forward Select interpolated raster normalization.
     * @return World-space offset operands.
     * @throws std::domain_error If a link cannot be evaluated at a shading point.
     */
    [[nodiscard]] SvmChannels
    VectorDisplacement(const Inputs& inputs, SvmValue midlevel, SvmValue scale, bool forward);

    /**
     * @brief Lower the signed offset along a custom or implicit normal.
     * @param inputs Height node with resolved normal and space selection.
     * @param distance Signed distance after neutral level and scale.
     * @param forward Use forward normal conventions when true.
     * @return Three world-space offset operands.
     * @throws std::domain_error If the normal source cannot be evaluated.
     */
    [[nodiscard]] SvmChannels Displacement(const Inputs& inputs, SvmValue distance, bool forward);

    /**
     * @brief Defer a pair of distinct lobes until the output is published.
     * @param left First borrowed input surface.
     * @param right Second borrowed input surface.
     * @param mix Select complementary weights instead of addition.
     * @param weight Saturated second-branch weight.
     * @return Temporary result retained by the operand table.
     * @throws std::domain_error For independent per-lobe coverage.
     */
    [[nodiscard]] std::shared_ptr<MeshStandardMaterial> Branch(
        const MeshStandardMaterial& left,
        const MeshStandardMaterial& right,
        bool                        mix,
        SvmValue                    weight);

    /**
     * @brief Finish the surviving material channel programs on one leaf.
     * @param surface Standalone closure with virtual terminal references.
     * @param standalone Whether the surface is independent of a closure table.
     * @throws std::domain_error When a program exceeds a device limit.
     */
    void FinishLeaf(MeshStandardMaterial& surface, bool standalone) const;

    /**
     * @brief Deferred mix edges, branch identities and shared UV masks.
     */
    std::vector<ClosureBranch>                  branches_;
    std::set<const MeshStandardMaterial*>       layered_;
    std::vector<std::shared_ptr<const Texture>> masks_;

    /**
     * @brief Signals requiring a closure mask table even on a shared diffuse surface.
     */
    std::set<ShaderNodeId> masked_weights_;

    /**
     * @brief Allocate one binding per immutable texture view.
     * @param view Image retained by this compilation.
     * @return Exact floating-point table index used by both sampling modes.
     */
    [[nodiscard]] float ImageIndex(const std::shared_ptr<const Texture>& view);

    /**
     * @brief Reserve one view for the projected depth, placement IDs and world normals.
     * @return Compactible index, distinct from ordinary AO depth even in the same graph.
     */
    [[nodiscard]] unsigned RaycastIndex();

    /**
     * @brief Placeholder allocated only for raster graphs with material ray queries.
     */
    std::shared_ptr<const Texture> raycast_view_;

    /**
     * @brief Intern one scalar texture and emit its dynamic read.
     * @param mask Immutable image in the graph's UV frame.
     * @param channel Component index in RGBA order.
     * @return Virtual operand shared across all expressions that read this field.
     */
    [[nodiscard]] SvmValue Mask(const std::shared_ptr<const Texture>& mask, unsigned channel = 0);

    /**
     * @brief Materialize a compact source only when consumed by another operation.
     * @param link Previously lowered output.
     * @return Three component expressions sharing virtual producers.
     * @throws std::domain_error For a normal or spatial binding unavailable to the program.
     */
    [[nodiscard]] SvmChannels Read(const ShaderLink& link);

    /**
     * @brief Recover a closure multiplier or a numeric source for further operations.
     * @param term Binding with any program reference still in virtual coordinates.
     * @return Per-channel expressions without an intermediate return.
     * @throws std::domain_error For unsupported shading frames.
     */
    [[nodiscard]] SvmChannels Expand(const ViewResponse::Term& term);

    /**
     * @brief Convert a signal to a scalar using its socket domain.
     * @param link Dynamic producer and socket.
     * @return Scalar expression in scene-linear units.
     * @throws std::domain_error For an unsupported producer.
     */
    [[nodiscard]] SvmValue Scalar(const ShaderLink& link);

    /**
     * @brief Project an authored normal onto the direction toward the previous vertex.
     * @param axis World-space components of the supplied normal.
     * @return Absolute cosine used by Fresnel and Layer Weight.
     * @throws std::domain_error For a program exceeding the virtual address limit.
     */
    [[nodiscard]] SvmValue ProjectNormal(const SvmChannels& axis);

    /**
     * @brief Translate color adjustments and piecewise curves into shared register expressions.
     * @param index Dense output node index.
     * @param inputs Active input bindings and previously resolved values.
     * @return True when this operation was lowered.
     * @throws std::domain_error For unsupported operands or instruction exhaustion.
     */
    [[nodiscard]] bool ColorAdjustment(std::size_t index, const Inputs& inputs);

    /**
     * @brief Translate coordinate mapping, vector rotation and normal projection into shared
     * register expressions.
     * @param index Dense output node index.
     * @param inputs Active input bindings and previously resolved values.
     * @return True when this operation was lowered.
     * @throws std::domain_error For unsupported operands or instruction exhaustion.
     */
    [[nodiscard]] bool SpatialNodes(std::size_t index, const Inputs& inputs);

    /**
     * @brief Lower a numeric operator to shared component expressions.
     * @param index Dense output index.
     * @param inputs Current node and all prior uniforms.
     * @param fields Scalar input expressions that include a sampled UV field.
     * @return True for a supported operator.
     * @throws std::domain_error For unsupported dynamic settings.
     */
    [[nodiscard]] bool Numeric(
        std::size_t                           index,
        const Inputs&                         inputs,
        const std::map<ShaderLink, SvmValue>& fields = {});

    /**
     * @brief Compile a ramp as shared piecewise interpolation weights.
     * @param index Dense ramp index.
     * @param inputs Ramp configuration and uniform values.
     * @param factor Dynamic position.
     * @throws std::domain_error For an invalid program.
     */
    void Ramp(std::size_t index, const Inputs& inputs, SvmValue factor);

    /**
     * @brief Lowered numeric components indexed by the full output identity.
     */
    std::map<ShaderLink, SvmChannels> values_;

    /**
     * @brief Delay selection of Light Path instructions until a socket is consumed.
     */
    std::set<ShaderNodeId> paths_;

    /**
     * @brief Cache implicit color and vector conversions across consumers.
     */
    std::map<ShaderLink, SvmValue> scalars_;

    /**
     * @brief Fold a fixed color interpolation into a response term.
     * @param index Dense output index.
     * @param inputs Mix or ramp with a ray-dependent factor.
     * @param term Previously compiled expression.
     * @throws std::domain_error If the mapping is nonlinear or texture-dependent.
     */
    void Remap(std::size_t index, const Inputs& inputs, ViewResponse::Term term);

    /**
     * @brief Transform rest position to normalized texture space at the hit.
     * @return One affine expression per component, shared across material outputs.
     * @throws std::domain_error When the virtual instruction range is exhausted.
     */
    [[nodiscard]] SvmChannels Generated();

    /**
     * @brief Sparse ray-dependent outputs in topological order, empty for conventional graphs.
     */
    std::map<ShaderLink, ViewResponse::Term> terms_;

    /**
     * @brief Virtual expressions awaiting the final material channel selection.
     */
    SvmCompiler compiler_;

    /**
     * @brief UV factors detached from a terminal product and restored on the closure.
     * @details The material's ordinary texture slot applies this factor after the ray gain.
     */
    std::map<ShaderLink, ShaderLink> textures_;

    /**
     * @brief Spatial strength links to bind as radiance maps before applying distance gain.
     */
    std::map<ShaderNodeId, ShaderLink> strengths_;
};

}

#endif
