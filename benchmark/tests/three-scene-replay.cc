/**
 * @file three-scene-replay.cc
 * @brief Replay a batch of observed r187 scene inputs through one selected Nerion device.
 * @details Use --backend=metal --input=SCENES --output=IMAGES --list=IDS with one id per line.
 * No browser frame or renderer output is consumed by this executable.
 */

#include "official-room.h"
#include "official-frame-sequence.h"
#include "../../components/nerion/scene/light/progressive-light-map.h"
#include <glm/gtc/type_ptr.hpp>
#include "../../components/nerion/renderable/volume.h"
#include "../../components/nerion/postprocess/halftone-options.h"
#include "three-clear-sky.h"
#include "../../components/nerion/renderable/reflector.h"
#include "../../components/nerion/scene/cube-texture.h"
#include "../../components/nerion/scene/light/rect-area.h"
#include "../../components/nerion/scene/light/probe.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/renderable/instanced-mesh.h"
#include "../../components/nerion/renderable/line.h"
#include "../../components/nerion/renderable/points.h"
#include "../../components/nerion/renderable/sprite.h"
#include "../../components/nerion/scene/camera/cube.h"
#include "../../components/nerion/scene/camera/array.h"
#include "../../components/nerion/scene/light/sun.h"
#include "../../components/nerion/scene/ibl/environment.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/light/hemisphere.h"
#include "../../components/nerion/scene/light/point.h"
#include "../../components/nerion/scene/light/spot.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include "../tracer/trace-replay.h"
#if defined(NXR_REPLAY_TRACING)
#include "material-light-room.h"
#endif

#include <algorithm>
#include <charconv>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Nerion::test {
namespace {

using Matrix = std::array<float, 16>;
using Map    = std::shared_ptr<const Texture>;

/**
 * @brief Material tables precede image bytes so the browser can deduplicate texture sources.
 */
struct MaterialRecord {
    /**
     * @brief Shading model, face mode, coverage, depth, wireframe and point flags.
     */
    std::array<std::uint32_t, 7> flags_;

    /**
     * @brief One-based base color, normal, roughness and metalness image references.
     */
    std::array<std::uint32_t, 4> maps_;

    /**
     * @brief Linear base, emission and specular colors, followed by surface parameters.
     */
    std::array<float, 21> values_;

    /**
     * @brief Emission, AO, opacity, height, displacement, specular, light, matcap,
     *        gradient, transmission and thickness maps. Zero always denotes an absent map.
     */
    std::array<std::uint32_t, 11> extra_{};

    /**
     * @brief Face normals, cutout, polygon offset, normal space, blending, fog and color write.
     */
    std::array<std::uint32_t, 8> raster_{0, 0, 0, 0, 0, 1, 1, 1};

    /**
     * @brief Material-local binding to the scene packet’s shared cube texture.
     * @details Initial values preserve the older NXR2 packet defaults.
     */
    MeshEnvironmentParameters environment_{};

    /**
     * @brief World-space planes and intersection and shadow policy for this material.
     */
    MaterialClipping clipping_;

    /**
     * @brief Keep transparent triangles in a single submission when requested by the material.
     */
    bool force_single_pass_{};

    /**
     * @brief Hold independent RGB and alpha blend equations for custom draws.
     */
    MaterialCustomBlend custom_blend_{};

    /**
     * @brief Optional physical fields are initialized for legacy packet compatibility.
     */
    std::array<float, 14> surface_{1, 1, 1, 0, 1, 0, 0, 0, 0, 0, 1, 1, 1, 1};

    /**
     * @brief Coat scale, anisotropy, film, sheen, diffuse roughness and volume attenuation.
     */
    std::array<float, 18> layers_{1, 1, 0, 0, 0, 1.3f, 100, 400, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1};

    /**
     * @brief Physical map slots in capture order. Older packets have no layer textures.
     */
    std::array<std::uint32_t, 11> layer_maps_{};
};

/**
 * @brief Read one bounded little-endian scene. Reject truncated or inconsistent input
 * before submission. All object and texture tables are released at the end of the frame.
 */
class SceneReader final {
public:
    /**
     * @brief Load only the scene input selected by the caller's allowlisted identifier.
     */
    explicit SceneReader(const std::filesystem::path& path) {
        static_assert(std::endian::native == std::endian::little);
        std::ifstream stream(path, std::ios::binary | std::ios::ate);
        const auto size = stream.tellg();
        if (size <= 0 || size > 160 * 1024 * 1024) {
            throw std::runtime_error("Invalid or missing scene data");
        }
        bytes_.resize(static_cast<std::size_t>(size));
        if (!stream.seekg(0).read(reinterpret_cast<char*>(bytes_.data()), size)) {
            throw std::runtime_error("Incomplete scene data");
        }
    }

