/**
 * @file resident-bvh.cc
 * @brief Route shared device hierarchies through the ordered resident queue.
 */

#include "resident-bvh.h"

#include "bvh-layout.h"
#include "bvh-refit.h"
#include "computer.h"
#include "device-bvh.h"
#include "device-memory.h"
#include "invocation.h"
#include "ir/builder.h"
#include "nodes/atomic.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace XOS::Parallix {

/**
 * @brief Check the handle before resolving the allocation size.
 * @return Packed word count.
 * @throws std::logic_error For a moved handle.
 */
std::uint32_t ResidentBvh::Words() const {
    if (!owner_) {
        throw std::logic_error("Missing resident BVH");
    }
    return static_cast<std::uint32_t>(native_ ? native_->size_ : host_->size());
}

/**
 * @brief Declare the retained scene in a node callback.
 * @return Hierarchy binding for spatial operations.
 * @throws std::logic_error For an invalid handle or recording.
 */
Value ResidentBvh::Bind() const {
    return AtomicBuffer(Detail::kScene, Words());
}

/**
 * @brief Declare the retained scene in an explicit graph.
 * @param graph Destination builder.
 * @return Packed hierarchy ID.
 * @throws std::logic_error For a moved handle or exhausted IDs.
 */
std::uint32_t ResidentBvh::Bind(IR::Builder& graph) const {
    return graph.AtomicBuffer(Detail::kScene, Words());
}

/**
 * @brief Download a packed snapshot without exposing the native buffer.
 * @return Independent host hierarchy.
 * @throws std::invalid_argument For an out-of-range resident vertex ID.
 * @throws std::logic_error For a moved handle.
 * @throws std::runtime_error On queue or transfer failure.
 */
Bvh ResidentBvh::Get() const {
    const auto            words = Words();
    Bvh                   result(std::span<const Bounds>{});
    const std::lock_guard lock(owner_->mutex_);
    owner_->Retire(true);
    if (native_) {
        /*
         * The device transfer API uses float storage. Preserve the raw
         * object representations, including index and sentinel patterns.
         */
        result.words_.resize(words);
        auto data = std::make_unique_for_overwrite<float[]>(words);
        native_->Read({data.get(), words});
        std::memcpy(result.words_.data(), data.get(), words * sizeof(float));
    } else {
        result.words_ = *host_;
        owner_->traffic_.downloaded_bytes_ += words * sizeof(std::uint32_t);
    }
    if (result.words_[0] == Detail::kInvalidTopology) {
        throw std::invalid_argument("Mesh vertex index out of range");
    }
    return result;
}

/**
 * @brief Preserve the original device allocation and logical view metadata.
 * @param array Device handle owned by this queue.
 * @return A borrowed input that can safely alias another read-only binding.
 * @throws std::invalid_argument For a moved or foreign handle.
 */
View Computer::ReadOnlyView(const DeviceArray& array) const {
    (void)ResolveArray(array);
    auto view       = array.view_;
    view.read_only_ = true;
    return view;
}

/**
 * @brief Record and submit a device build before releasing the borrowed view.
 * @param geometry Resident box or triangle rows, including strided layouts.
 * @return Independently retained hierarchy.
 * @throws std::invalid_argument For a foreign handle or an invalid layout.
 * @throws std::runtime_error On device failure.
 */
ResidentBvh Computer::Build(const DeviceArray& geometry) const {
    return Build(DeviceBvh(ReadOnlyView(geometry)));
}

/**
 * @brief Upload unsigned triangle indices without numeric conversion.
 * @param indices Original vertex IDs in winding order.
 * @return Flat device words for BuildIndexed.
 * @throws std::invalid_argument For incomplete triangles.
 * @throws std::runtime_error On device failure.
 */
DeviceArray Computer::UploadIndices(std::span<const std::uint32_t> indices) const {
    if (indices.size() % 3) {
        throw std::invalid_argument("Expected triangle index triples");
    }
    std::vector<float> words(indices.size());
    if (!indices.empty()) {
        std::memcpy(words.data(), indices.data(), indices.size_bytes());
    }
    return Upload(words);
}

/**
 * @brief Gather resident triangles. Invalid IDs disable traversal and fail at Get().
 * @param positions Finite N by 3 device positions.
 * @param indices Flat or F by 3 device words from UploadIndices or AsFloat(u32).
 * @return Shared scene independent of subsequent input writes.
 * @throws std::invalid_argument For foreign arrays or invalid shapes.
 * @throws std::runtime_error On device failure.
 */
ResidentBvh Computer::BuildIndexed(const DeviceArray& positions, const DeviceArray& indices) const {
    return Build(
        DeviceBvh(std::in_place, ReadOnlyView(positions), ReadOnlyView(indices), std::nullopt));
}

/**
 * @brief Gather resident triangles. Invalid IDs disable traversal and fail at Get().
 * @param positions Finite N by 3 device positions.
 * @param indices Flat or F by 3 device words from UploadIndices or AsFloat(u32).
 * @param velocities Finite N by 3 device velocities.
 * @return Shared scene independent of subsequent input writes.
 * @throws std::invalid_argument For foreign arrays or invalid shapes.
 * @throws std::runtime_error On device failure.
 */
