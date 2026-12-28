/**
 * @file packet.cc
 * @brief Pack scene-linear inputs and immutable graph data for one offline render.
 */

#include "packet.h"
#include "../../../components/nerion-render/scene/scene.h"
#include "../../../components/nerion-render/svm/compiled-graph.h"
#include "../../../components/nerion-render/svm/object-field.h"
#include "../../../components/nerion-render/svm/group-tree.h"
#include "../../../components/nerion-render/scene/ies-profile.h"
#include "../../../components/nerion-render/tracer/trace-exception.h"
#include "../../../components/nerion-render/scene/image-sampler.h"

#include "../../../common/json/nlohmann/json.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <numbers>
#include <unordered_map>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Metadata records exclude mesh and texture payloads, which are streamed as binary.
 */
using Json = nlohmann::json;

/**
 * @brief Convert a packed world vector to an ordered geometric triple.
 * @param value Direction or position in world coordinates.
 * @return XYZ in the original right-handed basis.
 */
Json Vector(glm::vec3 value) {
    return {value.x, value.y, value.z};
}

/**
 * @brief Export a typed socket without evaluating its linked fallback.
 * @param value Linear color, vector, scalar or property.
 * @return Plain JSON value accepted by the node host.
 */
Json Value(const ShaderValue& value) {
    return std::visit(
        [](const auto& item) -> Json {
            using T = std::decay_t<decltype(item)>;
            if constexpr (std::is_same_v<T, Color>) {
                return {item.r_, item.g_, item.b_, item.a_};
            } else if constexpr (std::is_same_v<T, glm::vec3>) {
                return Vector(item);
            } else {
                return item;
            }
        },
        value);
}

/**
 * @brief Serialize an ordered contiguous buffer and surface any partial write.
 * @tparam T Trivially copyable element with checked layout.
 * @param stream Open binary output.
 * @param values Buffer borrowed during the write.
 */
template <typename T>
void Write(std::ostream& stream, std::span<const T> values) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (!values.empty()) {
        stream.write(reinterpret_cast<const char*>(values.data()), values.size_bytes());
    }
}

/**
 * @brief Resample the padded atlas into a bottom-up equirectangular radiance map.
 * @param stream Binary payload following the mesh.
 * @param atlas CPU-readable environment.
 * @param rotation Inverse world orientation in XYZW order.
 * @param gain Linear intensity.
 * @param level Normalized blur level.
 */
void Panorama(
    std::ostream&    stream,
    const Texture&   atlas,
    const glm::vec4& rotation,
    float            gain,
    float            level) {
    /*
     * The host samples longitude about positive Z. Bake the orientation here so geometry,
     * normals and camera rays all stay in the original Y-up scene coordinates.
     */
    constexpr int                 kWidth = 1024, kHeight = kWidth / 2;
    constexpr float               kPi = std::numbers::pi_v<float>;
    std::array<glm::vec3, kWidth> row;
    for (int y = 0; y < kHeight; ++y) {
        const float latitude = kPi * ((y + 0.5f) / kHeight - 0.5f);
        for (int x = 0; x < kWidth; ++x) {
            const float     angle = kPi * (1 - 2 * (x + 0.5f) / kWidth);
            const glm::vec3 direction{
                std::cos(angle) * std::cos(latitude),
                std::sin(angle) * std::cos(latitude),
                std::sin(latitude)};
            row[x] = SampleEnvironmentAtlas(atlas, direction, rotation, level) * gain;
        }
        Write<glm::vec3>(stream, row);
    }
}

/**
 * @brief Deduplicate texture owners and node programs during one synchronous capture.
 */
struct Resources {
    /**
     * @brief Metadata tables indexed by job-local identifiers.
     */
    Json images_ = Json::array(), graphs_ = Json::array();

    /**
     * @brief Identity maps borrow immutable resources from the captured scene.
     */
    std::unordered_map<const Texture*, std::size_t>       textures_;
    std::unordered_map<const CompiledGraph*, std::size_t> programs_;

    /**
     * @brief Binary output open until all material records have been serialized.
     */
    std::ostream& stream_;

    /**
     * @brief Append each unique texture exactly once, preserving sampler and channel transforms.
     * @param image Source texture or empty handle.
     * @return Null for an absent texture, otherwise its zero-based index.
     */
    Json ImageIndex(const std::shared_ptr<const Texture>& image) {
        if (!image) {
            return nullptr;
        }
        const auto [it, added] = textures_.emplace(image.get(), images_.size());
        if (added) {
            const auto  size    = image->GetImage().size_;
            const auto& uv      = image->UvTransform();
            const auto& sampler = image->Sampling();
            images_.push_back({
                {  "width",                                    size.width_},
                { "height",                                   size.height_},
                {   "half",                             image->IsRgba16f()},
                {   "srgb", image->ColorSpace() == TextureColorSpace::SRGB},
                {"channel",                  image->Coordinates().channel_},
                {     "uv",     {uv[0], uv[1], uv[2], uv[4], uv[5], uv[6]}},
                {   "wrap",                           int(sampler.wrap_u_)},
                { "linear",                    int(sampler.magnification_)}
            });
            Write(stream_, image->PixelBytes());
        }
        return it->second;
    }