    /**
     * @brief Submit the frozen camera and its visible renderables to the requested backend.
     */
    Image Render(
        Isolated& renderer, const IsolatedOptions* benchmark, Image& movingFrame,
        [[maybe_unused]] const TraceReplay& trace) {
        const auto protocol = Word();
        const bool oriented = protocol == 0x4252584e;
        const bool fields   = oriented || protocol == 0x4152584e;
        const bool optical  = fields || protocol == 0x3952584e;
        const bool captures = optical || protocol == 0x3852584e;
        const bool blending = captures || protocol == 0x3752584e;
        const bool streams  = blending || protocol == 0x3652584e;
        const bool spatial  = streams || protocol == 0x3552584e;
        const bool physical = spatial || protocol == 0x3452584e;
        const bool extended = physical || protocol == 0x3352584e;
        if (!extended && protocol != 0x3252584e) {
            throw std::runtime_error("Unknown scene protocol");
        }
        const PixelSize size{int(Word(8192)), int(Word(8192))};
        if (size.width_ * size.height_ > 4194304 || !size.width_ || !size.height_) {
            throw std::runtime_error("Unsupported viewport");
        }
        auto owner = std::make_shared<Scene>();
        auto& scene = *owner;
        /*
         * The low bit retains the original packet layout. Older protocols
         * only carried the canvas multisampling switch.
         */
        const auto raster = Word(streams ? 7 : physical ? 3 : 1);
        scene.SetMsaaSamples((raster & 1) ? 4 : 1);
        scene.prefer_reversed_depth_ = (raster & 2) != 0;
        scene.mirrored_msaa_         = true;
        constexpr std::array mappings{ToneMapping::NONE, ToneMapping::LINEAR, ToneMapping::REINHARD,
                                     ToneMapping::CINEON, ToneMapping::ACES_FILMIC, ToneMapping::NONE,
                                     ToneMapping::AGX, ToneMapping::NEUTRAL};
        const auto tone     = mappings.at(Word(7));
        const auto exposure = Values<1>()[0];
        renderer.SetOutputTransform((raster & 4) ? OutputTransform{} :
                                    OutputTransform::DisplaySrgb(tone, exposure));
        scene.background_ = Tint();
        if (fields && Word(1)) {
            /*
             * The incoming color target is half float. Preserve values above
             * one until mark coverage is evaluated.
             */
            renderer.SetOutputTransform({.linear_hdr_ = true});
            HalftoneOptions options;
            options.shape_     = static_cast<HalftoneOptions::Shape>(Word(5));
            options.blend_     = static_cast<HalftoneOptions::Blend>(Word(5));
            options.grayscale_ = Word(1);
            options.enabled_   = !Word(1);
            const auto values  = Values<6>();
            options.radius_    = values[0];
            options.rotations_ = {values[1], values[2], values[3]};
            options.scatter_   = values[4];
            options.blending_  = values[5];
            scene.SetPostEffects({PostEffect::Halftone(options)});
        }
        if (optical && Word(1)) {
            const auto lens = Values<3>();
            scene.SetPostEffects({PostEffect::Bokeh(lens[0], lens[1], lens[2])});
        }
        const auto camera = ReadCamera();
        std::unique_ptr<ArrayCamera> views;
        if (spatial) {
            /*
             * Viewports are already top-down. Bound total allocation as well as
             * the child count since each child can retain its own attachments.
             */
            const auto children = Word(256);
            if (children) {
                views = std::make_unique<ArrayCamera>(owner);
            }
            double area = 0;
            for (unsigned i = 0; i < children; ++i) {
                std::shared_ptr<Camera> eye = ReadCamera();
                const auto rect = Values<4>();
                area += double(rect[2]) * rect[3];
                if (!(rect[2] > 0 && rect[3] > 0 && rect[2] <= 8192 && rect[3] <= 8192 &&
                      area <= 8388608)) {
                    throw std::runtime_error("Invalid camera array extent");
                }
                views->AddCamera(eye, {rect[0], rect[1], rect[2], rect[3]});
            }
            scene.SetClippingPlanes(ReadPlanes());
            scene.local_clipping_enabled_ = Word(1);
        }
        const auto room = ReadEnvironment(renderer, scene, physical, oriented);
        /*
         * Allocate the shared identity before constructing materials.
         * Delay all six draws until the frozen pose has been restored.
         */
        std::shared_ptr<CubeCamera> probe;
        std::vector<std::shared_ptr<Object3D>> receivers;
        if (captures && Word(1)) {
            if (cube_) {
                throw std::runtime_error("Conflicting scene cube bindings");
            }
            const int side = int(Word(1024));
            const bool hdr = Word(1);
            const auto lens = Values<5>();
            auto target = std::make_shared<CubeRenderTarget>(side, hdr);
            cube_ = target->GetTexture();
            probe = std::make_shared<CubeCamera>(lens[0], lens[1], target);
            probe->position_ = {lens[2], lens[3], lens[4]};
        }
        const auto lights = Word(16384);
        for (unsigned i = 0; i < lights; ++i) {
            ReadLight(scene, extended, spatial);
        }
        const auto count = Word(250000);
        std::vector<MaterialRecord> records(count);
        for (auto& material : records) {
            Consume(std::span{material.flags_});
            Consume(std::span{material.maps_});
            material.values_ = Values<21>();
            if (extended) {
                Consume(std::span{material.extra_});
                Consume(std::span{material.raster_});
                material.surface_ = Values<14>();
                if (physical) {
                    material.layers_ = Values<18>();
                    Consume(std::span{material.layer_maps_});
                }
                if (cube_) {
                    const bool bound   = Word(1);
                    const bool refract = Word(1);
                    const auto combine = Word(2);
                    const auto optics  = Values<2>();
                    auto& binding = material.environment_;
                    using Mode = MeshEnvironmentParameters::Mapping;
                    binding.env_map_ = bound ? cube_ : nullptr;
                    binding.env_map_mode_ = refract ? Mode::REFRACTION : Mode::REFLECTION;
                    binding.combine_ = static_cast<MeshEnvironmentParameters::Combine>(combine + 1);
                    binding.reflectivity_ = optics[0];
                    binding.refraction_ratio_ = optics[1];
                    if (oriented) {
                        const auto angles = Values<3>();
                        binding.env_map_rotation_ = {angles[0], angles[1], angles[2]};
                    }
                    /*
                     * Authored mip faces belong to the material. Preserve the
                     * shared scene cube for all other surfaces and the sky.
                     */
                    const auto side = optical ? Word(512) : 0;
                    if (side) {
                        const std::size_t pixels = 6 * side * side;
                        if (!bound || pixels > remaining_pixels_) {
                            throw std::runtime_error("Invalid material cube extent");
                        }
                        remaining_pixels_ -= pixels;
                        std::array<Image, 6> faces;
                        for (auto& face : faces) {
                            face.size_ = {int(side), int(side)};
                            face.pixels_.resize(4 * side * side);
                            Consume(std::span{face.pixels_});
                        }
                        binding.env_map_ = CubeTexture::FromFaces(faces, cube_space_);
                    }
                }
                if (spatial) {
                    material.clipping_.SetPlanes(ReadPlanes());
                    material.clipping_.clip_intersection_ = Word(1);
                    material.clipping_.clip_shadows_      = Word(1);
                }
                if (blending) {
                    material.force_single_pass_ = Word(1);
                    if (material.raster_[5] == 5) {
                        material.custom_blend_ = ReadBlend();
                    }
                }
            }
        }
        const auto images = Word(8192);
        std::vector<Map> maps(images + 1);
        for (unsigned i = 1; i <= images; ++i) {
            const auto channel = streams ? Word(3) : 0;
            maps[i] = ReadTexture(physical);
            if (channel) {
                maps[i] = Texture::WithCoordinates(maps[i], {.channel_ = channel});
            }
        }
        std::vector<MeshMaterial> materials;
        materials.reserve(count);
        for (const auto& record : records) {
            materials.push_back(MakeMaterial(record, maps));
            materials.back().clipping_ = record.clipping_;
        }
        const auto geometries = Word(250000);
        std::vector<std::shared_ptr<const Geometry>> objects;
        objects.reserve(geometries);
        for (unsigned i = 0; i < geometries; ++i) {
            objects.push_back(ReadGeometry(streams));
        }
        const auto nodes = Word(250000);
        std::vector<std::shared_ptr<Object3D>> draws;
        if (fields) draws.reserve(nodes);
        for (unsigned i = 0; i < nodes; ++i) {
            /*
             * The same material and geometry can occur on a receiver and
             * a caster. Keep shadow participation local to each placement.
             */
            const bool cast    = extended && Word(1);
            const bool receive = extended && Word(1);
            const auto& geometry = objects.at(Word());
            const auto index     = Word();
            auto object = ReadObject(scene, geometry, materials.at(index), records.at(index), cast, receive);
            if (fields) draws.push_back(object);
            if (probe && object && records.at(index).environment_.env_map_) {
                receivers.push_back(std::move(object));
            }
        }
        const auto atlases = fields ? Word(8) : 0;
        for (unsigned i = 0; i < atlases; ++i) {
            ReadAtlas(draws);
        }
        const auto volumes = fields ? Word(128) : 0;
        for (unsigned i = 0; i < volumes; ++i) {
            ReadVolume(scene);
        }
        if (cursor_ != bytes_.size() || (!nodes && !volumes && !scene.background_environment_)) {
            throw std::runtime_error("Invalid scene table length");
        }
#if defined(NXR_REPLAY_TRACING)
        /*
         * Trace the decoded scene before any raster probe or postprocessing pass.
         * Record packet-only content so that a missing primitive cannot pass as an empty match.
         */
        if (trace.samples_) {
            return trace.Render(scene, *camera, size, nodes, volumes, bool(views), bool(probe));
        }
#endif
        if (probe && !receivers.empty()) {
            /*
             * Hide the reflective surfaces during capture to prevent
             * feedback from the very texture being written.
             */
            for (const auto& object : receivers) {
                object->visible_ = false;
            }
            probe->Update(renderer, scene);
            for (const auto& object : receivers) {
                object->visible_ = true;
            }
        }
        if (views) {
            /*
             * Compose linear child colors before the single display transfer.
             */
            auto output = OutputTransform::DisplaySrgb(tone, exposure);
            output.linear_hdr_ = true;
            renderer.SetOutputTransform(output);
            return renderer.RenderToImage(*views, size);
        }
        const auto image = renderer.RenderToImage(scene, *camera, size);
        if (benchmark) {
            /*
             * Check the stationary projection after the warm path has run.
             * A faster cache must reproduce the uncached RGBA and coverage.
             * Both readbacks are deliberately outside the timing interval.
             */
            if (volumes) {
                for (unsigned repeat = 0; repeat < 2; ++repeat) {
                    const auto cached = renderer.RenderToImage(scene, *camera, size);
                    if (image.pixels_ != cached.pixels_) {
                        throw std::runtime_error("Stationary volume changed after projection reuse");
                    }
                }
            }
            const auto start = camera->position_.x_;
            const auto target = camera->Target();
            const SceneView view(scene, *camera);
            for (const bool moving : {false, true}) {
                std::cout << (moving ? "Moving camera" : "Fixed camera") << std::endl;
                BenchmarkOfficialFrames(*benchmark, view, [&](unsigned frame) {
                    const float offset = moving ? frame * 0.001f : 0;
                    camera->position_.x_ = start + offset;
                    camera->LookAt(target.x_ + offset, target.y_, target.z_);
                }, renderer.GetOutputTransform(), {}, true, size);
            }
            /*
             * Compare the same last camera position after profiling. Keep
             * all readbacks outside the measured interval.
             */
            camera->position_.x_ = start + 0.1f;
            camera->LookAt(target.x_ + 0.1f, target.y_, target.z_);
            movingFrame = renderer.RenderToImage(scene, *camera, size);
        }
        return image;
    }

private:
    /**
     * @brief Perform unaligned reads without aliasing floats or indexing beyond the stream.
     */
    template<class T, std::size_t Size>
    void Consume(std::span<T, Size> dest) {
        if (dest.size_bytes() > bytes_.size() - cursor_) {
            throw std::runtime_error("Truncated scene table");
        }
        if (!dest.empty()) {
            std::memcpy(dest.data(), bytes_.data() + cursor_, dest.size_bytes());
            cursor_ += dest.size_bytes();
        }
    }

