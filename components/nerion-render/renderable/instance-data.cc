/**
 * @file instance-data.cc
 * @brief Validate and share local mesh instance data.
 */

#include "instance-data.h"
#include "instance-bounds-index.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Allocate reusable transform intervals only when several leaves can be rejected.
 * @param count Number of slots reserved by the placement source.
 * @return Owned empty hierarchy, or null for sources cheaper to scan individually.
 */
std::unique_ptr<Detail::InstanceBoundsIndex> MakeBoundsIndex(std::size_t count) {
    if (count <= Detail::InstanceBoundsIndex::leaf_capacity_) {
        return {};
    }
    return std::make_unique<Detail::InstanceBoundsIndex>(count);
}

}  // namespace

/**
 * @brief Initialize the editable slots with the neutral instance values.
 * @param count Maximum number of slots this array can render.
 */
InstanceData::InstanceData(std::size_t count) : instances_(count), bounds_(MakeBoundsIndex(count)) {
}

/**
 * @brief Adopt imported instance streams after checking their shared dimensions and values.
 * @param instances Local transforms and colors supplied in file order.
 * @param attributes Optional extra scalar or vector values per instance.
 */
InstanceData::InstanceData(
    std::vector<MeshInstance>&&      instances,
    std::vector<InstanceAttribute>&& attributes)
    : instances_(std::move(instances)), bounds_(MakeBoundsIndex(instances_.size())) {
    for (const auto& instance : instances_) {
        Validate(instance);
    }
    if (attributes.empty()) {
        return;
    }
    // Sort by name once so queries do not scan the custom attribute array.
    std::ranges::sort(attributes, {}, &InstanceAttribute::name_);
    std::string_view previous;
    for (const auto& attribute : attributes) {
        if (!attribute.name_.starts_with('_') || attribute.name_ == previous ||
            attribute.components_ == 0 || attribute.components_ > 16 ||
            attribute.values_.size() % attribute.components_ != 0 ||
            attribute.values_.size() / attribute.components_ != instances_.size()) {
            throw std::invalid_argument("Invalid custom mesh instance attribute");
        }
        previous = attribute.name_;
    }
    attributes_ = std::make_shared<const std::vector<InstanceAttribute>>(std::move(attributes));
}

/**
 * @brief Detach editable placements and build their bounds on the first use of this copy.
 * @param source Placement and attribute data to copy from.
 */
InstanceData::InstanceData(const InstanceData& source)
    : instances_(source.instances_),
      attributes_(source.attributes_),
      bounds_(MakeBoundsIndex(instances_.size())) {
}

/**
 * @brief Release the transform hierarchy after consumers release their placement source.
 */
InstanceData::~InstanceData() = default;

/**
 * @brief Reject matrix values that would invalidate culling or projection.
 * @param instance Transform and color authored for a single instance.
 */
void InstanceData::Validate(const MeshInstance& instance) {
    ValidateMatrix(instance.matrix_);
    const auto& color = instance.color_;
    if (!std::isfinite(color.x_) || !std::isfinite(color.y_) || !std::isfinite(color.z_)) {
        throw std::invalid_argument("Mesh instance requires a finite RGB color");
    }
}

/**
 * @brief Validate one affine transform before allowing it to change geometry bounds.
 * @param matrix Candidate placement with the affine homogeneous row.
 */
void InstanceData::ValidateMatrix(const std::array<float, 16>& matrix) {
    if (matrix[3] != 0 || matrix[7] != 0 || matrix[11] != 0 || matrix[15] != 1 ||
        !std::ranges::all_of(matrix, [](float entry) { return std::isfinite(entry); })) {
        throw std::invalid_argument("Mesh instance requires a finite affine matrix");
    }
}

/**
 * @brief Look up a semantic in the immutable attribute array.
 * @param name Case-sensitive name supplied by the caller.
 * @return Attribute record or null when absent.
 */
const InstanceAttribute* InstanceData::Attribute(std::string_view name) const noexcept {
    if (!attributes_) {
        return nullptr;
    }
    const auto entry = std::ranges::lower_bound(*attributes_, name, {}, &InstanceAttribute::name_);
    return entry != attributes_->end() && entry->name_ == name ? &*entry : nullptr;
}

}  // namespace XOS::Nerion
