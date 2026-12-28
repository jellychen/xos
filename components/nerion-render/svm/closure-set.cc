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
 * @brief Allocate one binding per immutable texture view.
 * @param view Image retained by this compilation.
 * @return Exact floating-point table index used by both sampling modes.
 */
float ViewCompiler::ImageIndex(const std::shared_ptr<const Texture>& view) {
    const auto slot = std::ranges::find(masks_, view) - masks_.begin();
    if (std::size_t(slot) == masks_.size()) {
        masks_.push_back(view);
    }
    return float(slot);
}

/**
 * @brief Reserve one uniquely identifiable view through dead-branch elimination.
 * @return Original index of the three-plane camera texture in the material table.
 */
unsigned ViewCompiler::RaycastIndex() {
    if (!raycast_view_) {
        static const auto kEmptyRays = std::make_shared<const Texture>(XOS::Nerion::Image{
            {1, 3},
            std::vector<std::uint8_t>(12)
        });
        raycast_view_                = kEmptyRays;
    }
    return unsigned(ImageIndex(raycast_view_));
}

/**
 * @brief Intern one scalar texture and emit its dynamic read.
 * @param mask Immutable UV view shared across all leaf and weight programs.
 * @param channel Red for scalar masks or a selected RGBA component.
 * @return Virtual operand referencing the shared view.
 * @throws std::domain_error For an exhausted virtual address range.
 */
SvmValue ViewCompiler::Mask(const std::shared_ptr<const Texture>& mask, unsigned channel) {
    return compiler_.Emit(SvmOp::MASK, ImageIndex(mask), float(channel));
}

/**
 * @brief Share channel producers across fan-out and prune unused channels before execution.
 * @param index Dense image node index.
 * @param view Filtered image in its authored coordinate frame.
 * @param coordinates Borrowed vector socket, null to sample the native image view.
 * @throws std::domain_error For unavailable coordinates or an exhausted virtual address range.
 */