    /**
     * @brief Check all element counts before allocating CPU or GPU storage.
     */
    std::uint32_t Word(std::uint32_t limit = UINT32_MAX) {
        std::uint32_t word{};
        Consume(std::span{&word, 1});
        if (word > limit) {
            throw std::runtime_error("Scene table exceeds its limit");
        }
        return word;
    }

    /**
     * @brief Reject non-finite vertex data and transforms before they reach a driver.
     */
    template<std::size_t Count>
    std::array<float, Count> Values() {
        std::array<float, Count> values;
        Consume(std::span{values});
        for (float value : values) {
            if (!std::isfinite(value)) {
                throw std::runtime_error("Non-finite scene input");
            }
        }
        return values;
    }

    /**
     * @brief Read a linear RGB color, keeping opacity separate as in the source material.
     */
    Color Tint() {
        const auto rgb = Values<3>();
        return {rgb[0], rgb[1], rgb[2], 1};
    }

    /**
     * @brief Read bounded world-space half-spaces in authoring order.
     * @return Equations ready for scene or material validation.
     */
    std::vector<ClippingPlane> ReadPlanes() {
        std::vector<ClippingPlane> planes(Word(kSceneClippingPlaneLimit));
        for (auto& plane : planes) {
            const auto p = Values<4>();
            plane = {{p[0], p[1], p[2]}, p[3]};
        }
        return planes;
    }

    /**
     * @brief Reconstruct view orientation from the original world matrix, including roll.
     */
    std::unique_ptr<Camera> ReadCamera() {
        const bool ortho = Word(1);
        const auto lens  = Values<9>();
        auto       pose  = Values<16>();
        std::unique_ptr<Camera> result;
        if (ortho) {
            /*
             * Orthographic overlay cameras may straddle their local origin.
             * Shift along +Z and translate both clipping planes equally so
             * the projected positions and normalized depths remain unchanged.
             */
            const float offset = std::max(0.f, -lens[0]);
            for (unsigned axis = 0; axis < 3; ++axis) {
                pose[12 + axis] += pose[8 + axis] * offset;
            }
            result = std::make_unique<OrthographicCamera>(
                lens[5], lens[6], lens[7], lens[8], lens[0] + offset, lens[1] + offset);
        } else {
            /*
             * Off-axis eyes carry the normalized horizontal shift in the
             * otherwise unused orthographic left field. Legacy packets use zero.
             */
            auto eye = std::make_unique<PerspectiveCamera>(lens[2], lens[0], lens[1], lens[3]);
            eye->SetFilmOffset(lens[5] * eye->FilmWidth(lens[3]));
            result = std::move(eye);
        }
        result->SetZoom(lens[4]);
        result->position_.Set(pose[12], pose[13], pose[14]);
        result->up_.Set(pose[4], pose[5], pose[6]);
        result->LookAt(pose[12] - pose[8], pose[13] - pose[9], pose[14] - pose[10]);
        return result;
    }

    /**
     * @brief Decode independent color and alpha factors in upstream constant order.
     * @return Validated fixed-function blend settings for one material.
     */
    MaterialCustomBlend ReadBlend() {
        using Factor = MaterialBlendFactor;
        constexpr std::array factors{
            Factor::ZERO, Factor::ONE, Factor::SOURCE_COLOR, Factor::ONE_MINUS_SOURCE_COLOR,
            Factor::SOURCE_ALPHA, Factor::ONE_MINUS_SOURCE_ALPHA, Factor::DESTINATION_ALPHA,
            Factor::ONE_MINUS_DESTINATION_ALPHA, Factor::DESTINATION_COLOR,
            Factor::ONE_MINUS_DESTINATION_COLOR, Factor::SOURCE_ALPHA_SATURATE,
            Factor::CONSTANT_COLOR, Factor::ONE_MINUS_CONSTANT_COLOR, Factor::CONSTANT_ALPHA,
            Factor::ONE_MINUS_CONSTANT_ALPHA};
        MaterialCustomBlend result;
        result.source_rgb_        = factors.at(Word(14));
        result.destination_rgb_   = factors.at(Word(14));
        result.rgb_equation_      = static_cast<MaterialBlendEquation>(Word(4));
        result.source_alpha_      = factors.at(Word(14));
        result.destination_alpha_ = factors.at(Word(14));
        result.alpha_equation_    = static_cast<MaterialBlendEquation>(Word(4));
        const auto color          = Values<4>();
        result.constant_          = {color[0], color[1], color[2], color[3]};
        return result;
    }

    /**
     * @brief Borrow one bounded compressed asset without duplicating the scene buffer.
     * @param length Encoded byte count declared by the packet.
     * @return Encoded data valid while the scene reader owns its bytes.
     */
    std::span<const std::uint8_t> Container(std::size_t length) {
        if (!length || length > bytes_.size() - cursor_) {
            throw std::runtime_error("Truncated texture container");
        }
        const auto result = std::span{bytes_}.subspan(cursor_, length);
        cursor_ += length;
        return result;
    }

