/**
 * @file skin-data.cc
 * @brief Decodes FBX skin clusters into a model-local joint palette and weights.
 */

#include "skin-data.h"
#include "transform.h"
#include "../../scene/object-transform.h"

#include <glm/matrix.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace XOS::Nerion::Detail::fbx {
namespace {

/**
 * @brief Read one of the cluster's model-space-to-bind matrices in column-major order.
 * @param name Name of the object looked up by the operation.
 * @param cluster Skin cluster containing the bind transform.
 * @return The decoded bind matrix for the skin cluster.
 */
glm::mat4 ReadBindMatrix(const Element& cluster, std::string_view name) {
    const auto* field  = cluster.Find(name);
    const auto  values = field ? field->Numbers() : std::vector<double>{};
    if (values.size() != 16) {
        throw std::invalid_argument("Missing or invalid FBX skin bind matrix");
    }
    std::array<float, 16> matrix{};
    std::ranges::transform(
        values, matrix.begin(), [](double value) { return static_cast<float>(value); });
    return glm::make_mat4(matrix.data());
}

/**
 * @brief Keep the largest influences first, using immutable FBX cluster order for ties.
 * @param vertex Vertex shader or vertex data consumed by the operation.
 * @param joint Joint index associated with the weight.
 * @param weight Skinning influence assigned to this joint.
 */
void AddInfluence(SkinVertex& vertex, float joint, float weight) {
    for (std::size_t slot = 0; slot < vertex.weights_.size(); ++slot) {
        if (weight > vertex.weights_[slot]) {
            std::swap(vertex.weights_[slot], weight);
            std::swap(vertex.joints_[slot], joint);
        }
    }
}

}  // namespace

/**
 * @brief Decode normalized FBX clusters and preserve the strongest four weights per point.
 * @param graph Connection index for the parsed FBX document.
 * @param nodes Mapping from FBX model IDs to scene nodes.
 * @param geometry Parsed FBX geometry record associated with the model.
 * @param model FBX model whose attachments or authored transforms are used.
 * @param points Control-point count used to validate cluster indices.
 * @return Joint palette and normalized influences for the geometry's control points.
 */
SkinData ReadSkin(
    const Graph&                  graph,
    const ModelNodes&             nodes,
    std::int64_t                  geometry,
    const std::shared_ptr<Group>& model,
    std::size_t                   points) {
    SkinData result;
    for (const auto& link : graph.Children(geometry)) {
        const auto* deformer = graph.Object(link.object_, "Deformer");
        if (!deformer || deformer->String(2) != "Skin") {
            continue;
        }
        if (result.binding_) {
            throw std::invalid_argument("Multiple skin deformers on an FBX mesh are unsupported");
        }
        result.binding_ = std::make_shared<Skin>();
        result.weights_.resize(points);
        // TransformLink is the bone's global bind pose. Derive the mesh's global bind from the
        // fully assembled source hierarchy since Cluster.Transform can be stored in bone space.
        const auto meshBind = WorldTransform(*model);
        for (const auto& item : graph.Children(link.object_)) {
            const auto* cluster = graph.Object(item.object_, "Deformer");
            if (!cluster || cluster->String(2) != "Cluster") {
                continue;
            }
            const auto* indices = cluster->Find("Indexes");
            const auto* weights = cluster->Find("Weights");
            const auto  pointsInCluster =
                indices ? indices->Integers() : std::vector<std::int64_t>{};
            const auto values = weights ? weights->Numbers() : std::vector<double>{};
            if (pointsInCluster.size() != values.size()) {
                throw std::invalid_argument("FBX skin cluster index and weight counts differ");
            }
            if (values.empty()) {
                continue;
            }
            if (const auto* mode = cluster->Find("Mode"); mode && mode->String() == "Additive") {
                throw std::invalid_argument("FBX additive skin clusters are unsupported");
            }
            const auto joints = graph.Children(item.object_);
            const auto joint  = std::ranges::find_if(joints, [&](const Connection& candidate) {
                return nodes.contains(candidate.object_);
            });
            if (joint == joints.end() || result.binding_->joints_.size() >= Skin::capacity_) {
                throw std::invalid_argument("Invalid FBX joint link or joint palette overflow");
            }
            const auto  linkBind    = ReadBindMatrix(*cluster, "TransformLink");
            const float determinant = glm::determinant(linkBind);
            if (!std::isfinite(determinant) || determinant == 0) {
                throw std::invalid_argument("Singular FBX joint bind transform");
            }
            const auto paletteIndex = static_cast<float>(result.binding_->joints_.size());
            result.binding_->joints_.emplace_back(nodes.at(joint->object_));
            result.binding_->inverse_bind_.push_back(
                MatrixArray(glm::inverse(linkBind) * meshBind));
            for (std::size_t index = 0; index < values.size(); ++index) {
                const auto point  = pointsInCluster[index];
                const auto weight = values[index];
                if (point < 0 || static_cast<std::uint64_t>(point) >= points ||
                    !std::isfinite(weight) || weight < 0 || weight > 1) {
                    throw std::invalid_argument("Invalid FBX skin influence");
                }
                AddInfluence(result.weights_[point], paletteIndex, static_cast<float>(weight));
            }
        }
        if (result.binding_->joints_.empty()) {
            result = {};
            continue;
        }
        const auto rigidJoint     = static_cast<float>(result.binding_->joints_.size());
        bool       hasRigidPoints = false;
        // Renormalize after limiting the number of influences, so removing a small weight cannot
        // shrink the skin transform.
        for (auto& vertex : result.weights_) {
            const float sum = std::accumulate(vertex.weights_.begin(), vertex.weights_.end(), 0.0f);
            if (sum > 0) {
                for (auto& weight : vertex.weights_) {
                    weight /= sum;
                }
            } else {
                hasRigidPoints     = true;
                vertex.joints_[0]  = rigidJoint;
                vertex.weights_[0] = 1;
            }
        }
        if (hasRigidPoints) {
            if (result.binding_->joints_.size() >= Skin::capacity_) {
                throw std::invalid_argument(
                    "FBX palette has no slot for unweighted control points");
            }
            result.binding_->joints_.emplace_back(model);
            result.binding_->inverse_bind_.push_back(MatrixArray(glm::mat4{1}));
        }
    }
    return result;
}

}  // namespace XOS::Nerion::Detail::fbx