    /**
     * @brief Export a program in dependency order with identifier-based links.
     * @param program Source retained by the draw packet.
     * @return Index of the program shared by all referencing draws.
     * @throws TraceException For an unknown graph implementation.
     */
    Json Graph(const CompiledGraph& program) {
        const auto [it, added] = programs_.emplace(&program, graphs_.size());
        if (!added) {
            return it->second;
        }
        const auto* source = program.source_.get();
        graphs_.push_back(Records(source ? source->nodes_ : program.nodes_, source));
        return it->second;
    }

    /**
     * @brief Serialize a scope before group substitution for independent evaluation.
     * @param nodes Active original producers in local topological order.
     * @param scope Interface and child definitions, null for an ordinary material.
     * @return Records with graph-local indices and optional nested node trees.
     * @throws std::logic_error For a missing child definition or invalid source link.
     */
    Json Records(const std::vector<ShaderNode>& nodes, const GroupTree* scope) {
        Json records = Json::array();
        for (const auto& node : nodes) {
            Json record{
                { "type",              node.type_},
                {"image", ImageIndex(node.image_)},
                {"links",             node.links_}
            };
            const auto fields = [&](const char* name, const auto& settings) {
                for (const auto& [key, value] : settings) {
                    record[name][key] = Value(value);
                }
            };
            fields("properties", node.properties_);
            fields("inputs", node.inputs_);
            fields("outputs", node.outputs_);
            if (node.ies_) {
                record["photometry"] = node.ies_->Source();
            }
            if (node.curves_) {
                if (node.curves_->extension_ == CurveExtension::HORIZONTAL) {
                    record["curveExtension"] = "HORIZONTAL";
                }
                for (unsigned i = 0; i < node.curves_->size(); ++i) {
                    for (const auto handle : node.curves_->handles_[i]) {
                        record["curveHandles"][std::to_string(i)].push_back(
                            handle == CurveHandle::AUTO           ? "AUTO"
                            : handle == CurveHandle::AUTO_CLAMPED ? "AUTO_CLAMPED"
                                                                  : "VECTOR");
                    }
                    for (const auto p : (*node.curves_)[i]) {
                        record["curves"][std::to_string(i)].push_back({p.x, p.y});
                    }
                }
            }
            if (node.ramp_) {
                for (const auto& stop : *node.ramp_) {
                    record["ramp"].push_back({stop.position_, Value(stop.color_)});
                }
            }
            if (scope && node.type_ == "group") {
                const auto& child    = *scope->children_.at(records.size());
                record["definition"] = {
                    {"nodes", Records(child.nodes_, &child)},
                    {"inputs", child.inputs_},
                    {"outputs", child.outputs_},
                    {"domains", child.domains_}
                };
            }
            records.push_back(std::move(record));
        }
        return records;
    }

    /**
     * @brief Preserve node programs or translate conventional imported materials.
     * @param draw Frozen geometry and material bindings.
     * @return Draw-local material metadata.
     */
    Json Material(const Draw& draw) {
        const auto& material = draw.Material();
        if (material.shader_program_) {
            return {
                {     "graph",              Graph(*material.shader_program_)},
                {"colorLayer", std::string(draw.geometry_->ColorLayerName())},
                {   "uvLayer",    std::string(draw.geometry_->UvLayerName())}
            };
        }
        const auto* pbr  = material.Standard();
        const auto* lit  = material.Surface();
        const auto  tint = draw.MaterialColor();
        return {
            {        "tint",                                                    Value(tint)},
            {     "opacity",                                             material.Opacity()},
            {         "lit",                                                 material.Lit()},
            {     "diffuse",                                  material.Diffuse() != nullptr},
            {         "map",                                      ImageIndex(material.map_)},
            {   "roughness",                                      pbr ? pbr->roughness_ : 1},
            {    "metallic",                                      pbr ? pbr->metalness_ : 0},
            {         "ior",                                         pbr ? pbr->ior_ : 1.5f},
            {"transmission",                                   pbr ? pbr->transmission_ : 0},
            {        "coat",                                      pbr ? pbr->clearcoat_ : 0},
            {      "normal",             lit ? ImageIndex(lit->normal_map_) : Json(nullptr)},
            {      "packed", pbr ? ImageIndex(pbr->metallic_roughness_map_) : Json(nullptr)},
            {    "emission",                          Value(lit ? lit->emissive_ : Color{})},
            {    "strength",                             lit ? lit->emissive_intensity_ : 0},
            {"emissive_map",           lit ? ImageIndex(lit->emissive_map_) : Json(nullptr)}
        };
    }
};