    /**
     * @brief Recreate the observed lighting inputs. Room probes are captured by Nerion
     * on the current device. Retain their target until all consuming draws have completed.
     */
    std::shared_ptr<CubeRenderTarget> ReadEnvironment(
        Isolated& renderer, Scene& scene, bool physical, bool oriented) {
        const auto fog   = Word(2);
        const auto color = Tint();
        const auto range = Values<2>();
        if (fog == 1) {
            scene.fog_ = Fog{color, range[0], range[1]};
        } else if (fog == 2) {
            scene.fog_ = FogExp2{color, range[0]};
        }
        const auto source     = Word(physical ? 5 : 4);
        const bool illuminate = Word(1);
        const bool visible    = Word(1);
        const auto params     = Values<5>();
        /*
         * NXRA and older packets only stored yaw. Keep those bytes in
         * place and use a level horizon when the extra lanes are absent.
         */
        const auto tilt = oriented ? Values<4>() : std::array<float, 4>{};
        scene.SetEnvironmentRotation({tilt[0], params[1], tilt[1]});
        scene.SetBackgroundRotation({tilt[2], params[3], tilt[3]});
        scene.environment_intensity_       = params[0];
        scene.background_intensity_        = params[2];
        scene.background_blurriness_       = params[4];
        scene.environment_shadows_enabled_ = false;
        std::shared_ptr<CubeRenderTarget> target;
        std::shared_ptr<const Environment> environment;
        if (source == 5) {
            environment = Environment::FromPrefilteredKtx2(Container(Word(96 * 1024 * 1024)));
        } else if (source == 1) {
            Scene room;
            ConfigureOfficialRoom(room);
            target = std::make_shared<CubeRenderTarget>(256, true);
            CubeCamera probe{0.1f, 100, target};
            /*
             * GetEnvironment schedules the filtered cube storage for the
             * next update. Requesting it afterwards leaves this frame dark.
             */
            environment = target->GetEnvironment();
            probe.Update(renderer, room);
        } else if (source == 2) {
            const auto width  = Word(2048);
            const auto height = Word(1024);
            if (!height || width != height * 2) {
                throw std::runtime_error("Invalid panorama dimensions");
            }
            std::vector<float> rgb(width * height * 3);
            Consume(std::span{rgb});
            const auto resolution = visible && params[4] == 0 ? Environment::Resolution::MIPMAPPED_SKY
                                                               : Environment::Resolution::AUTO;
            environment = Environment::FromEquirectangular({int(width), int(height)}, rgb, resolution);
        }
        if (source == 4) {
            environment = BakeClearSky(Values<8>());
        }
        if (source == 3) {
            const auto side = Word(1024);
            const bool srgb = Word(1);
            if (!side) {
                throw std::runtime_error("Empty cube face");
            }
            std::array<Image, 6> faces;
            for (auto& face : faces) {
                face.size_ = {int(side), int(side)};
                face.pixels_.resize(4 * side * side);
                Consume(std::span{face.pixels_});
            }
            cube_space_ = srgb ? TextureColorSpace::SRGB : TextureColorSpace::LINEAR;
            cube_ = CubeTexture::FromFaces(faces, cube_space_);
            if (illuminate || visible) {
                environment = ProjectCube(faces, srgb);
            }
        }
        if (illuminate) {
            scene.environment_ = environment;
        }
        if (visible && environment) {
            scene.background_environment_ = environment;
            scene.background_.reset();
        }
        return target;
    }

    /**
     * @brief Resample CPU faces into the environment loader's linear panorama.
     * @details Uploaded Three.js cubes reverse X. The six face axes use
     * increasing columns and top-down rows just like the packed native cube.
     */
    static std::shared_ptr<const Environment> ProjectCube(const std::array<Image, 6>& faces, bool srgb) {
        const int side = faces.front().size_.width_;
        const int w    = std::min(2048, side * 4);
        const int h    = w / 2;
        std::array<float, 256> linear{};
        for (unsigned i = 0; i < linear.size(); ++i) {
            const float v = i / 255.f;
            linear[i] = !srgb ? v : v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
        }
        constexpr float pi = std::numbers::pi_v<float>;
        std::vector<float> rgb(w * h * 3);
        for (int row = 0; row < h; ++row) {
            const float latitude = (row + 0.5f) * pi / h;
            const float y = std::cos(latitude);
            const float radius = std::sin(latitude);
            for (int col = 0; col < w; ++col) {
                const float longitude = ((col + 0.5f) / w - 0.5f) * 2 * pi;
                const float x = -radius * std::cos(longitude);
                const float z = radius * std::sin(longitude);
                const float major = std::max({std::abs(x), std::abs(y), std::abs(z)});
                const auto pixel = [&](float v) {
                    return std::clamp(int((v / major + 1) * side * 0.5f), 0, side - 1);
                };
                unsigned face;
                int u, v;
                if (major == std::abs(x)) {
                    face = x > 0 ? 0 : 1;
                    u = pixel(x > 0 ? -z : z);
                    v = pixel(-y);
                } else if (major == std::abs(y)) {
                    face = y > 0 ? 2 : 3;
                    u = pixel(x);
                    v = pixel(y > 0 ? z : -z);
                } else {
                    face = z > 0 ? 4 : 5;
                    u = pixel(z > 0 ? x : -x);
                    v = pixel(-y);
                }
                for (int c = 0; c < 3; ++c) {
                    rgb[3 * (row * w + col) + c] = linear[faces[face].pixels_[4 * (v * side + u) + c]];
                }
            }
        }
        return Environment::FromEquirectangular({w, h}, rgb, Environment::Resolution::MIPMAPPED_SKY);
    }

    /**
     * @brief Own the shared source until all material bindings have been created.
     */
    std::shared_ptr<const CubeTexture> cube_;

    /**
     * @brief Transfer function shared by a cube and its authored levels.
     */
    TextureColorSpace cube_space_{TextureColorSpace::SRGB};

    /**
     * @brief Preserve world light positions and targets after flattening parent transforms.
     */
    void ReadLight(Scene& scene, bool extended, bool spatial) {
        const auto type   = Word(spatial ? 8 : extended ? 7 : 5);
        const auto color  = Tint();
        const auto ground = Tint();
        const auto p      = Values<11>();
        const bool casts = extended && Word(1);
        const auto size  = extended ? Word(16384) : 0;
        const auto spec  = extended ? Values<7>() : std::array<float, 7>{};
        /*
         * Nerion uses one shared shadow resolution per scene. Preserve the
         * largest caster resolution while bounding allocation on untrusted input.
         */
        const auto shadow = [&](auto& light) {
            if (!casts) {
                return;
            }
            scene.shadows_enabled_ = true;
            scene.shadow_map_size_ = std::max(scene.shadow_map_size_, std::clamp(size, 16u, 2048u));
            light.cast_shadow_        = true;
            light.shadow_.near_plane_ = spec[0];
            light.shadow_.far_plane_  = spec[1];
            light.shadow_.bias_        = spec[2];
            light.shadow_.normal_bias_ = spec[3];
            light.shadow_.radius_      = spec[4];
            light.shadow_.intensity_   = spec[5];
        };
        const Vec3 target{p[4], p[5], p[6]};
        std::shared_ptr<Object3D> light;
        switch (type) {
        case 1: light = scene.CreateChild<AmbientLight>(color, p[0]); break;
        case 2: {
            auto sun = scene.CreateChild<DirectionalLight>(color, p[0]);
            sun->target_ = target;
            shadow(*sun);
            if (casts) {
                sun->shadow_extent_ = spec[6];
            }
            light = sun;
            break;
        }
        case 3: {
            auto point = scene.CreateChild<PointLight>(color, p[0], p[7], p[8]);
            shadow(*point);
            light = point;
            break;
        }
        case 4: light = scene.CreateChild<HemisphereLight>(color, ground, p[0]); break;
        case 5: {
            auto spot = scene.CreateChild<SpotLight>(color, p[0], p[7], p[9], p[10], p[8]);
            spot->target_ = target;
            shadow(*spot);
            light = spot;
            break;
        }
        case 6: {
            const auto area = Values<2>();
            auto rect = scene.CreateChild<RectAreaLight>(color, p[0], area[0], area[1]);
            rect->matrix_ = ReadTransform();
            return;
        }
        case 7: {
            SphericalHarmonics3 sh;
            for (auto& band : sh.coefficients_) {
                const auto value = Values<3>();
                band = {value[0], value[1], value[2]};
            }
            light = scene.CreateChild<LightProbe>(sh, p[0]);
            break;
        }
        case 8: {
            auto sun = scene.CreateChild<SunLight>(color, p[0]);
            shadow(*sun);
            light = sun;
            break;
        }
        default: throw std::runtime_error("Unsupported light");
        }
        light->position_.Set(p[1], p[2], p[3]);
    }

