/**
 * @file closure-set.cc
 * @brief Propagate shader weights from the output to independent scattering leaves.
 */

#include "closure-set.h"
#include "view-compiler.h"
#include "forward/closure-table.h"
#include "nodes/layer.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Record a pair of edges without traversing either input again.
 * @param left First borrowed surface, retained in the operand table.
 * @param right Second borrowed surface, retained in the operand table.
 * @param mix Select complementary weights for Mix Shader.
 * @param weight Clamped second weight, or one for Add Shader.
 * @return A distinct temporary surface representing the pending branch.
 * @throws std::domain_error For different per-leaf coverage decisions.
 */
std::shared_ptr<MeshStandardMaterial> ViewCompiler::Branch(
    const MeshStandardMaterial& left,
    const MeshStandardMaterial& right,
    bool                        mix,
    SvmValue                    weight) {
    if (left.opacity_ != 1.f || right.opacity_ != 1.f || left.transparent_ || right.transparent_) {
        throw std::domain_error("independent closure coverage");
    }

    /*
     * Keep visibility on the parent draw. Actual optical parameters live
     * on the leaves and are never interpolated through this placeholder.
     */
    auto       surface = std::make_shared<MeshStandardMaterial>();
    const auto first   = mix ? compiler_.Emit(SvmOp::SUBTRACT, 1.f, weight) : SvmValue{1.f};
    layered_.insert(surface.get());
    branches_.push_back({surface.get(), &left, &right, first, weight});
    return surface;
}

/**
 * @brief Assign one dense mask index to each published image.
 * @param mask Immutable UV field with its scalar value in the red channel.
 * @return Virtual operand used by the closure weight compiler.
 */
SvmValue ViewCompiler::Mask(const std::shared_ptr<const Texture>& mask) {
    const auto slot = std::ranges::find(masks_, mask) - masks_.begin();
    if (std::size_t(slot) == masks_.size()) {
        masks_.push_back(mask);
    }
    return compiler_.Emit(SvmOp::MASK, float(slot));
}

/**
 * @brief Keep UV inputs in mask storage while evaluating downstream operations at the hit.
 * @param index Dense output index.
 * @param inputs Current numeric operation.
 * @param fields Fields sampled before applying any user-selected clamp.
 * @throws std::domain_error For unsupported numeric expressions.
 */
void ViewCompiler::LowerWeight(
    std::size_t                                                 index,
    const Inputs&                                               inputs,
    const std::map<ShaderLink, std::shared_ptr<const Texture>>& fields) {
    std::map<ShaderLink, SvmValue> operands;
    for (const auto& [link, texture] : fields) {
        auto value = Mask(texture);
        if (textures_.contains(link)) {
            value = compiler_.Emit(SvmOp::MULTIPLY, value, Scalar(link));
        }
        operands.emplace(link, value);
    }
    if (!Numeric(index, inputs, operands)) {
        throw std::domain_error("unsupported closure weight expression");
    }
    masked_weights_.insert(index);
}

/**
 * @brief Retain a varying mask for hit evaluation when the lobes cannot share a baked field.
 * @param inputs Resolved Mix Shader operands.
 * @param mask Immutable red-channel factor sampled in the primary UV frame.
 * @return A baked color layer or a weighted pair of scattering closures.
 * @throws std::domain_error For unsupported masking or excessive program size.
 */
std::shared_ptr<MeshStandardMaterial> ViewCompiler::SpatialLayer(
    const Inputs&                         inputs,
    const std::shared_ptr<const Texture>& mask) {
    const auto& left   = inputs.Surface("first");
    const auto& right  = inputs.Surface("second");
    const auto  linear = [&](const MeshStandardMaterial& leaf) {
        return !layered_.contains(&leaf) && !leaf.view_response_ && !leaf.normal_map_ &&
               !leaf.bump_map_ && leaf.microfacet_ == MicrofacetModel::DIFFUSE &&
               leaf.diffuse_roughness_ == 0 && leaf.opacity_ == 1.f;
    };
    const auto& factor  = inputs.node_.links_.at("factor");
    const bool  product = textures_.contains(factor);
    const auto  black   = [](const MeshStandardMaterial& surface) {
        const auto& tint = surface.color_;
        return tint.r_ == 0 && tint.g_ == 0 && tint.b_ == 0;
    };
    if (!product && linear(left) && linear(right) && (black(left) || black(right))) {
        return std::make_shared<MeshStandardMaterial>(MixLayers(inputs, *mask));
    }

    /*
     * Repeated links into the same baked field read one scalar at each hit.
     */
    auto weight = Mask(mask);
    if (product) {
        weight = compiler_.Emit(SvmOp::MULTIPLY, weight, Scalar(factor), 0.f, true);
    }
    return Branch(left, right, true, weight);
}

