/**
 * @file trace-scene-update.cc
 * @brief Find changed device words without retaining any additional frame buffers.
 */

#include "trace-scene-update.h"
#include "trace-device-scene.h"
#include "trace-storage-layout.h"

#include <cstring>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Trim matching prefixes and suffixes, preserving 32-bit upload alignment.
 * @tparam Range Contiguous storage of packed, trivially copyable records.
 * @param previous Input retained by the idle worker.
 * @param next Frame to publish.
 * @param repack Set if the edit changes a section length, including removal.
 * @return One borrowed replacement interval, possibly empty.
 */
template <typename Range>
TraceStorageWrite FindChanges(const Range& previous, const Range& next, bool& repack) noexcept {
    const auto a = std::as_bytes(std::span{previous});
    const auto b = std::as_bytes(std::span{next});
    if (a.size() != b.size()) {
        repack = true;
        return {0, b};
    }
    if (b.empty() || a.data() == b.data() || std::memcmp(a.data(), b.data(), b.size()) == 0) {
        return {};
    }

    /*
     * Compare whole blocks for long texture and attribute arrays. The final
     * interval includes at most one unchanged partial block at either end.
     */
    constexpr std::size_t kBlock = 64;
    std::size_t           begin  = 0;
    auto                  end    = b.size();
    while (end - begin >= kBlock && std::memcmp(a.data() + begin, b.data() + begin, kBlock) == 0) {
        begin += kBlock;
    }
    while (end - begin >= kBlock &&
           std::memcmp(a.data() + end - kBlock, b.data() + end - kBlock, kBlock) == 0) {
        end -= kBlock;
    }
    return {begin, b.subspan(begin, end - begin)};
}

}

/**
 * @brief Compute per-buffer replacements and detect changes to the packed layout.
 * @param previous Last successful frame on this device.
 * @param next Borrowed new frame with identical triangles.
 * @param options Sampling and dispatch controls for the new frame.
 */
TraceSceneUpdate::TraceSceneUpdate(
    const TraceDeviceScene& previous,
    const TraceDeviceScene& next,
    const TraceOptions&     options) noexcept
    : previous_(previous),
      scene_(next),
      options_(options),
      images_(previous.images_ != next.images_),
      environment_(previous.environment_ != next.environment_),
      sky_(previous.sky_ != next.sky_),
      repack_(images_ || environment_ || sky_) {
    /*
     * Compare the actual film data. A one-sample pinhole table and the
     * procedural sampler have equal byte lengths and different headers.
     */
    film_      = FindChanges(previous.film_.Data(), next.film_.Data(), repack_);
    view_      = FindChanges(previous.view_, next.view_, repack_);
    vertices_  = FindChanges(previous.vertices_, next.vertices_, repack_);
    faces_     = FindChanges(previous.faces_, next.faces_, repack_);
    materials_ = FindChanges(previous.materials_, next.materials_, repack_);
    lighting_  = FindChanges(previous.lighting_, next.lighting_, repack_);
    cdf_       = FindChanges(previous.EnvironmentCdf(), next.EnvironmentCdf(), repack_);
}

/**
 * @brief Detect dirty device buffers while leaving push constants independent.
 * @return True for any changed binding, including a removed section.
 */
bool TraceSceneUpdate::HasUploads() const noexcept {
    return repack_ || !film_.data_.empty() || !view_.data_.empty() || !vertices_.data_.empty() ||
           !faces_.data_.empty() || !materials_.data_.empty() || !lighting_.data_.empty() ||
           !cdf_.data_.empty();
}

/**
 * @brief Place each dirty span at the original packed buffer's byte offset.
 * @return Camera film followed by the first six shader directory entries.
 * @throws std::length_error When the scene exceeds the device address range.
 */
std::array<TraceStorageWrite, 7> TraceSceneUpdate::PackedWrites() const {
    const TraceStorageLayout layout{scene_};
    std::array               result{film_, view_, vertices_, faces_, materials_, lighting_, cdf_};
    result[0].offset_ += sizeof(layout.header_);
    for (std::size_t i = 1; i < result.size(); ++i) {
        result[i].offset_ += sizeof(std::uint32_t) * layout.header_[i - 1];
    }
    return result;
}

}