    /**
     * @brief Convert the source sampler and align image rows with the recorded UVs.
     */
    Map ReadTexture(bool physical) {
        const auto width  = Word(8192);
        const auto height = Word(8192);
        if (!width || !height || width * height > 16777216) {
            throw std::runtime_error("Invalid texture size");
        }
        const auto space = Word(1) ? TextureColorSpace::SRGB : TextureColorSpace::LINEAR;
        const bool flip  = Word(1);
        using Wrap = TextureSampling::Wrap;
        const auto wrap = [](unsigned mode) {
            return mode == 1000 ? Wrap::REPEAT : mode == 1002 ? Wrap::MIRRORED_REPEAT : Wrap::CLAMP;
        };
        TextureSampling sampling;
        sampling.wrap_u_ = wrap(Word());
        sampling.wrap_v_ = wrap(Word());
        using Filter = TextureSampling::Filter;
        using Mipmap = TextureSampling::Mipmap;
        sampling.magnification_ = Word() == 1003 ? Filter::NEAREST : Filter::LINEAR;
        const auto filter = Word();
        sampling.minification_ = filter <= 1005 ? Filter::NEAREST : Filter::LINEAR;
        sampling.mipmap_ = filter == 1004 || filter == 1007 ? Mipmap::NEAREST :
                           filter == 1005 || filter == 1008 ? Mipmap::LINEAR : Mipmap::NONE;
        const auto encoded = physical ? Word() : 0;
        /*
         * A reserved length denotes raw linear binary16 data. EXR matcaps
         * are sampled directly in the disk projection, without mesh UVs.
         */
        // The writer budgets transfer bytes separately from decoded containers.
        // A raw fallback can follow the last allowed WebP without expanding it.
        const std::size_t transfer = encoded == UINT32_MAX ? width * height * 8u
                                     : encoded ? encoded : width * height * 4u;
        if (transfer > remaining_texture_bytes_) {
            throw std::runtime_error("Material transfer budget exceeded");
        }
        remaining_texture_bytes_ -= transfer;
        if (encoded == UINT32_MAX) {
            if (space != TextureColorSpace::LINEAR || width * height > 8388608 ||
                width * height > (bytes_.size() - cursor_) / 8) {
                throw std::runtime_error("Invalid linear half-float image");
            }
            std::vector<std::uint16_t> pixels(width * height * 4);
            for (unsigned y = 0; y < height; ++y) {
                const auto row = flip ? height - 1 - y : y;
                Consume(std::span{pixels}.subspan(row * width * 4, width * 4));
            }
            /*
             * A resolved texture layer has just one level. Preserve nearest
             * sampling for discrete data instead of interpolating voxels.
             */
            sampling.mipmap_ = Mipmap::NONE;
            return Texture::FromRgba16f({int(width), int(height)}, std::move(pixels), sampling);
        }
        if (encoded) {
            /*
             * Budget decoded pixels separately from transfer bytes. Tiny
             * containers can expand to large mip chains on each backend.
             */
            if (encoded > 96 * 1024 * 1024 || width * height > remaining_pixels_) {
                throw std::runtime_error("Material pixel budget exceeded");
            }
            remaining_pixels_ -= width * height;
            const auto texture = Texture::FromEncoded(Container(encoded), space, sampling);
            const auto size    = texture->GetImage().size_;
            if (flip || int(width) != size.width_ || int(height) != size.height_) {
                throw std::runtime_error("Inconsistent encoded texture dimensions or orientation");
            }
            return texture;
        }
        if (width * height > (bytes_.size() - cursor_) / 4) {
            throw std::runtime_error("Invalid raw RGBA8 texture length");
        }
        Image image;
        image.size_ = {int(width), int(height)};
        image.pixels_.resize(width * height * 4);
        for (unsigned y = 0; y < height; ++y) {
            const auto row = flip ? height - 1 - y : y;
            Consume(std::span{image.pixels_}.subspan(row * width * 4, width * 4));
        }
        return std::make_shared<Texture>(std::move(image), space, sampling);
    }

