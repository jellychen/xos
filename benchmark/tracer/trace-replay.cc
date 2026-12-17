/**
 * @file trace-replay.cc
 * @brief Export only ray inputs for independent Cycles integration and check Tracer outputs.
 */

#include "trace-replay.h"
#include "../../components/nerion/tracer/trace-scene.h"
#include "../../components/nerion/tracer/trace-texture.h"
#include "../../components/nerion/tracer/tracer.h"
#include "../../components/nerion/scene/texture.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <numbers>
#include <type_traits>
#include <unordered_map>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Stream contiguous arrays without expanding indexed meshes to triangle soup.
 */
template<typename T>
void WriteArray(std::ostream& file, const std::vector<T>& data) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (!data.empty()) {
        file.write(reinterpret_cast<const char*>(data.data()), data.size() * sizeof(T));
    }
}

/**
 * @brief Convert packed cubemaps to linear equirectangular input in Blender world coordinates.
 * @param file Binary replay stream receiving the linear RGB rows.
 * @param map Source radiance atlas for either the sky or the scene lighting.
 * @param rotation World-to-atlas quaternion in XYZW order.
 * @param strength Linear intensity multiplier.
 * @param level Normalized prefilter level already resolved at scene capture.
 */
void WriteSky(
    std::ostream& file, const Texture& map, const glm::vec4& rotation, float strength, float level) {
    constexpr int width = 1024, height = width / 2;
    constexpr auto pi = std::numbers::pi_v<float>;
    std::vector<glm::vec3> row(width);
    for (int y = 0; y < height; ++y) {
        const auto latitude = pi * ((y + 0.5f) / height - 0.5f);
        for (int x = 0; x < width; ++x) {
            const auto angle = pi * (1 - 2 * (x + 0.5f) / width);
            const glm::vec3 direction{
                std::cos(angle) * std::cos(latitude), std::sin(angle) * std::cos(latitude),
                std::sin(latitude)};
            row[x] = Detail::SampleTraceEnvironment(map, direction, rotation, level) * strength;
        }
        WriteArray(file, row);
    }
}

/**
 * @brief Emit a versioned local interchange. Indices refer to the same captured draw order.
 */
