/**
 * @file uv.cc
 * @brief Validates corner streams, updates live pins and controls publication of chart solutions.
 */

#include "uv.h"

#include "unwrap-data.h"

#include <cmath>
#include <stdexcept>

namespace XOS::TS {

/**
 * @brief Initializes the UV with its default state.
 */
UV::UV() : data_(std::make_unique<Detail::UnwrapData>()) {
}

/**
 * @brief Releases the resources held by this UV.
 */
UV::~UV() = default;

/**
 * @brief Initializes the UV with its default state.
 */
UV::UV(UV&&) noexcept = default;

/**
 * @brief Assigns the supplied state to this instance.
 * @return Reference to the updated instance.
 */
UV& UV::operator=(UV&&) noexcept = default;

/**
 * @brief Starts a new unwrap and discards the previous topology.
 * @param aspectY Aspect y.
 * @throws std::invalid_argument Invalid texture aspect.
 */
void UV::GeoBegin(float aspectY) {
    if (!(aspectY > 0) || !std::isfinite(aspectY)) {
        throw std::invalid_argument("Invalid texture aspect");
    }
    data_          = std::make_unique<Detail::UnwrapData>();
    data_->aspect_ = aspectY;
}

/**
 * @brief Adds a polygon with writable per-corner UV output pairs.
 * @param faceHandle Face handle.
 * @param count Number of entries to process.
 * @param keys Vertex identifiers in face order.
 * @param coordinates Coordinates.
 * @param uv Texture coordinate data.
 */
void UV::GeoAddFace(
    KEY           faceHandle,
    size_t        count,
    const KEY*    keys,
    const float** coordinates,
    float**       uv) {
    GeoAddFaceWithPins(faceHandle, count, keys, coordinates, uv);
}

/**
 * @brief Adds a polygon while preserving explicitly pinned UV coordinates.
 * @param faceHandle Face handle.
 * @param count Number of entries to process.
 * @param keys Vertex identifiers in face order.
 * @param coordinates Coordinates.
 * @param uv Texture coordinate data.
 * @param weights Weights.
 * @param pins Flag controlling pins.
 * @param selected Selection state.
 * @throws std::invalid_argument Invalid UV polygon.
 */
void UV::GeoAddFaceWithPins(
    Key                 faceHandle,
    size_t              count,
    const Key*          keys,
    const float* const* coordinates,
    float* const*       uv,
    const float*        weights,
    const bool*         pins,
    const bool*         selected) {
    auto& d = *data_;
    if (d.constructed_ || !keys || !coordinates || !uv || count < 3 ||
        count > std::numeric_limits<int>::max() - d.corners_.size() ||
        d.submitted_.contains(faceHandle)) {
        throw std::invalid_argument("Invalid UV polygon");
    }

    for (size_t i = 0; i < count; ++i) {
        if (!coordinates[i] || !uv[i] || keys[i] == keys[(i + 1) % count] ||
            !Eigen::Map<const Eigen::Vector3f>(coordinates[i]).allFinite() ||
            !Eigen::Map<const Eigen::Vector2f>(uv[i]).allFinite() ||
            (weights && (!std::isfinite(weights[i]) || weights[i] < 0))) {
            throw std::invalid_argument("Invalid UV corner");
        }
    }

    for (size_t i = 0; i < count; ++i) {
        d.corners_.push_back(
            {keys[i],
             Eigen::Map<const Eigen::Vector3f>(coordinates[i]).cast<double>(),
             Eigen::Map<const Eigen::Vector2f>(uv[i]),
             uv[i],
             weights ? weights[i] : 1.0,
             pins && pins[i],
             !selected || selected[i]});
    }
    d.offsets_.push_back(static_cast<int>(d.corners_.size()));
    d.submitted_.insert(faceHandle);
    d.face_keys_.push_back(faceHandle);
}

/**
 * @brief Marks a vertex pair as an explicit cut.
 * @param keys Vertex identifiers in face order.
 * @throws std::invalid_argument Invalid seam submission.
 */
void UV::GeoSetSeam(KEY keys[2]) {
    if (!keys || data_->constructed_) {
        throw std::invalid_argument("Invalid seam submission");
    }
    data_->seams_.insert(Detail::EdgeKey(keys[0], keys[1]));
}

/**
 * @brief Resolves explicit and implicit seams and constructs the UV charts.
 * @param fillHoles Flag controlling fill holes.
 * @param topologyFromUvs Flag controlling topology from uvs.
 * @throws std::logic_error Topology already finalized.
 */
void UV::GeoEnd(bool fillHoles, bool topologyFromUvs) {
    if (data_->constructed_) {
        throw std::logic_error("Topology already finalized");
    }
    Detail::BuildCharts(*data_, fillHoles, topologyFromUvs);
    data_->constructed_ = true;
}

/**
 * @brief Solves the prepared system with the current constraints.
 * @param abf Whether to optimize angles before conformal reconstruction.
 * @param average Flag controlling average.
 * @param scaleUv Whether to apply directional scale correction.
 * @param normalization Flag controlling normalization.
 */
void UV::Solve(bool abf, bool average, bool scaleUv, bool normalization) {
    TrySolve(abf, average, scaleUv, normalization);
}

/**
 * @brief Attempts to solve.
 * @param abf Whether to optimize angles before conformal reconstruction.
 * @param average Flag controlling average.
 * @param scaleUv Whether to apply directional scale correction.
 * @param normalization Flag controlling normalization.
 * @return True on success, false if the input or operation is invalid.
 */
bool UV::TrySolve(bool abf, bool average, bool scaleUv, bool normalization) {
    auto& d = *data_;
    if (!d.constructed_ || d.charts_.empty()) {
        return false;
    }
    d.failed_ = d.skipped_;
    d.solved_ = false;
    for (const auto& corner : d.corners_) {
        if (corner.pinned_ && corner.chart_ >= 0) {
            auto& coord = d.charts_[corner.chart_].coordinates_[corner.local_];
            coord       = {corner.target_[0] * d.aspect_, corner.target_[1]};
        }
    }

    for (auto& chart : d.charts_) {
        /*
         * After GeoEnd the mesh and cut graph are immutable. Preserve the coordinates
         * before atlas operations so changing packing options cannot compound transforms.
         * A live pin can move through its borrowed destination and always forces a solve.
         */
        if (!chart.fixed_ && chart.optimized_ == abf && !chart.conformal_.empty()) {
            chart.coordinates_ = chart.conformal_;
            continue;
        }
        if (!Detail::Parameterize(chart, abf)) {
            ++d.failed_;
            continue;
        }
        if (!chart.fixed_) {
            chart.optimized_ = abf;
            chart.conformal_ = chart.coordinates_;
        }
    }
    if (d.failed_ > d.skipped_) {
        return false;
    }
    Detail::Balance(d.charts_, average, scaleUv);
    if (normalization) {
        Detail::Pack(d.charts_);
    }

    for (const auto& chart : d.charts_) {
        for (const auto& point : chart.coordinates_) {
            if (!point.allFinite()) {
                ++d.failed_;
                return false;
            }
        }
    }
    d.solved_ = true;
    Flush();
    return true;
}

/**
 * @brief Relaxes the current parameterization with fixed boundary constraints.
 * @param iterations Number of update passes.
 * @param blend Blend.
 * @return True if the requested operation succeeds.
 */
bool UV::Relax(unsigned iterations, double blend) {
    if (!data_->solved_ || !std::isfinite(blend) || blend < 0 || blend > 1) {
        return false;
    }

    for (auto& chart : data_->charts_) {
        Detail::RelaxChart(chart, iterations, blend);
    }
    Flush();
    return true;
}

/**
 * @brief Writes the last complete UVsolution to the borrowed output pairs.
 */
void UV::Flush() const {
    if (!data_->solved_) {
        return;
    }

    for (const auto& c : data_->corners_) {
        if (c.chart_ < 0) {
            continue;
        }
        const auto& point = data_->charts_[c.chart_].coordinates_[c.local_];
        c.target_[0]      = point.x() * (1.f / data_->aspect_);
        c.target_[1]      = static_cast<float>(point.y());
    }
}

/**
 * @brief Restores the corner coordinates recorded during face submission.
 */
void UV::Restore() const {
    for (const auto& c : data_->corners_) {
        c.target_[0] = static_cast<float>(c.original_.x());
        c.target_[1] = static_cast<float>(c.original_.y());
    }
}

/**
 * @brief Reports the number of constructed UV islands.
 * @return Number of chart in the active range.
 */
size_t UV::ChartCount() const noexcept {
    return data_ ? data_->charts_.size() : 0;
}

/**
 * @brief Reports skipped or unsolved UV islands.
 * @return Number of failed in the active range.
 */
size_t UV::FailedCount() const noexcept {
    return data_ ? data_->failed_ : 0;
}
}
