/**
 * @file three-scene-replay.cc
 * @brief Replay a batch of observed r187 scene inputs through one selected Nerion device.
 * @details Use --backend=metal --input=SCENES --output=IMAGES --list=IDS with one id per line.
 * No browser frame or renderer output is consumed by this executable.
 */

#include "official-room.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/renderable/instanced-mesh.h"
#include "../../components/nerion/renderable/line.h"
#include "../../components/nerion/renderable/points.h"
#include "../../components/nerion/renderable/sprite.h"
#include "../../components/nerion/scene/camera/cube.h"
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

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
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
        if (size <= 0 || size > 96 * 1024 * 1024) {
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
    Image Render(Isolated& renderer) {
        if (Word() != 0x3252584e) {
            throw std::runtime_error("Unknown scene protocol");
        }
        const PixelSize size{int(Word(8192)), int(Word(8192))};
        if (size.width_ * size.height_ > 4194304 || !size.width_ || !size.height_) {
            throw std::runtime_error("Unsupported viewport");
        }
        Scene scene;
        scene.SetMsaaSamples(Word(1) ? 4 : 1);
        scene.mirrored_msaa_ = true;
        constexpr std::array mappings{ToneMapping::NONE, ToneMapping::LINEAR, ToneMapping::REINHARD,
                                     ToneMapping::CINEON, ToneMapping::ACES_FILMIC, ToneMapping::NONE,
                                     ToneMapping::AGX, ToneMapping::NEUTRAL};
        const auto tone     = mappings.at(Word(7));
        const auto exposure = Values<1>()[0];
        renderer.SetOutputTransform(OutputTransform::DisplaySrgb(tone, exposure));
        scene.background_ = Tint();
        const auto camera = ReadCamera();
        const auto room   = ReadEnvironment(renderer, scene);
        const auto lights = Word(16384);
        for (unsigned i = 0; i < lights; ++i) {
            ReadLight(scene);
        }
        const auto count = Word(250000);
        std::vector<MaterialRecord> records(count);
        for (auto& material : records) {
            Consume(std::span{material.flags_});
            Consume(std::span{material.maps_});
            material.values_ = Values<21>();
        }
        const auto images = Word(8192);
        std::vector<Map> maps(images + 1);
        for (unsigned i = 1; i <= images; ++i) {
            maps[i] = ReadTexture();
        }
        std::vector<MeshMaterial> materials;
        materials.reserve(count);
        for (const auto& record : records) {
            materials.push_back(MakeMaterial(record, maps));
        }
        const auto geometries = Word(250000);
        std::vector<std::shared_ptr<const Geometry>> objects;
        objects.reserve(geometries);
        for (unsigned i = 0; i < geometries; ++i) {
            objects.push_back(ReadGeometry());
        }
        const auto nodes = Word(250000);
        for (unsigned i = 0; i < nodes; ++i) {
            const auto& geometry = objects.at(Word());
            const auto index     = Word();
            ReadObject(scene, geometry, materials.at(index), records.at(index));
        }
        if (cursor_ != bytes_.size() || nodes == 0) {
            throw std::runtime_error("Invalid scene table length");
        }
        return renderer.RenderToImage(scene, *camera, size);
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
            result = std::make_unique<PerspectiveCamera>(lens[2], lens[0], lens[1], lens[3]);
        }
        result->SetZoom(lens[4]);
        result->position_.Set(pose[12], pose[13], pose[14]);
        result->up_.Set(pose[4], pose[5], pose[6]);
        result->LookAt(pose[12] - pose[8], pose[13] - pose[9], pose[14] - pose[10]);
        return result;
    }

    /**
     * @brief Recreate the observed lighting inputs. Room probes are captured by Nerion
     * on the current device. Retain their target until all consuming draws have completed.
     */
    std::shared_ptr<CubeRenderTarget> ReadEnvironment(Isolated& renderer, Scene& scene) {
        const auto fog   = Word(2);
        const auto color = Tint();
        const auto range = Values<2>();
        if (fog == 1) {
            scene.fog_ = Fog{color, range[0], range[1]};
        } else if (fog == 2) {
            scene.fog_ = FogExp2{color, range[0]};
        }
        const auto source     = Word(2);
        const bool illuminate = Word(1);
        const bool visible    = Word(1);
        const auto params     = Values<5>();
        scene.environment_intensity_ = params[0];
        scene.environment_rotation_  = params[1];
        scene.background_intensity_  = params[2];
        scene.background_rotation_   = params[3];
        scene.background_blurriness_ = params[4];
        scene.environment_shadows_enabled_ = false;
        std::shared_ptr<CubeRenderTarget> target;
        std::shared_ptr<const Environment> environment;
        if (source == 1) {
            Scene room;
            ConfigureOfficialRoom(room);
            target = std::make_shared<CubeRenderTarget>(256, true);
            CubeCamera probe{0.1f, 100, target};
            probe.Update(renderer, room);
            environment = target->GetEnvironment();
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
     * @brief Preserve world light positions and targets after flattening parent transforms.
     */
    void ReadLight(Scene& scene) {
        const auto type   = Word(5);
        const auto color  = Tint();
        const auto ground = Tint();
        const auto p      = Values<11>();
        const Vec3 target{p[4], p[5], p[6]};
        std::shared_ptr<Object3D> light;
        switch (type) {
        case 1: light = scene.CreateChild<AmbientLight>(color, p[0]); break;
        case 2: {
            auto sun = scene.CreateChild<DirectionalLight>(color, p[0]);
            sun->target_ = target;
            light = sun;
            break;
        }
        case 3: light = scene.CreateChild<PointLight>(color, p[0], p[7], p[8]); break;
        case 4: light = scene.CreateChild<HemisphereLight>(color, ground, p[0]); break;
        case 5: {
            auto spot = scene.CreateChild<SpotLight>(color, p[0], p[7], p[9], p[10], p[8]);
            spot->target_ = target;
            light = spot;
            break;
        }
        default: throw std::runtime_error("Unsupported light");
        }
        light->position_.Set(p[1], p[2], p[3]);
    }

    /**
     * @brief Convert the source sampler and align image rows with the recorded UVs.
     */
    Map ReadTexture() {
        const auto width  = Word(8192);
        const auto height = Word(8192);
        if (!width || !height || width * height > 4194304) {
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
        base.unlit_.double_sided_ = state[1] == 2;
        if (v[10] > 0) {
            base.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::MASK;
            base.unlit_.alpha_cutoff_ = v[10];
        } else if (!base.transparent_) {
            base.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::OPAQUE_ALPHA;
        }
        const auto lit = [&](auto& surface) {
            static_cast<MeshBasicMaterial&>(surface) = base;
            surface.normal_map_ = maps.at(m[1]);
            surface.normal_scale_ = {v[15], v[16]};
            surface.emissive_ = {v[3], v[4], v[5], 1};
            surface.emissive_intensity_ = v[14];
            surface.double_sided_ = state[1] == 2;
            surface.alpha_test_ = v[10];
        };
        switch (state[0]) {
        case 0:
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
            static_cast<MeshBasicMaterial&>(surface) = base;
            return surface;
        }
        default: throw std::runtime_error("Unsupported material");
        }
    }

    /**
     * @brief Restore the indexed draw range. Point clouds use the native packed point stream.
     */
    std::shared_ptr<const Geometry> ReadGeometry() {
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
        if (type == PrimitiveTopology::POINTS) {
            std::vector<PointVertex> points;
            points.reserve(count);
            for (const auto i : indices) {
                points.push_back({vertices[i].position_, tinted ? colors[i] : Color{1, 1, 1, 1}});
            }
            return std::make_shared<Geometry>(std::move(points));
        }
        return std::make_shared<Geometry>(type, std::move(vertices), std::move(indices),
            std::vector<SkinVertex>{}, std::vector<MorphTarget>{}, std::vector<Geometry::SecondaryUv>{},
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
     * @brief Dispatch by topology without expanding repeated triangle geometry.
     */
    void ReadObject(Scene& scene, const std::shared_ptr<const Geometry>& geometry,
                    const MeshMaterial& material, const MaterialRecord& record) {
        const auto count = Word(250000 - placements_);
        placements_ += count;
        const bool color = Word(1);
        const auto world = ReadTransform();
        if (!count) {
            return;
        }
        std::shared_ptr<Object3D> object;
        if (count > 1) {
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
            object = mesh;
        } else {
            MeshMaterial local = material;
            if (color) {
                const auto tint = Tint();
                local.color_.r_ *= tint.r_;
                local.color_.g_ *= tint.g_;
                local.color_.b_ *= tint.b_;
            }
            if (record.flags_[0] == 5) {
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
        object->matrix_ = world;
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
    std::filesystem::path directory, output, list;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument{argv[i]};
        if (argument == "--backend=metal") {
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
    std::ifstream input(list);
    if (!input || directory.empty() || output.empty()) {
        throw std::invalid_argument("Missing replay paths");
    }
    std::filesystem::create_directories(output);
    Isolated renderer(options);
    std::string id;
    bool passed = true;
    while (std::getline(input, id)) {
        if (id.empty() || id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")
                              != std::string::npos) {
            throw std::invalid_argument("Invalid scene id");
        }
        std::cout << "START " << id << std::endl;
        try {
            const auto frame = SceneReader(directory / (id + ".nxr")).Render(renderer);
            WriteFrame(frame, output / (id + ".ppm"));
            std::cout << "OK " << id << std::endl;
        } catch (const std::exception& error) {
            std::cout << "FAIL " << id << ' ' << error.what() << std::endl;
            passed = false;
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