void WriteInputs(std::ostream& file, const Detail::TraceScene& data) {
    static_assert(std::endian::native == std::endian::little);
    static_assert(sizeof(Detail::TraceVertex) == 76 && sizeof(Detail::TraceFace) == 28);
    const auto& light = data.lighting_;
    const auto& bg    = data.background_;
    const auto vector = [&](const auto& v) { file << v.x << ' ' << v.y << ' ' << v.z << ' '; };
    vector(data.eye_);
    vector(data.forward_);
    vector(data.right_);
    vector(data.up_);
    for (auto value : data.bounds_) {
        file << value << ' ';
    }
    file << data.near_ << ' ' << data.far_ << ' ' << data.orthographic_ << '\n';
    file << bg.r_ << ' ' << bg.g_ << ' ' << bg.b_ << ' ' << bg.a_ << ' '
         << bool(data.environment_) << ' ' << bool(data.sky_) << ' ' << data.planes_.size() << '\n';
    vector(light.ambient_);
    file << light.ambient_.w << ' ';
    for (const auto& gradient : light.diffuse_gradient_) {
        vector(gradient);
    }
    file << '\n' << light.camera_.w << ' ' << light.environment_.w << '\n';
    for (unsigned i = 0; i < light.camera_.w; ++i) {
        vector(light.lights_[i]);
        vector(light.energy_[i]);
        vector(light.cones_[i]);
        file << light.lights_[i].w << ' ' << light.energy_[i].w << ' ' << light.cones_[i].w
             << ' ' << light.light_decay_[i / 4][i % 4] << '\n';
    }

    /*
     * Preserve per-instance tint and material parameters separately. Repeated texture
     * references point to one payload even when thousands of instances share the map.
     */
    std::unordered_map<const Texture*, unsigned> indices;
    std::vector<const Texture*> maps;
    file << data.draws_.size() << ' ' << data.faces_.size() << ' ' << data.vertices_.size() << '\n';
    for (const auto& draw : data.draws_) {
        const auto& mat   = draw.Material();
        const auto  color = draw.MaterialColor();
        const auto* pbr   = mat.Standard();
        const auto* phong = mat.Phong();
        const auto* lambert = mat.Diffuse();
        const auto* surface = mat.Surface();
        const auto emission = surface ? surface->emissive_ : Color{0, 0, 0, 1};
        const auto specular = phong ? phong->specular_ : Color{0, 0, 0, 1};
        const float gain    = surface ? surface->emissive_intensity_ : 0;
        const bool flat = (phong && phong->flat_shaded_) || (lambert && lambert->flat_shaded_);
        const int kind = !mat.Lit() ? 0 : lambert ? 1 : pbr ? 2 : phong ? 3 : 4;
        const float rough = phong ? std::sqrt(2 / (2 + std::max(0.f, phong->shininess_)))
                                  : pbr ? pbr->roughness_ : 1;
        unsigned map = 0;
        if (mat.map_) {
            const auto [entry, fresh] = indices.emplace(mat.map_.get(), maps.size() + 1);
            if (fresh) {
                maps.push_back(mat.map_.get());
            }
            map = entry->second;
        }
        const bool omitted = draw.Topology() != PrimitiveTopology::TRIANGLES || draw.Wireframe() ||
                             !mat.color_write_;
        const bool extra = mat.Normal() || mat.Matcap() || mat.Depth() || mat.Shadow() ||
                           (surface && (surface->normal_map_ || surface->bump_map_)) ||
                           (pbr && (pbr->metallic_roughness_map_ || pbr->clearcoat_ > 0));
        file << color.r_ << ' ' << color.g_ << ' ' << color.b_ << ' ' << kind << ' ' << rough
             << ' ' << (pbr ? pbr->metalness_ : 0) << ' ' << (pbr ? pbr->ior_ : 1.5f)
             << ' ' << (pbr ? pbr->transmission_ : 0) << ' ' << emission.r_ * gain
             << ' ' << emission.g_ * gain << ' ' << emission.b_ * gain << ' ' << map
             << ' ' << int(mat.Side()) << ' ' << (mat.Transparent() ? mat.Opacity() * color.a_ : 1)
             << ' ' << flat << ' ' << omitted << ' ' << extra << ' '
             << specular.r_ << ' ' << specular.g_ << ' ' << specular.b_ << '\n';
    }
    file << maps.size() << '\n';
    for (const auto* map : maps) {
        const auto size = map->GetImage().size_;
        const auto& uv = map->UvTransform();
        const auto& filter = map->Sampling();
        file << size.width_ << ' ' << size.height_ << ' ' << map->IsRgba16f() << ' '
             << (map->ColorSpace() == TextureColorSpace::SRGB) << ' ' << int(map->Coordinates().channel_)
             << ' ' << int(filter.wrap_u_) << ' ' << int(filter.wrap_v_) << ' '
             << int(filter.magnification_) << ' ' << uv[0] << ' ' << uv[1] << ' ' << uv[2]
             << ' ' << uv[4] << ' ' << uv[5] << ' ' << uv[6] << '\n';
        const auto& bytes = map->PixelBytes();
        file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }
    if (data.environment_) {
        WriteSky(file, *data.environment_, data.environment_rotation_, data.environment_intensity_, 0);
    }
    if (data.sky_) {
        WriteSky(file, *data.sky_, data.sky_rotation_, data.sky_intensity_, data.sky_level_);
    }
    WriteArray(file, data.vertices_);
    WriteArray(file, data.faces_);
    WriteArray(file, data.primitives_);
}

}  // namespace

/**
 * @brief Keep export and integration sequential so the two acceleration inputs never overlap.
 */
