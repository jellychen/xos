/**
 * @file mtl-library.cc
 * @brief Converts Wavefront material factors, map options and relative texture paths.
 */

#include "mtl-library.h"
#include "wavefront-text.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Parse a complete finite numeric token without treating a filename prefix as a number.
 * @param token Text from a material value or option.
 * @return Parsed value, or empty when the token is not a number.
 */
std::optional<float> Number(std::string_view token) {
    std::istringstream input{std::string{token}};
    float              result;
    if (!(input >> result) || !input.eof() || !std::isfinite(result)) {
        return std::nullopt;
    }
    return result;
}

/**
 * @brief Consume one required floating-point option argument.
 * @param statement Remaining map arguments.
 * @return Finite parsed value.
 */
float RequiredNumber(std::istream& statement) {
    std::string token;
    statement >> token;
    if (const auto result = Number(token)) {
        return *result;
    }
    throw std::invalid_argument("Invalid MTL numeric option");
}

/**
 * @brief Read one to three UV components without consuming the next option or path.
 * @param statement Remaining map arguments.
 * @param value Defaults for any missing horizontal and vertical components.
 * @return Parsed horizontal and vertical components. The third component is for 3D maps.
 */
Vec2 MapVector(std::istream& statement, Vec2 value) {
    value.x_ = RequiredNumber(statement);
    for (unsigned component = 1; component < 3; ++component) {
        const auto  position = statement.tellg();
        std::string token;
        if (!(statement >> token)) {
            // The caller diagnoses a missing path after processing its options.
            break;
        }
        if (const auto number = Number(token)) {
            if (component == 1) {
                value.y_ = *number;
            }
        } else {
            statement.clear();
            statement.seekg(position);
            break;
        }
    }
    return value;
}

/**
 * @brief Decode an authored RGB factor while retaining the current material alpha.
 * @param statement Remaining fields after Kd, Ks or Ke.
 * @param color Linear destination color.
 */
void ReadColor(std::istream& statement, Color& color) {
    const auto red   = RequiredNumber(statement);
    const auto green = RequiredNumber(statement);
    const auto blue  = RequiredNumber(statement);
    color            = {
        DecodeWavefrontColor(red),
        DecodeWavefrontColor(green),
        DecodeWavefrontColor(blue),
        color.a_};
}

}  // namespace

/**
 * @brief Decode a Wavefront sRGB color component into the renderer's linear space.
 * @param channel Authored color factor.
 * @return Linear material or vertex color component.
 */
float DecodeWavefrontColor(float channel) noexcept {
    return channel <= 0.04045f ? channel / 12.92f : std::pow((channel + 0.055f) / 1.055f, 2.4f);
}

/**
 * @brief Load declarations from one material library without touching the GPU.
 * @param path Local MTL path. Texture references are relative to its directory.
 */
void MtlLibrary::Load(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("Could not open OBJ material library: " + path.string());
    }
    MeshPhongMaterial* material   = nullptr;
    const auto         directory  = path.parent_path();
    std::size_t        lineNumber = 0;
    try {
        for (std::string line; ReadWavefrontLine(input, line, lineNumber);) {
            std::istringstream statement(std::move(line));
            std::string        keyword;
            statement >> keyword;
            std::ranges::transform(keyword, keyword.begin(), [](char c) {
                return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
            });
            if (keyword == "newmtl") {
                const auto name = WavefrontRemainder(statement);
                material = &materials_.insert_or_assign(name, MeshPhongMaterial{}).first->second;
                continue;
            }
            if (!material) {
                continue;
            }
            if (keyword == "kd") {
                ReadColor(statement, material->color_);
            } else if (keyword == "ks") {
                ReadColor(statement, material->specular_);
            } else if (keyword == "ke") {
                ReadColor(statement, material->emissive_);
            } else if (keyword == "ns") {
                material->shininess_ = RequiredNumber(statement);
            } else if (keyword == "d" || keyword == "tr") {
                std::string token;
                statement >> token;
                if (keyword == "d" && token == "-halo") {
                    statement >> token;
                }
                if (const auto value = Number(token)) {
                    const float opacity = keyword == "tr" ? 1 - *value : *value;
                    if (opacity < 1) {
                        material->opacity_     = std::max(0.0f, opacity);
                        material->transparent_ = true;
                    }
                }
            } else {
                ReadMap(directory, keyword, statement, *material);
            }
        }
        if (input.bad()) {
            throw std::runtime_error("Reading the material library failed");
        }
    } catch (const std::exception& error) {
        throw std::runtime_error(
            path.string() + ":" + std::to_string(lineNumber) + ": " + error.what());
    }
}