ResidentBvh Computer::BuildIndexed(
    const DeviceArray& positions,
    const DeviceArray& indices,
    const DeviceArray& velocities) const {
    return Build(DeviceBvh(
        std::in_place, ReadOnlyView(positions), ReadOnlyView(indices), ReadOnlyView(velocities)));
}

/**
 * @brief Gather resident positions using checked host vertex indices.
 * @param positions Device XYZ rows.
 * @param indices Three original vertex indices per triangle.
 * @return Retained indexed hierarchy.
 * @throws std::invalid_argument For foreign storage or malformed geometry.
 * @throws std::runtime_error On device failure.
 */
ResidentBvh Computer::Build(const DeviceArray& positions, std::span<const std::uint32_t> indices)
    const {
    return Build(DeviceBvh(ReadOnlyView(positions), indices));
}

/**
 * @brief Bind positions and velocities directly, including slices of one array.
 * @param positions Device XYZ rows.
 * @param indices Original vertex IDs in face order.
 * @param velocities Device velocities with the same logical shape as positions.
 * @return Retained indexed hierarchy with velocities.
 * @throws std::invalid_argument For foreign storage or malformed geometry.
 * @throws std::runtime_error On device failure.
 */
ResidentBvh Computer::Build(
    const DeviceArray&             positions,
    std::span<const std::uint32_t> indices,
    const DeviceArray&             velocities) const {
    return Build(DeviceBvh(ReadOnlyView(positions), indices, ReadOnlyView(velocities)));
}

/**
 * @brief Build once into persistent storage without requesting a tree download.
 * @param tree Borrowed geometry and compiled stages.
 * @return Shared hierarchy independent of the input lifetime after submission.
 * @throws std::invalid_argument For unsupported targets.
 * @throws std::runtime_error On allocation or execution failure.
 */
ResidentBvh Computer::Build(const DeviceBvh& tree) const {
    if (!SupportsDeviceArrays()) {
        throw std::invalid_argument("Device cannot retain a hierarchy");
    }
    ResidentBvh result;
    result.owner_ = resident_;
    result.refit_ = std::make_shared<Detail::BvhRefit>(Detail::BvhRefit{
        tree.count_, tree.point_count_, tree.stride_, tree.velocities_.has_value(), {}, {}});

    const std::lock_guard lock(resident_->mutex_);
    resident_->Retire(false);
    if (resident_->allocate_) {
        result.native_ = Detail::DeviceMemory::Allocate(resident_, tree.words_);
        (void)tree.Submit(*this, nullptr, {}, result.native_.get());
    } else {
        result.host_ =
            std::make_shared<std::vector<std::uint32_t>>(tree.Submit(*this, nullptr, {}));
    }
    return result;
}

/**
 * @brief Submit a query using the retained allocation under the queue lock.
 * @param tree Scene from this context.
 * @param query Consumer declaring one matching scene.
 * @param dispatch User bindings without the internal scene.
 * @throws std::invalid_argument For foreign handles, invalid slots or scene writes.
 * @throws std::runtime_error On execution failure.
 */
void Computer::QueryResident(const ResidentBvh& tree, const Kernel& query, const Dispatch& dispatch)
    const {
    const auto names = query.Atomics();
    const auto it    = std::ranges::find(names, Detail::kScene);
    const auto slot  = static_cast<std::size_t>(it - names.begin());
    if (tree.owner_ != resident_ || it == names.end() ||
        names.size() != dispatch.atomics_.size() + 1 ||
        query.AtomicLengths()[slot] != tree.Words() || !query.Diagnostics().empty()) {
        throw std::invalid_argument("Invalid resident BVH query");
    }

    /*
     * Spatial reads lower to ATOMIC_LOAD. Reject updates through any alias
     * of the binding before device execution can change a shared scene.
     */
    for (const auto& node : query.Nodes()) {
        if (node.op_ == Op::ATOMIC && query.Nodes()[node.inputs_[0]].data_ == slot) {
            throw std::invalid_argument("Resident BVH is read-only");
        }
    }
    /*
     * Ordinary resident queries bind only the scene. Keep that one slot
     * inline and allocate a combined list only for extra atomic outputs.
     */
    auto       consumer = dispatch;
    const auto words    = tree.host_ ? std::span(*tree.host_) : std::span<std::uint32_t>{};
    std::vector<std::span<std::uint32_t>> slots;
    if (dispatch.atomics_.empty()) {
        consumer.atomics_ = {&words, 1};
    } else {
        slots.reserve(names.size());
        slots.assign(dispatch.atomics_.begin(), dispatch.atomics_.end());
        slots.insert(slots.begin() + slot, words);
        consumer.atomics_ = slots;
    }
    const Detail::Invocation launch{query, consumer, {}, {}, nullptr, tree.native_.get()};
    resident_->submit_({&launch, 1}, 1);
}

/**
 * @brief Run a retained query with borrowed host outputs.
 * @param tree Scene from this context.
 * @param query Consumer declaring the scene.
 * @param dispatch User bindings excluding the scene.
 * @throws std::invalid_argument For incompatible bindings.
 * @throws std::runtime_error On execution failure.
 */
void Computer::Run(const ResidentBvh& tree, const Kernel& query, const Dispatch& dispatch) const {
    const std::lock_guard lock(resident_->mutex_);
    resident_->Retire(false);
    QueryResident(tree, query, dispatch);
}

}  // namespace XOS::Parallix