    /**
     * @brief Share immutable maps while retaining independent per-material surface parameters.
     */
    static MeshMaterial MakeMaterial(const MaterialRecord& data, const std::vector<Map>& maps) {
        const auto& v = data.values_;
        const auto& m = data.maps_;
        const auto& state = data.flags_;
        if (state[1] > 2) {
            throw std::runtime_error("Invalid material side");
        }
        MeshBasicMaterial base;
        base.color_ = {v[0], v[1], v[2], 1};
        base.map_ = maps.at(m[0]);
        base.opacity_ = v[9];
        base.side_ = static_cast<MaterialSide>(state[1]);
        base.transparent_ = state[2];
        base.depth_test_ = state[3];
        base.depth_write_override_ = bool(state[4]);
        base.wireframe_ = state[5];
        const auto& extra  = data.extra_;
        const auto& raster = data.raster_;
        const auto& params = data.surface_;
        constexpr std::array modes{MaterialBlendMode::NONE, MaterialBlendMode::NORMAL,
            MaterialBlendMode::ADDITIVE, MaterialBlendMode::SUBTRACTIVE, MaterialBlendMode::MULTIPLY,
            MaterialBlendMode::CUSTOM};
        base.force_single_pass_     = data.force_single_pass_;
        base.custom_blend_          = data.custom_blend_;
        base.alpha_hash_            = raster[1];
        base.alpha_to_coverage_     = raster[2];
        base.polygon_offset_        = raster[3];
        base.polygon_offset_factor_ = params[8];
        base.polygon_offset_units_  = params[9];
        base.blending_              = modes.at(raster[5]);
        base.fog_                   = raster[6];
        base.color_write_           = raster[7];
        base.unlit_.alpha_map_      = maps.at(extra[2]);
        base.unlit_.ao_map_         = maps.at(extra[1]);
        base.unlit_.ao_map_intensity_ = params[0];
        base.unlit_.light_map_      = maps.at(extra[6]);
        base.unlit_.light_map_intensity_ = params[4];
        base.unlit_.environment_ = data.environment_;
        base.unlit_.double_sided_ = state[1] == 2;
        if (v[10] > 0) {
            base.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
            base.unlit_.alpha_cutoff_ = v[10];
        } else if (!base.transparent_) {
            base.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::OPAQUE_ALPHA;
        }
        /*
         * Normal and matcap shading use the same local surface data as
         * lit meshes, but do not expose emission or direct-light controls.
         */
        const auto shape = [&](auto& surface) {
            static_cast<MeshBasicMaterial&>(surface) = base;
            surface.normal_map_ = maps.at(m[1]);
            surface.normal_scale_ = {v[15], v[16]};
            surface.normal_map_space_   = raster[4] ? NormalMapSpace::OBJECT : NormalMapSpace::TANGENT;
            surface.bump_map_           = maps.at(extra[3]);
            surface.bump_scale_         = params[1];
            surface.displacement_map_   = maps.at(extra[4]);
            surface.displacement_scale_ = params[2];
            surface.displacement_bias_  = params[3];
            if constexpr (requires { surface.flat_shaded_; }) {
                surface.flat_shaded_ = raster[0];
            }
        };
        const auto lit = [&](auto& surface) {
            shape(surface);
            surface.alpha_map_        = maps.at(extra[2]);
            surface.ao_map_           = maps.at(extra[1]);
            surface.ao_map_intensity_ = params[0];
            if constexpr (requires { surface.specular_map_; }) {
                static_cast<MeshEnvironmentParameters&>(surface) = data.environment_;
                surface.specular_map_ = maps.at(extra[5]);
            }
            if constexpr (requires { surface.light_map_; }) {
                surface.light_map_           = maps.at(extra[6]);
                surface.light_map_intensity_ = params[4];
            }
            surface.emissive_map_ = maps.at(extra[0]);
            surface.emissive_ = {v[3], v[4], v[5], 1};
            surface.emissive_intensity_ = v[14];
            surface.double_sided_ = state[1] == 2;
            surface.alpha_test_ = v[10];
        };
        switch (state[0]) {
        case 0:
        case 9:
        case 5: return base;
        case 1: {
            MeshLambertMaterial surface;
            lit(surface);
            return surface;
        }
        case 2: {
            MeshPhongMaterial surface;
            lit(surface);
            surface.specular_ = {v[6], v[7], v[8], 1};
            surface.shininess_ = v[11];
            return surface;
        }
        case 3: {
            MeshStandardMaterial surface;
            lit(surface);
            surface.transmission_map_    = maps.at(extra[9]);
            surface.thickness_map_       = maps.at(extra[10]);
            surface.clearcoat_           = params[5];
            surface.clearcoat_roughness_ = params[6];
            surface.dispersion_          = params[7];
            surface.specular_intensity_  = params[10];
            surface.specular_color_      = {params[11], params[12], params[13], 1};
            /*
             * The native material stores weighted sheen color. Keep the
             * authored thickness range in nanometers and the infinite
             * attenuation default when the wire value is zero.
             */
            const auto& p = data.layers_;
            const auto& t = data.layer_maps_;
            surface.clearcoat_normal_scale_     = {p[0], p[1]};
            surface.anisotropy_                 = p[2];
            surface.anisotropy_rotation_        = p[3];
            surface.iridescence_                = p[4];
            surface.iridescence_ior_            = p[5];
            surface.iridescence_thickness_min_  = p[6];
            surface.iridescence_thickness_max_  = p[7];
            surface.sheen_color_                = {p[8] * p[12], p[8] * p[13], p[8] * p[14], 1};
            surface.sheen_roughness_            = p[9];
            surface.diffuse_roughness_          = p[10];
            surface.attenuation_color_          = {p[15], p[16], p[17], 1};
            if (p[11] > 0) {
                surface.attenuation_distance_ = p[11];
            }
            surface.clearcoat_map_              = maps.at(t[0]);
            surface.clearcoat_normal_map_       = maps.at(t[1]);
            surface.clearcoat_roughness_map_    = maps.at(t[2]);
            surface.anisotropy_map_             = maps.at(t[3]);
            surface.iridescence_map_            = maps.at(t[4]);
            surface.iridescence_thickness_map_  = maps.at(t[5]);
            surface.sheen_color_map_            = maps.at(t[6]);
            surface.sheen_roughness_map_        = maps.at(t[7]);
            surface.diffuse_roughness_map_      = maps.at(t[8]);
            surface.specular_color_map_         = maps.at(t[9]);
            surface.specular_intensity_map_     = maps.at(t[10]);
            surface.metalness_ = v[12];
            surface.roughness_ = v[13];
            surface.transmission_ = v[17];
            surface.ior_ = v[18];
            surface.thickness_ = v[19];
            surface.metallic_roughness_map_ = maps.at(m[2] ? m[2] : m[3]);
            return surface;
        }
        case 4: {
            MeshNormalMaterial surface;
            shape(surface);
            return surface;
        }
        case 6: {
            MeshMatcapMaterial surface;
            shape(surface);
            surface.matcap_     = maps.at(extra[7]);
            surface.alpha_map_  = maps.at(extra[2]);
            surface.alpha_test_ = v[10];
            return surface;
        }
        case 7: {
            MeshToonMaterial surface;
            lit(surface);
            surface.gradient_map_ = maps.at(extra[8]);
            return surface;
        }
        case 8: {
            ShadowMaterial surface;
            static_cast<MeshBasicMaterial&>(surface) = base;
            return surface;
        }
        default: throw std::runtime_error("Unsupported material");
        }
    }

    /**
     * @brief Restore the indexed draw range. Point clouds use the native packed point stream.
     */
    std::shared_ptr<const Geometry> ReadGeometry(bool streams) {
        constexpr std::array types{PrimitiveTopology::TRIANGLES, PrimitiveTopology::POINTS,
            PrimitiveTopology::LINE_SEGMENTS, PrimitiveTopology::LINE_STRIP, PrimitiveTopology::LINE_LOOP};
        const auto type   = types.at(Word(4));
        const auto size   = Word(3200000);
        const auto count  = Word(12000000);
        const bool tinted = Word(1);
        if (!size || !count || std::size_t(size) * (tinted ? 48 : 32) + count * 4 > bytes_.size() - cursor_) {
            throw std::runtime_error("Invalid geometry size");
        }
        std::vector<Vertex> vertices(size);
        std::vector<Color> colors(tinted ? size : 0);
        for (unsigned i = 0; i < size; ++i) {
            const auto v = Values<8>();
            vertices[i].position_ = {v[0], v[1], v[2]};
            vertices[i].uv_       = {v[3], v[4]};
            vertices[i].normal_   = {v[5], v[6], v[7]};
            if (tinted) {
                const auto c = Values<4>();
                colors[i] = {c[0], c[1], c[2], c[3]};
            }
        }
        std::vector<std::uint32_t> indices(count);
        Consume(std::span{indices});
        if (*std::ranges::max_element(indices) >= size) {
            throw std::runtime_error("Index outside vertex stream");
        }
        /*
         * Reject truncated streams before allocating the optional channels.
         * Only meshes using multiple coordinate sets pay for secondary UVs.
         */
        const auto channels = streams ? Word(3) : 0;
        if (std::size_t(size) * channels > (bytes_.size() - cursor_) / 8) {
            throw std::runtime_error("Truncated secondary coordinates");
        }
        std::vector<Geometry::SecondaryUv> secondary(channels ? size : 0);
        for (unsigned channel = 0; channel < channels; ++channel) {
            for (auto& vertex : secondary) {
                const auto uv = Values<2>();
                vertex[channel] = {uv[0], uv[1]};
            }
        }
        std::vector<MorphTarget> targets(streams ? Word(256) : 0);
        for (auto& target : targets) {
            target.relative_ = Word(1);
            const bool normals = Word(1);
            const auto read = [&](std::vector<Vec3>& attribute) {
                if (size > (bytes_.size() - cursor_) / 12) {
                    throw std::runtime_error("Truncated morph attribute");
                }
                attribute.resize(size);
                for (auto& value : attribute) {
                    const auto xyz = Values<3>();
                    value = {xyz[0], xyz[1], xyz[2]};
                }
            };
            read(target.positions_);
            if (normals) {
                read(target.normals_);
            }
        }
        if (type == PrimitiveTopology::POINTS) {
            std::vector<PointVertex> points;
            points.reserve(count);
            for (const auto i : indices) {
                points.push_back({vertices[i].position_, tinted ? colors[i] : Color{1, 1, 1, 1}});
            }
            return std::make_shared<Geometry>(std::move(points));
        }
        return std::make_shared<Geometry>(type, std::move(vertices), std::move(indices),
            std::vector<SkinVertex>{}, std::move(targets), std::move(secondary),
            std::move(colors));
    }

    /**
     * @brief Convert uniform homogeneous scaling into an equivalent affine transform.
     * @details Only a positive constant W can be removed without changing clip tests.
     * Projective or degenerate matrices remain subject to the renderer's validation.
     */
    Matrix ReadTransform() {
        auto matrix = Values<16>();
        const float w = matrix[15];
        if (w > 0 && w != 1 && matrix[3] == 0 && matrix[7] == 0 && matrix[11] == 0) {
            for (auto& value : matrix) {
                value /= w;
            }
        }
        return matrix;
    }