/**
 * @brief Serialize directional, point, spot and rectangular emitters after parent transforms.
 * @param lighting Packed scene lights with camera-layer filtering already applied.
 * @return Analytic emitter records in sampling order.
 */
Json Lights(const SceneLighting& lighting) {
    const auto punctual   = static_cast<int>(lighting.camera_.w);
    const auto rectangles = static_cast<int>(lighting.environment_.w);
    Json       records    = Json::array();

    /*
     * Area lights grow backwards from the end of the packed light array.
     */
    for (int i = 0; i < punctual + rectangles; ++i) {
        const bool area     = i >= punctual;
        const auto slot     = area ? SceneLighting::capacity_ - 1 - (i - punctual) : i;
        const auto position = lighting.lights_[slot];
        const auto energy   = lighting.energy_[slot];
        const auto cone     = lighting.cones_[slot];
        records.push_back({
            {"position",                          Vector(position)},
            {  "energy",                            Vector(energy)},
            {    "axis",                              Vector(cone)},
            {"distance",                                position.w},
            {   "inner",                                  energy.w},
            {   "outer",                                    cone.w},
            {    "area",                                      area},
            {   "decay", lighting.light_decay_[slot / 4][slot % 4]}
        });
    }
    return records;
}

}

/**
 * @brief Stream all large buffers before committing the metadata file.
 * @param directory Exclusive per-job storage.
 * @param scene Prepared geometry and immutable inputs.
 * @param options Validated frame controls.
 * @param panorama Optional original studio image, independent of the native prefilter.
 * @param strength Linear gain of the reference Background node.
 * @param source Scene with original object names, pass indices and display colors.
 * @throws std::exception On invalid packet settings or file errors.
 */