void ViewCompiler::Image(
    std::size_t                           index,
    const std::shared_ptr<const Texture>& view,
    const ShaderLink*                     coordinates) {
    /*
     * The first operand always names the view. With explicit coordinates,
     * the opcode selects the channel so both registers remain available
     * for UVs. Filtering happens after evaluating the complete vector.
     */
    const auto slot = ImageIndex(coordinates ? Texture::ImageSource(view) : view);
    if (coordinates) {
        if (textures_.contains(*coordinates)) {
            throw std::domain_error("image coordinates require the complete spatial expression");
        }
        const auto uv     = Read(*coordinates);
        const auto sample = [&](SvmOp op) { return compiler_.Emit(op, slot, uv[0], uv[1]); };
        values_[{index, "color"}] = {
            sample(SvmOp::IMAGE_RED), sample(SvmOp::IMAGE_GREEN), sample(SvmOp::IMAGE_BLUE)};
        values_[{index, "alpha"}].fill(sample(SvmOp::IMAGE_ALPHA));
    } else {
        const auto sample = [&](float channel) {
            return compiler_.Emit(SvmOp::MASK, slot, channel);
        };
        values_[{index, "color"}] = {sample(0.f), sample(1.f), sample(2.f)};
        values_[{index, "alpha"}].fill(sample(3.f));
    }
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
    const bool single = !layered_.contains(&surface);
    if (single && masks_.empty()) {
        FinishLeaf(surface, true);
        return;
    }

    /*
     * Reverse topological order guarantees that all incoming paths have
     * contributed before we split a shared branch. Never enumerate paths.
     */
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
     * Constant endpoints and aliased Mix Shader inputs may have discarded
     * whole image branches. Only retained leaf channels and their final
     * weights can require samples at a hit.
     */
    std::size_t implicit = 0;
    if (!masks_.empty()) {
        std::vector<unsigned> roots;
        for (const auto& [leaf, weight] : weights) {
            if (parents.contains(leaf)) {
                continue;
            }
            if (const auto* root = std::get_if<unsigned>(&weight)) {
                roots.push_back(*root);
            }
            if (leaf->view_response_) {
                if (const auto root = leaf->view_response_->normal_root_) {
                    roots.push_back(*root);
                }
                for (const auto& term : leaf->view_response_->terms_) {
                    if (term[0].w == ViewResponse::kProgram) {
                        roots.push_back(static_cast<unsigned>(term[0].x));
                    }
                }
            }
        }
        const auto retained = compiler_.CompactMasks(roots, masks_.size(), implicit);
        if (std::ranges::is_sorted(retained)) {
            for (std::size_t i = 0; i < retained.size(); ++i) {
                if (i != retained[i]) {
                    masks_[i] = std::move(masks_[retained[i]]);
                }
            }
            masks_.resize(retained.size());
        } else {
            /*
             * Moving a static view into the prefix can displace an
             * explicit view that will be needed later in the table.
             */
            decltype(masks_) compact;
            compact.reserve(retained.size());
            for (const auto source : retained) {
                compact.push_back(std::move(masks_[source]));
            }
            masks_ = std::move(compact);
        }
        if (single && masks_.empty()) {
            FinishLeaf(surface, true);
            return;
        }
    }

    /*
     * The mesh-light CDF needs a nonzero importance estimate for any
     * potential emitter. Shading always evaluates the actual weight.
     */
    auto result                = std::make_shared<ClosureSet>();
    result->masks_             = std::move(masks_);
    result->static_mask_count_ = implicit;
    /*
     * A null view is a compiler-local marker for the one shared camera
     * image. Install valid empty storage before publishing the graph.
     */
    if (const auto it = std::ranges::find(result->masks_, nullptr); it != result->masks_.end()) {
        static const auto kEmptyDepth = std::make_shared<const Texture>(XOS::Nerion::Image{
            {1, 1},
            {0, 0, 0, 0}
        });
        result->depth_slot_           = std::size_t(it - result->masks_.begin());
        *it                           = kEmptyDepth;
    }
    if (raycast_view_) {
        const auto it = std::ranges::find(result->masks_, raycast_view_);
        if (it != result->masks_.end()) {
            result->raycast_slot_ = std::size_t(it - result->masks_.begin());
        }
    }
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
        const auto weight           = found.mapped();
        auto       material         = *leaf;
        material.volume_absorption_ = surface.volume_absorption_;
        FinishLeaf(material, false);
        material.side_ = MaterialSide::DOUBLE;
        auto& closure  = result->leaves_.emplace_back();
        if (const auto* id = std::get_if<unsigned>(&weight)) {
            closure.program_ = compiler_.Finish(*id);
        } else {
            closure.weight_ = std::get<float>(weight);
        }
        const auto tint = material.emissive_;
        power +=
            glm::vec3{tint.r_, tint.g_, tint.b_} * (closure.weight_ * material.emissive_intensity_);
        result->transmissive_ |= material.transmission_ > 0;
        result->holdout_ |= material.microfacet_ == MicrofacetModel::HOLDOUT;
        result->ray_portal_ |= material.microfacet_ == MicrofacetModel::RAY_PORTAL;
        closure.material_ = MeshMaterial{std::move(material)};
#if !defined(NXR_RENDER_DISABLE_REALTIME)
        closure.PrepareForward();
#endif
    }
    if (single) {
        /*
         * One sampled leaf uses the same texture table as a mixture. The
         * draw retains coverage while all radiance multipliers, normal
         * maps and executable channels live only on the copied leaf.
         */
        MeshStandardMaterial root;
        root.has_volume_        = surface.has_volume_;
        root.volume_absorption_ = surface.volume_absorption_;
        root.opacity_           = surface.opacity_;
        root.transparent_       = surface.transparent_;
        if (root.transparent_) {
            root.map_ = surface.map_;
        }
        surface = std::move(root);
    }
    surface.emissive_           = {power.x, power.y, power.z, 1};
    surface.emissive_intensity_ = 1;
    surface.closures_           = std::move(result);
}

/**
 * @brief Replace a placeholder with the projected depth of the current camera.
 * @param depth Shared linear depth texture and projection coefficients for this pass.
 * @param rays Additional placement and normal planes, null when there are no ray queries.
 * @return Forward-only clone with a fresh image cache and the same immutable signal plan.
 */
std::shared_ptr<const ClosureSet> ClosureSet::WithDepth(
    const std::shared_ptr<const Texture>& depth,
    const std::shared_ptr<const Texture>& rays) const {
    auto result                = std::make_shared<ClosureSet>();
    result->leaves_            = leaves_;
    result->transmissive_      = transmissive_;
    result->holdout_           = holdout_;
    result->ray_portal_        = ray_portal_;
    result->masks_             = masks_;
    result->static_mask_count_ = static_mask_count_;
    result->depth_slot_        = depth_slot_;
    result->raycast_slot_      = raycast_slot_;
    if (depth_slot_ != std::dynamic_extent) {
        result->masks_.at(depth_slot_) = depth;
    }
    if (raycast_slot_ != std::dynamic_extent) {
        result->masks_.at(raycast_slot_) = rays;
    }
    result->signal_operands_ = signal_operands_;
    std::call_once(result->signals_once_, [&] { result->signals_ = SignalTemplate(); });
    return result;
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