Image TraceReplay::Render(
    const Scene& scene, const Camera& camera, PixelSize size,
    unsigned nodes, unsigned volumes, bool views, bool probe) const {
    TraceOptions options;
    options.size_                = size;
    options.samples_per_pixel_   = samples_;
    options.max_bounces_         = direct_only_ ? 0 : (lighting_ ? 12 : 4);
    options.denoise_             = denoise_;
    options.filter_glossy_       = 0;
    options.backend_             = backend_;
    options.require_gpu_integration_ = backend_ != TraceBackend::CPU;
    if (!skip_export_ && !lighting_ && backend_ != TraceBackend::CPU) {
        auto data = Detail::CaptureTraceScene(scene, camera, options);
        Detail::PrepareTraceGeometry(data, {});
        std::ofstream file;
        file.exceptions(std::ios::badbit | std::ios::failbit);
        file.open(path_.string() + ".rays", std::ios::binary);
        file << std::setprecision(9) << (direct_only_ ? "NXR2D " : "NXR2 ") << size.width_ << ' ' << size.height_ << ' '
             << nodes << ' ' << volumes << ' ' << views << ' ' << probe << '\n';
        WriteInputs(file, data);
        file.close();
    }

    /*
     * Only measure submission through completed framebuffer delivery. Exclude packet
     * decoding, Cycles interchange, validation and disk I/O from every iteration.
     */
    TraceResult result;
    for (unsigned run = 0; run <= runs_; ++run) {
        result = {};
        std::promise<TraceResult> completion;
        auto future = completion.get_future();
        const auto start = std::chrono::steady_clock::now();
        auto stop = Tracer::RenderAsync(scene, camera, options, [&](TraceResult result) {
            completion.set_value(std::move(result));
        });
        result = future.get();
        const auto elapsed = std::chrono::steady_clock::now() - start;
        if (!result) {
            throw std::runtime_error("Trace failed: " + result.error_);
        }
        /**
         * Reject misleading benchmark numbers if a future dispatch changes adapters
         * or executes any requested GPU integration on the host.
         */
        if ((backend_ != TraceBackend::AUTO && backend_ != result.backend_) ||
            result.gpu_integration_ != options.require_gpu_integration_) {
            throw std::runtime_error("Trace backend changed during replay");
        }
        if (denoise_) {
            /*
             * Raw output remains available to applications after an OIDN error.
             * It is never a valid denoising result for this comparison.
             */
            if (!result.denoised_ || !result.denoise_guides_ ||
                result.gpu_denoise_ != result.gpu_integration_ || result.denoise_device_.empty()) {
                throw std::runtime_error("OIDN device or guide mismatch: " + result.denoise_error_);
            }
            std::cout << "OIDN " << path_.filename().string() << ' ' << run << ' '
                      << result.denoise_ms_ << ' ' << result.gpu_denoise_ << ' '
                      << result.denoise_device_ << std::endl;
        }
        const auto pixels = std::size_t(size.width_) * size.height_;
        if (result.linear_pixels_.size() != pixels || result.image_.pixels_.size() != pixels * 4 ||
            result.sampling_.paths_ != pixels * samples_) {
            throw std::runtime_error("Unexpected framebuffer, backend or incomplete sample budget");
        }
        for (const auto& c : result.linear_pixels_) {
            if (!std::isfinite(c.r_) || !std::isfinite(c.g_) || !std::isfinite(c.b_) ||
                !std::isfinite(c.a_) || c.a_ < 0 || c.a_ > 1 ||
                std::min({c.r_, c.g_, c.b_}) < -1e-5f) {
                throw std::runtime_error("Invalid radiance or coverage");
            }
        }
        if (runs_) {
            const auto ms = std::chrono::duration<double, std::milli>(elapsed).count();
            std::cout << "TIME " << path_.filename().string() << ' ' << run << ' ' << ms << ' '
                      << int(result.backend_) << ' ' << result.gpu_integration_ << std::endl;
        }
    }
    /*
     * Keep HDR values for numerical checks before the filmic curve compresses highlights.
     */
    static_assert(sizeof(Color) == sizeof(float) * 4);
    std::ofstream linear;
    linear.exceptions(std::ios::badbit | std::ios::failbit);
    linear.open(path_.string() + ".rgba32f", std::ios::binary);
    WriteArray(linear, result.linear_pixels_);
    linear.close();
    std::cout << "TRACE " << path_.filename().string() << ' ' << int(result.backend_) << ' '
              << result.gpu_integration_ << ' ' << result.sampling_.paths_ << std::endl;
    return std::move(result.image_);
}

}  // namespace XOS::Nerion::test