void WritePacket(
    const std::filesystem::path& directory,
    const TraceScene&            scene,
    const TraceOptions&          options,
    const Texture*               panorama,
    float                        strength,
    const Scene*                 source) {
    static_assert(
        sizeof(CapturedVertex) == 76 && sizeof(CapturedFace) == 28 && sizeof(TracePrimitive) == 48);
    if constexpr (std::endian::native != std::endian::little) {
        throw TraceException{
            TraceError::UNSUPPORTED, "Cycles packet requires little-endian floats"};
    }
    if (!scene.planes_.empty() || scene.local_clipping_) {
        throw TraceException{TraceError::UNSUPPORTED, "Cycles packet cannot apply clipping planes"};
    }

    /*
     * The companion reader consumes geometry, optional panoramas and unique textures in order.
     */
    std::ofstream stream;
    stream.exceptions(std::ios::failbit | std::ios::badbit);
    stream.open(directory / "scene.bin", std::ios::binary);
    Write<CapturedVertex>(stream, scene.vertices_);
    Write<CapturedFace>(stream, scene.faces_);
    Write<TracePrimitive>(stream, scene.primitives_);
    Json worldSource = nullptr;
    if (panorama) {
        if (!panorama->IsRgba16f()) {
            throw std::invalid_argument("Expected a linear RGBA16F world image");
        }
        const auto size = panorama->GetImage().size_;
        worldSource     = Json{
                {   "width",  size.width_},
                {  "height", size.height_},
                {    "half",         true},
                {    "srgb",        false},
                {"strength",     strength}
        };
        Write(stream, panorama->PixelBytes());
    } else if (scene.environment_ && !scene.uniform_environment_) {
        Panorama(
            stream,
            *scene.environment_,
            scene.environment_rotation_,
            scene.environment_intensity_,
            0);
    }
    if (scene.sky_ && !panorama) {
        Panorama(stream, *scene.sky_, scene.sky_rotation_, scene.sky_intensity_, scene.sky_level_);
    }

    /*
     * Native frame settings are carried across without applying a display transform.
     */
    Resources resources{.stream_ = stream};
    Json      materials = Json::array();
    /*
     * Capture the original inputs for Blender independently of the bound
     * SVM rows. The integrator has already released borrowed scene pointers.
     */
    std::unordered_map<std::uint64_t, const Object3D*> objects;
    /*
     * A generated tangent may use only the original vertex stream in the
     * renderer. The reference still needs the object's untransformed box.
     */
    const auto usesTangent = [](const CompiledGraph& graph) {
        return std::ranges::any_of(
            graph.nodes_, [](const auto& node) { return node.type_ == "tangent"; });
    };
    if (source && std::ranges::any_of(scene.draws_, [&](const Draw& draw) {
            const auto& graph = draw.Material().shader_program_;
            return graph &&
                   (graph->object_fields_ || graph->forward_object_fields_ || usesTangent(*graph));
        })) {
        for (const auto& child : source->Children()) {
            child->Traverse([&](const Object3D& node) { objects.emplace(node.Id(), &node); });
        }
    }
    for (const auto& draw : scene.draws_) {
        auto        record   = resources.Material(draw);
        const auto& material = draw.Material();
        const bool  tangent  = material.shader_program_ && usesTangent(*material.shader_program_);
        const auto  fields   = material.shader_program_
                                   ? (material.shader_program_->object_fields_ |
                                   material.shader_program_->forward_object_fields_)
                                   : 0u;
        if (fields || tangent) {
            const auto& node = *objects.at(draw.sort_id_);
            record["object"] = {
                {         "name",                node.name_},
                {        "color", Value(node.object_color_)},
                {        "index",          node.pass_index_},
                {"materialIndex",      material.pass_index_},
                {       "origin",    Vector(draw.model_[3])}
            };
            /*
             * Preserve the linear part separately. The trace stream already
             * contains world vertices, so the reference must undo this basis
             * before asking its own object transform node to evaluate it.
             */
            if (tangent || (fields & (kModelFields | ObjectBit(ObjectField::GENERATED)))) {
                record["object"]["basis"] = {
                    Vector(draw.model_[0]), Vector(draw.model_[1]), Vector(draw.model_[2])};
            }
        }
        if (fields &
            (ObjectBit(ObjectField::ATTRIBUTE) | ObjectBit(ObjectField::INSTANCE_ATTRIBUTE))) {
            const auto& node = *objects.at(draw.sort_id_);
            for (const auto& [name, value] : node.attributes_.Entries()) {
                record["object"]["attributes"][name] = {value.x, value.y, value.z, value.w};
            }
        }
        materials.push_back(std::move(record));
    }
    stream.close();
    const auto& light     = scene.lighting_;
    Json        gradients = Json::array();
    for (const auto& term : light.diffuse_gradient_) {
        gradients.push_back(Vector(term));
    }
    Json packet{
        {              "size",{options.size_.width_, options.size_.height_}                              },
        {              "seed",                                  options.seed_},
        {           "samples",                     options.samples_per_pixel_},
        {           "bounces",                           options.max_bounces_},
        {            "glossy",                         options.filter_glossy_},
        {           "threads",                           options.cpu_threads_},
        {           "denoise",                               options.denoise_},
        {            "guides",                        options.denoise_guides_},
        {             "index",              options.device_index_.value_or(0)},
        {               "eye",                             Vector(scene.eye_)},
        {           "forward",                         Vector(scene.forward_)},
        {             "right",                           Vector(scene.right_)},
        {                "up",                              Vector(scene.up_)},
        {            "bounds",                                  scene.bounds_},
        {              "near",                                    scene.near_},
        {               "far", std::isfinite(scene.far_) ? scene.far_ : 1e10f},
        {            "radius",                                  scene.lens_.x},
        {             "focus",                                  scene.lens_.y},
        {             "ortho",                            scene.orthographic_},
        {        "background",                       Value(scene.background_)},
        {       "worldSource",                         std::move(worldSource)},
        {       "environment",                       bool(scene.environment_)},
        {"uniformEnvironment",
         scene.uniform_environment_
         ? Json(Vector(*scene.uniform_environment_ * scene.environment_intensity_))
         : Json(nullptr)                                                     },
        {               "sky",                               bool(scene.sky_)},
        {           "ambient",                         Vector(light.ambient_)},
        {         "gradients",                           std::move(gradients)},
        {            "lights",                                  Lights(light)},
        {          "vertices",                         scene.vertices_.size()},
        {             "faces",                            scene.faces_.size()},
        {            "images",                   std::move(resources.images_)},
        {            "graphs",                   std::move(resources.graphs_)},
        {         "materials",                           std::move(materials)}
    };
    if (source) {
        if (source->ambient_occlusion_distance_ != 10.f) {
            packet["aoDistance"] = source->ambient_occlusion_distance_;
        }
        for (const auto& [name, value] : source->attributes_.Entries()) {
            packet["viewAttributes"][name] = {value.x, value.y, value.z, value.w};
        }
    }
    std::ofstream metadata;
    metadata.exceptions(std::ios::failbit | std::ios::badbit);
    metadata.open(directory / "scene.json");
    metadata << packet;
    metadata.close();
}

}
