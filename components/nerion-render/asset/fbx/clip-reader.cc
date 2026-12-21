/**
 * @file clip-reader.cc
 * @brief Imports local transform and morph curves as ordinary NXR animation tracks.
 */

#include "clip-reader.h"
#include "scalar-curve.h"
#include "transform.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <stdexcept>

namespace XOS::Nerion::Detail::fbx {
namespace {

/**
 * @brief FBX KTime ticks per second as used by Three.js r187.
 */
constexpr double kTicksPerSecond = 46186158000.0;

/**
 * @brief Stable storage for source curves that may be connected into several takes.
 */
using CurveCache = std::map<std::int64_t, ScalarCurve>;

/**
 * @brief Axis bindings in translation, rotation and scale order.
 */
using TransformCurves = std::array<const ScalarCurve*, 9>;

/**
 * @brief Source interval and timeline origin for an imported stack.
 */
struct ClipWindow {
    /**
     * @brief KTime tick that corresponds to mixer time zero.
     */
    std::int64_t start_;

    /**
     * @brief Final source tick used to determine clip duration.
     */
    std::int64_t stop_;

    /**
     * @brief Whether the loader inserts samples at authored stack boundaries.
     */
    bool trim_;
};

/**
 * @brief Resolve a scalar axis or morph channel from an FBX curve-node property suffix.
 * @param property Connection property such as d|X or d|DeformPercent.
 * @return XYZ index, or zero for a scalar percentage. Empty for unrelated properties.
 */
std::optional<std::size_t> Axis(std::string_view property) {
    const auto separator = property.rfind('|');
    const auto suffix    = separator == property.npos ? property : property.substr(separator + 1);
    if (suffix == "X" || suffix == "DeformPercent") {
        return 0;
    }
    if (suffix == "Y") {
        return 1;
    }
    if (suffix == "Z") {
        return 2;
    }
    return std::nullopt;
}

/**
 * @brief Load only curves connected to a playable node property.
 * @param graph File connection index.
 * @param node AnimationCurveNode ID.
 * @param cache Stable storage for parsed scalar keys.
 * @return The available X, Y, Z or scalar curves.
 */
std::array<const ScalarCurve*, 3> Curves(const Graph& graph, std::int64_t node, CurveCache& cache) {
    std::array<const ScalarCurve*, 3> result{};
    for (const auto& link : graph.Children(node)) {
        const auto* element = graph.Object(link.object_, "AnimationCurve");
        const auto  axis    = Axis(link.property_);
        if (!element || !axis) {
            continue;
        }
        const auto [where, inserted] = cache.try_emplace(link.object_);
        if (inserted) {
            where->second = ReadScalarCurve(*element);
        }
        if (!where->second.times_.empty()) {
            result[*axis] = &where->second;
        }
    }
    return result;
}

/**
 * @brief Resolve supported local channels to offsets in the axis table.
 * @param property Name of a model property addressed by the curve node.
 * @return First component in the table, or empty for other properties.
 */
std::optional<std::size_t> TransformOffset(std::string_view property) {
    if (property == "Lcl Translation") {
        return 0;
    }
    if (property == "Lcl Rotation") {
        return 3;
    }
    if (property == "Lcl Scaling") {
        return 6;
    }
    return std::nullopt;
}

/**
 * @brief Read optional FBX stack boundary ticks without a float conversion.
 * @param stack Source take.
 * @param property LocalStart or LocalStop.
 * @return Authored tick when present.
 */
std::optional<std::int64_t> TickProperty(const Element& stack, std::string_view property) {
    const auto* field = Property(stack, property);
    if (!field || field->values_.empty()) {
        return std::nullopt;
    }
    if (const auto* tick = std::get_if<std::int64_t>(&field->values_.back())) {
        return *tick;
    }
    return std::nullopt;
}

/**
 * @brief Gather one shared integer timeline from the playable source axes.
 * @param curves Relevant transform or morph curves in binding order.
 * @param window Clip timeline and optional trimmed boundaries.
 * @return Sorted distinct samples in KTime ticks.
 */
std::vector<std::int64_t> KeyTimes(
    std::span<const ScalarCurve* const> curves,
    const ClipWindow&                   window) {
    std::vector<std::int64_t> times;
    if (window.trim_) {
        times = {window.start_, window.stop_};
    }
    for (const auto* curve : curves) {
        if (!curve) {
            continue;
        }
        const auto first = std::ranges::lower_bound(curve->times_, window.start_);
        const auto last  = std::ranges::upper_bound(curve->times_, window.stop_);
        times.insert(times.end(), first, last);
    }
    std::ranges::sort(times);
    const auto duplicates = std::ranges::unique(times);
    times.erase(duplicates.begin(), duplicates.end());
    return times;
}

/**
 * @brief Resolve three independently keyed channels at a shared time.
 * @param curves Translation, rotation or scale axes.
 * @param fallback Authored components used for axes without curves.
 * @param time Source sampling position in KTime ticks.
 * @return Value vector with authored defaults on missing axes.
 */
glm::vec3
SampleAxes(std::span<const ScalarCurve* const, 3> curves, glm::vec3 fallback, double time) {
    for (std::size_t axis = 0; axis < curves.size(); ++axis) {
        if (curves[axis]) {
            fallback[static_cast<glm::length_t>(axis)] =
                static_cast<float>(curves[axis]->Sample(time));
        }
    }
    return fallback;
}

/**
 * @brief Project integer FBX time into a clip-relative seconds value.
 * @param sample Source tick, with possible fractional ticks in resampled rotations.
 * @param window Clip timeline and optional trimmed boundaries.
 * @return Mixer time in seconds.
 */
float Seconds(double sample, const ClipWindow& window) {
    return static_cast<float>((sample - static_cast<double>(window.start_)) / kTicksPerSecond);
}

/**
 * @brief Bind a validated transform property to its scene node.
 * @param property Node position, rotation or scale.
 * @param node Loaded node borrowing this track's updates.
 * @return Empty track ready for samples.
 */
AnimationTrack TransformTrack(
    AnimationTrack::Property      property,
    const std::shared_ptr<Group>& node) {
    AnimationTrack track;
    track.property_ = property;
    track.node_     = node;
    return track;
}

/**
 * @brief Publish a transform sample, replacing an earlier key at the same float time.
 * @param track Destination track.
 * @param time Clip-relative time in seconds.
 * @param value Layout expected by the mixer for this track's property.
 */
void PushKey(AnimationTrack& track, float time, const std::array<float, 4>& value) {
    if (!track.times_.empty() && track.times_.back() == time) {
        track.keys_.back() = value;
    } else {
        track.times_.push_back(time);
        track.keys_.push_back(value);
    }
}

/**
 * @brief Bake a node's authored pivot transform into standard mixer TRS samples.
 * @param result Tracks of the clip being imported.
 * @param model Loaded node that will receive the samples.
 * @param source Cached FBX transform defaults and pivot chain.
 * @param curves Local translation, rotation and scale axes.
 * @param window Clip timeline and optional trimmed boundaries.
 */
void BakeTransform(
    AnimationClip&                result,
    const std::shared_ptr<Group>& model,
    const TransformSource&        source,
    const TransformCurves&        curves,
    const ClipWindow&             window) {
    const auto times = KeyTimes(curves, window);
    if (times.empty()) {
        return;
    }
    const auto rotation    = LocalRotation(source, source.rotation_);
    const auto position    = LocalTranslation(source, source.translation_, rotation, source.scale_);
    const auto orientation = glm::normalize(glm::quat_cast(rotation));
    // Release the static matrix override only after transferring the identical base pose to TRS.
    model->position_.Set(position.x, position.y, position.z);
    model->scale_.Set(source.scale_.x, source.scale_.y, source.scale_.z);
    model->quaternion_ = {orientation.x, orientation.y, orientation.z, orientation.w};
    model->matrix_.reset();

    using Property              = AnimationTrack::Property;
    auto       translationTrack = TransformTrack(Property::POSITION, model);
    auto       rotationTrack    = TransformTrack(Property::ROTATION, model);
    auto       scaleTrack       = TransformTrack(Property::SCALE, model);
    const auto axes             = std::span{curves};
    const auto hasKey           = [](const ScalarCurve* curve) { return curve != nullptr; };
    const bool rotationKeys     = std::ranges::any_of(axes.subspan<3, 3>(), hasKey);
    const bool scaleKeys        = std::ranges::any_of(axes.last<3>(), hasKey);
    const bool movingPivot =
        source.inner_offset_ != glm::vec3{} || source.scale_pivot_ != glm::vec3{};
    // Rotation and scale can move the origin even when translation has no authored curve.
    const bool positionKeys = std::ranges::any_of(axes.first<3>(), hasKey) ||
                              (rotationKeys && movingPivot) ||
                              (scaleKeys && source.scale_pivot_ != glm::vec3{});
    const auto sample = [&](double tick, const glm::vec3& r) {
        const auto s     = SampleAxes(axes.last<3>(), source.scale_, tick);
        const auto basis = rotationKeys ? LocalRotation(source, r) : rotation;
        const auto time  = Seconds(tick, window);
        if (positionKeys) {
            const auto t = SampleAxes(axes.first<3>(), source.translation_, tick);
            const auto p = LocalTranslation(source, t, basis, s);
            PushKey(translationTrack, time, {p.x, p.y, p.z, 0});
        }
        if (rotationKeys) {
            const auto q = glm::normalize(glm::quat_cast(basis));
            PushKey(rotationTrack, time, {q.x, q.y, q.z, q.w});
        }
        if (scaleKeys) {
            PushKey(scaleTrack, time, {s.x, s.y, s.z, 0});
        }
    };

    const auto euler = [&](double tick) {
        return SampleAxes(axes.subspan<3, 3>(), source.rotation_, tick);
    };
    double previousTick  = static_cast<double>(times.front());
    auto   previousEuler = euler(previousTick);
    sample(previousTick, previousEuler);
    for (const auto sourceTick : std::span{times}.subspan(1)) {
        const double tick         = static_cast<double>(sourceTick);
        const auto   currentEuler = euler(tick);
        auto         difference   = glm::dvec3{currentEuler} - glm::dvec3{previousEuler};
        double       span         = 0;
        for (glm::length_t axis = 0; axis < 3; ++axis) {
            if (std::abs(difference[axis]) > 180 && std::abs(previousEuler[axis]) <= 180 &&
                std::abs(currentEuler[axis]) <= 180) {
                // Canonical angles can cross the +/-180 seam without a full authored turn.
                difference[axis] = std::remainder(difference[axis], 360.0);
            }
            span = std::max(span, std::abs(difference[axis]));
        }
        // Keep an offset pivot on its rotation arc and preserve explicit turns when converting
        // to quaternion keys, which otherwise interpolate along the shortest arc.
        const double  segments     = std::ceil(span / (movingPivot ? 7.5 : 120.0));
        constexpr int kMaxSegments = 4096;
        if (segments > kMaxSegments) {
            throw std::invalid_argument("FBX rotation spans too many degrees between keys");
        }
        const auto divisions = static_cast<int>(segments);
        if (movingPivot || span >= 180) {
            for (int step = 1; step < divisions; ++step) {
                const double fraction = double(step) / divisions;
                sample(
                    std::lerp(previousTick, tick, fraction),
                    glm::vec3{glm::dvec3{previousEuler} + fraction * difference});
            }
        }
        sample(tick, currentEuler);
        previousTick  = tick;
        previousEuler = currentEuler;
    }
    for (auto* track : {&translationTrack, &rotationTrack, &scaleTrack}) {
        if (track->keys_.empty()) {
            continue;
        }
        // Constant tracks still restore their property when changing clips, with only one key.
        if (std::ranges::all_of(
                track->keys_, [&](const auto& value) { return value == track->keys_.front(); })) {
            track->keys_.resize(1);
            track->times_.resize(1);
        }
        result.tracks_.emplace_back(std::move(*track));
    }
}

/**
 * @brief Bake only keyed shape weights and keep the other channels available to the application.
 * @param result Clip receiving the track.
 * @param morph Shared control state for one logical geometry instance.
 * @param curves Scalar curves in application weight order.
 * @param window Clip timeline and optional trimmed boundaries.
 */
void BakeMorph(
    AnimationClip&                       result,
    const std::shared_ptr<MorphWeights>& morph,
    std::span<const ScalarCurve* const>  curves,
    const ClipWindow&                    window) {
    const auto times = KeyTimes(curves, window);
    if (times.empty()) {
        return;
    }
    AnimationTrack track;
    track.property_ = AnimationTrack::Property::MORPH_WEIGHTS;
    track.morph_    = morph;
    for (std::size_t target = 0; target < curves.size(); ++target) {
        if (curves[target]) {
            track.morph_indices_.push_back(target);
        }
    }
    track.times_.reserve(times.size());
    track.weight_keys_.reserve(times.size() * track.morph_indices_.size());
    for (const auto tick : times) {
        const auto seconds = Seconds(static_cast<double>(tick), window);
        if (!track.times_.empty() && track.times_.back() == seconds) {
            track.weight_keys_.resize(track.weight_keys_.size() - track.morph_indices_.size());
        } else {
            track.times_.push_back(seconds);
        }
        for (const auto target : track.morph_indices_) {
            track.weight_keys_.push_back(
                static_cast<float>(curves[target]->Sample(static_cast<double>(tick)) / 100.0));
        }
    }
    result.tracks_.emplace_back(std::move(track));
}

}  // namespace

/**
 * @brief Parse the first connected animation layer of each stack as in Three.js r187.
 * @param graph Parsed source and connection index.
 * @param nodes Resolved model and joint nodes.
 * @param morphs Destination weights keyed by FBX deformer channel identity.
 * @param range Select source key bounds or the explicit stack interval.
 * @return Named transform and morph tracks ready for AnimationMixer.
 */
std::vector<std::shared_ptr<const AnimationClip>> ReadClips(
    const Graph&         graph,
    const ModelNodes&    nodes,
    const MorphBindings& morphs,
    FBXLoader::ClipRange range) {
    std::vector<std::shared_ptr<const AnimationClip>> clips;
    CurveCache                                        cache;
    for (const auto& stack : graph.Objects()) {
        if (stack.name_ != "AnimationStack") {
            continue;
        }
        const auto layers = graph.Children(stack.Integer());
        const auto layer  = std::ranges::find_if(layers, [&](const Connection& link) {
            return link.property_.empty() && graph.Object(link.object_, "AnimationLayer");
        });
        if (layer == layers.end()) {
            continue;
        }

        std::map<std::int64_t, TransformCurves>                                  transformCurves;
        std::map<std::shared_ptr<MorphWeights>, std::vector<const ScalarCurve*>> morphCurves;
        std::optional<std::int64_t>                                              first;
        std::optional<std::int64_t>                                              last;
        // Resolve by original IDs so duplicate display names and shared geometries remain safe.
        for (const auto& link : graph.Children(layer->object_)) {
            if (!link.property_.empty() || !graph.Object(link.object_, "AnimationCurveNode")) {
                continue;
            }
            const auto axes = Curves(graph, link.object_, cache);
            if (std::ranges::all_of(axes, [](const auto* curve) { return curve == nullptr; })) {
                continue;
            }
            bool bound = false;
            for (const auto& target : graph.Parents(link.object_)) {
                if (const auto offset = TransformOffset(target.property_);
                    offset && nodes.contains(target.object_)) {
                    auto& channels = transformCurves[target.object_];
                    for (std::size_t axis = 0; axis < axes.size(); ++axis) {
                        if (axes[axis]) {
                            channels[*offset + axis] = axes[axis];
                        }
                    }
                    bound = true;
                } else if (target.property_ == "DeformPercent" && axes[0]) {
                    const auto [begin, end] = morphs.equal_range(target.object_);
                    for (auto binding = begin; binding != end; ++binding) {
                        const auto& [weights, index] = binding->second;
                        auto [where, inserted] =
                            morphCurves.try_emplace(weights, weights->Values().size());
                        where->second[index] = axes[0];
                        bound                = true;
                    }
                }
            }
            if (bound) {
                for (const auto* curve : axes) {
                    if (curve) {
                        first =
                            std::min(first.value_or(curve->times_.front()), curve->times_.front());
                        last = std::max(last.value_or(curve->times_.back()), curve->times_.back());
                    }
                }
            }
        }
        if (!first) {
            continue;
        }

        ClipWindow window{std::min<std::int64_t>(0, *first), *last, false};
        if (range == FBXLoader::ClipRange::TAKE) {
            const auto start = TickProperty(stack, "LocalStart");
            const auto stop  = TickProperty(stack, "LocalStop");
            if (start && stop && *stop > *start) {
                window = {*start, *stop, true};
            }
        }
        auto clip       = std::make_shared<AnimationClip>();
        clip->name_     = Name(stack);
        clip->duration_ = Seconds(static_cast<double>(window.stop_), window);
        for (const auto& [id, curves] : transformCurves) {
            BakeTransform(
                *clip,
                nodes.at(id),
                ReadTransformSource(*graph.Object(id, "Model")),
                curves,
                window);
        }
        for (const auto& [weights, curves] : morphCurves) {
            BakeMorph(*clip, weights, curves, window);
        }
        if (!clip->tracks_.empty()) {
            clips.emplace_back(std::move(clip));
        }
    }
    return clips;
}

}  // namespace XOS::Nerion::Detail::fbx