/**
 * @brief Look up a declared material before choosing a primitive's shading defaults.
 * @param name Name from the active usemtl record.
 * @return Borrowed parameters, or nullptr when the name has no definition.
 */
const MeshPhongMaterial* MtlLibrary::Find(std::string_view name) const noexcept {
    const auto entry = materials_.find(name);
    return entry != materials_.end() ? &entry->second : nullptr;
}

/**
 * @brief Load a supported texture slot and apply its sampling and UV options.
 * @param directory Directory of the MTL file.
 * @param keyword Lowercase map record type.
 * @param statement Remaining unparsed options and filename.
 * @param material Current Phong material.
 */
void MtlLibrary::ReadMap(
    const std::filesystem::path& directory,
    std::string_view             keyword,
    std::istream&                statement,
    MeshPhongMaterial&           material) {
    std::shared_ptr<const Texture>* binding = nullptr;
    if (keyword == "map_kd") {
        binding = &material.map_;
    } else if (keyword == "map_ks") {
        binding = &material.specular_map_;
    } else if (keyword == "map_ke") {
        binding = &material.emissive_map_;
    } else if (keyword == "map_d") {
        binding = &material.alpha_map_;
    } else if (keyword == "norm") {
        binding = &material.normal_map_;
    } else if (keyword == "bump" || keyword == "map_bump") {
        binding = &material.bump_map_;
    } else if (keyword == "disp") {
        binding = &material.displacement_map_;
    }
    if (!binding || *binding) {
        return;
    }

    TextureCoordinates coordinates;
    TextureSampling    sampling{
           .mipmap_ = TextureSampling::Mipmap::LINEAR,
           .wrap_u_ = TextureSampling::Wrap::REPEAT,
           .wrap_v_ = TextureSampling::Wrap::REPEAT};
    // File names can contain spaces. Consume only leading option tokens before taking the path.
    for (std::string option; (statement >> std::ws).peek() == '-';) {
        statement >> option;
        if (option == "-s") {
            coordinates.scale_ = MapVector(statement, {1, 1});
        } else if (option == "-o") {
            coordinates.offset_ = MapVector(statement, {});
        } else if (option == "-bm") {
            material.bump_scale_ = RequiredNumber(statement);
        } else if (option == "-mm") {
            const auto bias  = RequiredNumber(statement);
            const auto scale = RequiredNumber(statement);
            if (keyword == "disp") {
                material.displacement_bias_  = bias;
                material.displacement_scale_ = scale;
            }
        } else if (option == "-clamp") {
            std::string value;
            statement >> value;
            const auto wrap =
                value == "on" ? TextureSampling::Wrap::CLAMP : TextureSampling::Wrap::REPEAT;
            sampling.wrap_u_ = sampling.wrap_v_ = wrap;
        } else if (option == "-t") {
            static_cast<void>(MapVector(statement, {}));
        } else if (
            option == "-blendu" || option == "-blendv" || option == "-cc" || option == "-imfchan" ||
            option == "-texres" || option == "-type" || option == "-boost") {
            // These metadata options do not select a resource or change its UV transform.
            std::string ignored;
            statement >> ignored;
        } else {
            return;
        }
    }
    const auto filename = WavefrontRemainder(statement);
    if (filename.empty()) {
        return;
    }
    // OBJ V grows upward. Reflect the texture transform when storing top-down UVs.
    coordinates.offset_.y_ = 1 - coordinates.scale_.y_ - coordinates.offset_.y_;
    const auto       space = keyword == "map_kd" || keyword == "map_ke" ? TextureColorSpace::SRGB
                                                                        : TextureColorSpace::LINEAR;
    const auto       path  = (directory / WavefrontPath(filename)).lexically_normal();
    const TextureKey key{path, space, sampling};
    auto             source = textures_.find(key);
    if (source == textures_.end()) {
        source = textures_.emplace(key, Texture::Load(path, space, sampling)).first;
    }
    *binding = Texture::WithCoordinates(source->second, coordinates);
    if (keyword == "map_d") {
        material.transparent_ = true;
    } else if (keyword == "norm") {
        // The derivative-built tangent frame uses the reflected V axis as well.
        material.normal_scale_.y_ = -1;
    }
}

}  // namespace XOS::Nerion::Detail