    /**
     * @brief Reconstruct irradiance from directional samples and unwrapped mesh inputs.
     */
    void ReadAtlas(const std::vector<std::shared_ptr<Object3D>>& draws) {
        ProgressiveLightMap atlas(Word(2048));
        const auto count = Word(draws.size());
        std::vector<std::shared_ptr<Mesh>> receivers;
        for (unsigned i = 0; i < count; ++i) {
            auto mesh = std::dynamic_pointer_cast<Mesh>(draws.at(Word()));
            if (!mesh || !mesh->matrix_ || !mesh->GetMaterial().Phong()) {
                throw std::runtime_error("Expected a static Phong light map receiver");
            }
            atlas.Add(*mesh->GetGeometry(), glm::make_mat4(mesh->matrix_->data()),
                      mesh->cast_shadow_, mesh->receive_shadow_);
            receivers.push_back(mesh);
        }
        const auto frames = Word(64);
        for (unsigned i = 0; i < frames; ++i) {
            const auto weight = Values<1>()[0];
            std::vector<DirectionalSample> lights(Word(64));
            for (auto& light : lights) {
                light.resolution_ = Word(4096);
                light.direction_ = glm::make_vec3(Values<3>().data());
                light.energy_ = glm::make_vec3(Values<3>().data());
                light.projection_ = glm::make_mat4(Values<16>().data());
            }
            atlas.Accumulate(lights, weight);
        }
        const auto map = atlas.Snapshot();
        for (const auto& mesh : receivers) {
            mesh->GetMaterial().Phong()->light_map_ = map;
        }
    }

    /**
     * @brief Decode one scalar grid and its placements within the shared image budget.
     */
    void ReadVolume(Scene& scene) {
        const glm::ivec3 size{int(Word(16384)), int(Word(16384)), int(Word(16384))};
        const auto count = std::uint64_t(size.x) * size.y * size.z;
        const auto mode  = static_cast<Volume::Mode>(Word(3));
        const auto steps = Word(4096);
        const bool linear = Word(1);
        const bool refine = Word(1);
        const bool fp32   = Word(1);
        const auto range  = Values<3>();
        if (!count || count > remaining_pixels_ || count > (bytes_.size()-cursor_) / (fp32 ? 4 : 1)) {
            throw std::runtime_error("Invalid scalar grid");
        }
        remaining_pixels_ -= count;
        std::vector<float> samples(count);
        if (fp32) {
            Consume(std::span{samples});
        } else {
            std::vector<std::uint8_t> bytes(count);
            Consume(std::span{bytes});
            std::transform(bytes.begin(), bytes.end(), samples.begin(), [](auto x) { return x / 255.f; });
        }
        auto node = scene.CreateChild<Volume>(size, std::span<const float>(samples));
        node->SetSampling(mode, range[0], steps, linear, refine);
        if (mode == Volume::Mode::ISOSURFACE || mode == Volume::Mode::MAXIMUM) {
            node->SetBounds(glm::vec3(-0.5f), glm::vec3(size)-0.5f, -0.5f/glm::vec3(size));
        }
        std::vector<Color> colors(Word(65536));
        for (auto& color : colors) {
            std::array<std::uint8_t, 4> pixel;
            Consume(std::span{pixel});
            color = Color{pixel[0]/255.f, pixel[1]/255.f, pixel[2]/255.f};
        }
        node->SetColorMap(colors, range[1], range[2], true);
        const auto placements = Word(1048576 - placements_);
        placements_ += placements;
        const bool instanced  = Word(1);
        node->matrix_ = ReadTransform();
        if (!placements || (!instanced && placements != 1)) {
            throw std::runtime_error("Invalid volume placement count");
        }
        if (instanced) {
            if (placements > (bytes_.size() - cursor_) / sizeof(glm::mat4)) {
                throw std::runtime_error("Incomplete volume transforms");
            }
            std::vector<glm::mat4> transforms(placements);
            Consume(std::span{transforms});
            node->SetInstances(transforms);
        }
    }

    /**
     * @brief Dispatch by topology without expanding repeated triangle geometry.
     */
    std::shared_ptr<Object3D> ReadObject(Scene& scene, const std::shared_ptr<const Geometry>& geometry,
                                         const MeshMaterial& material, const MaterialRecord& record,
                                         bool cast, bool receive) {
        /*
         * The capture protocol bounds all placement matrices to 64 MiB.
         * Reject truncated input before allocating an instance tree.
         */
        const auto count = Word(1048576 - placements_);
        placements_ += count;
        const bool color = Word(1);
        const auto world = ReadTransform();
        if (!count) {
            return {};
        }
        std::shared_ptr<Object3D> object;
        if (count > 1) {
            if (count > (bytes_.size() - cursor_) / sizeof(Matrix)) {
                throw std::runtime_error("Incomplete instance matrices");
            }
            auto mesh = scene.CreateChild<InstancedMesh>(geometry, material, count);
            std::vector<Matrix> matrices(count);
            for (auto& matrix : matrices) {
                matrix = ReadTransform();
            }
            mesh->SetMatrices(matrices);
            if (color) {
                for (unsigned i = 0; i < count; ++i) {
                    const auto rgb = Values<3>();
                    mesh->SetColorAt(i, {rgb[0], rgb[1], rgb[2]});
                }
            }
            /*
             * Read a single row at a time. Material and transform batches
             * retain their shared geometry and per-instance deformation.
             */
            if (!geometry->MorphTargets().empty()) {
                std::vector<float> weights(geometry->MorphTargets().size());
                for (unsigned i = 0; i < count; ++i) {
                    Consume(std::span{weights});
                    mesh->SetMorphAt(i, weights);
                }
            }
            object = mesh;
        } else {
            MeshMaterial local = material;
            if (color) {
                const auto tint = Tint();
                local.color_.r_ *= tint.r_;
                local.color_.g_ *= tint.g_;
                local.color_.b_ *= tint.b_;
            }
            if (record.flags_[0] == 9) {
                ReflectorOptions options;
                options.color_ = local.color_;
                object = scene.CreateChild<Reflector>(geometry, options);
            } else if (record.flags_[0] == 5) {
                SpriteMaterial sprite;
                static_cast<MeshBasicMaterial&>(sprite) = local;
                sprite.size_attenuation_ = record.flags_[6];
                sprite.rotation_ = record.values_[20];
                sprite.depth_write_ = record.flags_[4];
                sprite.alpha_test_ = record.values_[10];
                object = scene.CreateChild<Sprite>(sprite);
            } else if (geometry->Topology() == PrimitiveTopology::POINTS) {
                PointsMaterial points;
                points.color_ = local.color_;
                points.map_ = local.map_;
                points.opacity_ = local.opacity_;
                points.transparent_ = local.transparent_;
                points.blending_    = local.blending_;
                points.alpha_test_  = record.values_[10];
                points.alpha_map_   = local.unlit_.alpha_map_;
                points.depth_write_ = record.flags_[4];
                points.depth_test_  = record.flags_[3];
                points.size_ = record.values_[20];
                points.size_attenuation_ = record.flags_[6];
                points.vertex_colors_ = true;
                object = scene.CreateChild<Points>(geometry, points);
            } else if (geometry->Topology() != PrimitiveTopology::TRIANGLES) {
                object = scene.CreateChild<Line>(geometry, local);
            } else {
                object = scene.CreateChild<Mesh>(geometry, std::move(local));
            }
        }
        object->cast_shadow_    = cast;
        object->receive_shadow_ = receive;
        object->matrix_         = world;
        return object;
    }

    /**
     * @brief Read-only scene bytes owned only for this frame.
     */
    std::vector<std::uint8_t> bytes_;