/**
 * @brief Publish the reachable weighted leaves with no compiler or pool references.
 * @param surface Selected output surface, still in virtual operand coordinates.
 * @throws std::domain_error When a live channel exceeds execution limits.
 */
void ViewCompiler::Publish(MeshStandardMaterial& surface) {
    if (!layered_.contains(&surface)) {
        FinishLeaf(surface, true);
        return;
    }

    /*
     * Reverse topological order guarantees that all incoming paths have
     * contributed before we split a shared branch. Never enumerate paths.
     */
    auto result    = std::make_shared<ClosureSet>();
    result->masks_ = std::move(masks_);
    std::map<const MeshStandardMaterial*, SvmValue>             weights;
    std::map<const MeshStandardMaterial*, const ClosureBranch*> parents;
    weights.emplace(&surface, 1.f);
    const auto propagate = [&](const MeshStandardMaterial* node, SvmValue parent, SvmValue edge) {
        const auto total          = parent == SvmValue{1.f} ? edge
                                    : edge == SvmValue{1.f} ? parent
                                                            : compiler_.Emit(SvmOp::MULTIPLY, parent, edge);
        const auto [it, inserted] = weights.try_emplace(node, total);
        if (!inserted) {
            it->second = compiler_.Emit(SvmOp::ADD, it->second, total);
        }
    };
    for (auto it = branches_.rbegin(); it != branches_.rend(); ++it) {
        const auto entry = weights.find(it->output_);
        if (entry != weights.end()) {
            parents.emplace(it->output_, &*it);
            propagate(it->first_, entry->second, it->first_weight_);
            propagate(it->second_, entry->second, it->second_weight_);
        }
    }

    /*
     * The mesh-light CDF needs a nonzero importance estimate for any
     * potential emitter. Shading always evaluates the actual weight.
     */
    glm::vec3 power{};
    result->leaves_.reserve(weights.size() - parents.size());

    /*
     * A reservoir consumes samples in input order. Walk left-to-right after
     * propagation, visiting a shared subtree once with its final accumulated
     * weight. Erasing visited keys keeps shared subtrees from being expanded twice.
     */
    std::vector<const MeshStandardMaterial*> stack{&surface};
    while (!stack.empty()) {
        const auto* leaf = stack.back();
        stack.pop_back();
        auto found = weights.extract(leaf);
        if (found.empty()) {
            continue;
        }
        if (const auto it = parents.find(leaf); it != parents.end()) {
            stack.push_back(it->second->second_);
            stack.push_back(it->second->first_);
            continue;
        }
        const auto weight   = found.mapped();
        auto       material = *leaf;
        FinishLeaf(material, false);
        material.side_ = MaterialSide::DOUBLE;
        auto& closure  = result->leaves_.emplace_back();
        if (const auto* id = std::get_if<unsigned>(&weight)) {
            closure.program_ = compiler_.Finish(*id);
        } else {
            closure.weight_ = std::get<float>(weight);
        }
#if !defined(NXR_RENDER_DISABLE_REALTIME)
        closure.PrepareForwardWeight();
#endif
        const auto tint = material.emissive_;
        power +=
            glm::vec3{tint.r_, tint.g_, tint.b_} * (closure.weight_ * material.emissive_intensity_);
        result->transmissive_ |= material.transmission_ > 0;
        closure.material_ = MeshMaterial{std::move(material)};
    }
    surface.emissive_           = {power.x, power.y, power.z, 1};
    surface.emissive_intensity_ = 1;
    surface.closures_           = std::move(result);
}

/**
 * @brief Store each float as four linear bytes for exact register and address decoding.
 * @return Image pages followed by instruction storage. One row occupies four texels.
 * @throws std::length_error When the records exceed the portable page dimensions.
 */
const std::array<std::shared_ptr<const Texture>, 5>& ClosureSet::ForwardImages() const {
    std::call_once(forward_once_, [&] {
        std::vector<glm::vec4> rows;
        ForwardClosureTable    table;
        table.BeginFrame();
        auto binding       = table.Pack(*this, rows);
        forward_images_[4] = ForwardProgramImage(rows);
        std::ranges::copy(binding.second, forward_images_.begin());
    });
    return forward_images_;
}

}