    /**
     * @brief Next unread byte in the unaligned transfer buffer.
     */
    std::size_t cursor_{};

    /**
     * @brief Decoded base texels available for compressed material maps in this packet.
     */
    std::size_t remaining_pixels_{96 * 1024 * 1024};
    std::size_t remaining_texture_bytes_{96 * 1024 * 1024};

    /**
     * @brief Bound allocations across the full scene, including instances split over groups.
     */
    std::uint32_t placements_{};
};

/**
 * @brief Write lossless RGB directly, leaving reference comparison to the independent runner.
 */
void WriteFrame(const Image& image, const std::filesystem::path& path) {
    std::ofstream stream(path, std::ios::binary);
    stream << "P6\n" << image.size_.width_ << ' ' << image.size_.height_ << "\n255\n";
    std::vector<char> bytes;
    bytes.reserve(image.pixels_.size() / 4 * 3);
    for (std::size_t i = 0; i < image.pixels_.size(); i += 4) {
        bytes.insert(bytes.end(), image.pixels_.begin() + i, image.pixels_.begin() + i + 3);
    }
    if (!stream.write(bytes.data(), bytes.size()).flush()) {
        throw std::runtime_error("Cannot write frame");
    }
}

/**
 * @brief Reuse one backend across independent scenes and retain individual error evidence.
 */
int Replay(int argc, char** argv) {
    IsolatedOptions options;
    bool benchmark = false;
    TraceReplay trace;
    std::filesystem::path directory, output, list;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument{argv[i]};
        if (argument == "--benchmark") {
            benchmark = true;
#if defined(NXR_REPLAY_TRACING)
        } else if (argument.starts_with("--trace-runs=")) {
            const auto value = argument.substr(13);
            const auto end   = value.data() + value.size();
            const auto count = std::from_chars(value.data(), end, trace.runs_);
            if (count.ec != std::errc{} || count.ptr != end || !trace.runs_ || trace.runs_ > 100) {
                throw std::invalid_argument("Expected 1 to 100 timed runs");
            }
        } else if (argument.starts_with("--trace-spp=")) {
            const auto value = argument.substr(12);
            const auto end   = value.data() + value.size();
            const auto count = std::from_chars(value.data(), end, trace.samples_);
            if (count.ec != std::errc{} || count.ptr != end || !trace.samples_ || trace.samples_ > 4096) {
                throw std::invalid_argument("Expected 1 to 4096 samples");
            }
        } else if (argument == "--trace-lighting") {
            trace.lighting_ = true;
        } else if (argument == "--trace-oidn") {
            trace.denoise_ = true;
        } else if (argument == "--trace-no-export") {
            trace.skip_export_ = true;
        } else if (argument == "--trace-direct") {
            trace.direct_only_ = true;
        } else if (argument == "--trace-cpu" || argument == "--trace-backend=cpu") {
            trace.backend_ = TraceBackend::CPU;
        } else if (argument == "--trace-backend=metal-native") {
            trace.backend_ = TraceBackend::METAL_RAY_TRACING;
        } else if (argument == "--trace-backend=metal-compute") {
            trace.backend_ = TraceBackend::METAL_COMPUTE;
        } else if (argument == "--trace-backend=vulkan-native") {
            trace.backend_ = TraceBackend::VULKAN_RAY_TRACING;
        } else if (argument == "--trace-backend=vulkan-compute") {
            trace.backend_ = TraceBackend::VULKAN_COMPUTE;
        } else if (argument == "--trace-backend=directx-compute") {
            trace.backend_ = TraceBackend::DIRECTX_COMPUTE;
        } else if (argument == "--trace-backend=d3d12-compute") {
            trace.backend_ = TraceBackend::D3D12_COMPUTE;
        } else if (argument == "--trace-backend=cuda") {
            trace.backend_ = TraceBackend::CUDA;
#endif
        } else if (argument == "--backend=metal") {
            options.backend_ = Backend::METAL;
        } else if (argument == "--backend=gles") {
            options.backend_ = Backend::GLES;
        } else if (argument == "--backend=vulkan") {
            options.backend_ = Backend::VULKAN;
        } else if (argument == "--backend=d3d12") {
            options.backend_ = Backend::D3D12;
        } else if (argument.starts_with("--angle-dir=")) {
            options.angle_library_directory_ = argument.substr(12);
        } else if (argument.starts_with("--input=")) {
            directory = argument.substr(8);
        } else if (argument.starts_with("--output=")) {
            output = argument.substr(9);
        } else if (argument.starts_with("--list=")) {
            list = argument.substr(7);
        } else {
            throw std::invalid_argument("Unknown replay option");
        }
    }
#if defined(NXR_REPLAY_TRACING)
    const bool tracing = trace.backend_ != TraceBackend::AUTO || trace.direct_only_ ||
                         trace.runs_ || trace.denoise_ || trace.lighting_ || trace.skip_export_;
    if ((tracing && !trace.samples_) || (trace.samples_ && benchmark)) {
        throw std::invalid_argument("Trace replay requires --trace-spp without --benchmark");
    }
#endif
    std::ifstream input(list);
    if (!input || directory.empty() || output.empty()) {
        throw std::invalid_argument("Missing replay paths");
    }
    std::filesystem::create_directories(output);
    /*
     * The GLB suite has no raster prepass. It must also run on a CPU-only node.
     */
    auto renderer = trace.lighting_ ? nullptr : std::make_unique<Isolated>(options);
    std::string id;
    bool passed = true;
    while (std::getline(input, id)) {
        if (id.empty() || id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")
                              != std::string::npos) {
            throw std::invalid_argument("Invalid scene id");
        }
        std::cout << "START " << id << std::endl;
        try {
#if defined(NXR_REPLAY_TRACING)
            if (trace.lighting_) {
                Scene scene;
                const auto camera = LoadMaterialLightRoom(scene, directory / (id + ".glb"), true);
                const auto sky    = directory / (id + ".hdr");
                if (std::filesystem::is_regular_file(sky)) {
                    scene.environment_            = Environment::LoadHdr(sky);
                    scene.background_environment_ = scene.environment_;
                }
                trace.path_ = output / id;
                const auto frame = trace.Render(scene, *camera, {640, 400}, 0, 0, false, false);
                WriteFrame(frame, output / (id + ".ppm"));
                std::cout << "OK " << id << std::endl;
                continue;
            }
#endif
            Image moving;
            SceneReader reader(directory / (id + ".nxr"));
            if (trace.samples_) {
                trace.path_ = output / id;
            }
            const auto frame = reader.Render(*renderer, benchmark ? &options : nullptr, moving, trace);
            if (benchmark && !moving.pixels_.empty()) {
                std::filesystem::create_directories(output / "moving");
                WriteFrame(moving, output / "moving" / (id + ".ppm"));
            }
            WriteFrame(frame, output / (id + ".ppm"));
            std::cout << "OK " << id << std::endl;
        } catch (const std::exception& error) {
            std::cout << "FAIL " << id << ' ' << error.what() << std::endl;
            passed = false;
            // A removed device poisons every subsequent submission. The batch runner
            // resumes unfinished scenes in a fresh process after this failed frame.
            const std::string_view message{error.what()};
            if (message.find("0x887a000") != std::string_view::npos ||
                message.find("VkResult -4)") != std::string_view::npos ||
                message.find("GL error 1287)") != std::string_view::npos) {
                return 1;
            }
        }
    }
    return passed ? 0 : 1;
}

}  // namespace
}  // namespace XOS::Nerion::test

/**
 * @brief Return a nonzero exit status for initialization failures or any lost scene.
 */
int main(int argc, char** argv) try {
    return XOS::Nerion::test::Replay(argc, argv);
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 2;
}
