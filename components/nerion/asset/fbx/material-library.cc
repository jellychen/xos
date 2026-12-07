/**
 * @file material-library.cc
 * @brief Loads Phong and diffuse FBX material parameters and embedded or external textures.
 */

#include "material-library.h"
#include "transform.h"
#include "../../../../common/strings/ascii.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail::fbx {
namespace {

/**
 * @brief Convert authored sRGB color factors to the renderer's linear space.
 * @param value Source value used by the conversion or output written by the reader.
 * @return Converted RGB color in the renderer’s linear color space.
 */
Color Linear(glm::vec3 value) {
    const auto decode = [](float channel) {
        return channel <= 0.04045f ? channel / 12.92f : std::pow((channel + 0.055f) / 1.055f, 2.4f);
    };
    return {decode(value.x), decode(value.y), decode(value.z), 1};
}

/**
 * @brief Read a texture path with the file's Windows or Unix separator spelling.
 * @param path Local filesystem path for this operation.
 * @return Path resolved relative to the source asset directory.
 */
std::filesystem::path Path(std::string_view path) {
    std::string portable{path};
    std::ranges::replace(portable, '\\', '/');
    return std::filesystem::path{std::u8string(portable.begin(), portable.end())};
}

/**
 * @brief Decode inline ASCII video data as bytes without copying the source text.
 * @param content Bytes or text inside the selected asset element.
 * @return Binary bytes decoded from the embedded asset data.
 */
std::vector<std::uint8_t> DecodeBase64(const Element& content) {
    constexpr std::string_view alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<std::uint8_t> bytes;
    unsigned                  bits  = 0;
    unsigned                  count = 0;
    for (std::size_t field = 0; field < content.values_.size(); ++field) {
        for (const char symbol : content.String(field)) {
            if (symbol == '=') {
                return bytes;
            }
            if (symbol == '\n' || symbol == '\r' || symbol == ' ' || symbol == '\t') {
                continue;
            }
            const auto offset = alphabet.find(symbol);
            if (offset == std::string_view::npos) {
                throw std::invalid_argument("Invalid embedded FBX texture encoding");
            }
            bits = (bits << 6) | static_cast<unsigned>(offset);
            count += 6;
            if (count >= 8) {
                count -= 8;
                bytes.push_back(static_cast<std::uint8_t>(bits >> count));
            }
        }
    }
    return bytes;
}

}  // namespace

/**
 * @brief Load a material by connection ID, or provide a neutral fallback.
 * @param material FBX material record or connection identifier to resolve.
 * @return Borrowed material owned by the library, or its neutral fallback.
 */
const MeshMaterial& MaterialLibrary::Get(std::int64_t material) {
    if (const auto existing = materials_.find(material); existing != materials_.end()) {
        return existing->second;
    }
    MeshPhongMaterial converted;
    if (const auto* source = graph_.Object(material, "Material")) {
        const auto* model = Property(*source, "ShadingModel");
        const bool  lambert = model && !model->values_.empty() &&
                              XOS::Common::EqualsIgnoreAsciiCase(
                                  model->String(model->values_.size() - 1), "lambert");
        converted.color_ = Linear(Vector(
            *source,
            Property(*source, "Diffuse") ? "Diffuse" : "DiffuseColor",
            {0.8f, 0.8f, 0.8f}));
        converted.emissive_ =
            Linear(Vector(*source, Property(*source, "Emissive") ? "Emissive" : "EmissiveColor"));
        converted.emissive_intensity_ = static_cast<float>(Number(*source, "EmissiveFactor", 1));
        converted.specular_           = Linear(Vector(
            *source,
            Property(*source, "Specular") ? "Specular" : "SpecularColor",
            {0.06667f, 0.06667f, 0.06667f}));
        converted.shininess_   = static_cast<float>(std::max(0., Number(*source, "Shininess", 30)));
        converted.bump_scale_  = static_cast<float>(Number(*source, "BumpFactor", 1));
        converted.color_.a_    = static_cast<float>(std::clamp(
            Number(*source, "Opacity", 1 - Number(*source, "TransparencyFactor", 0)), 0., 1.));
        converted.transparent_ = converted.color_.a_ < 1;
        for (const auto& [texture, slot] : graph_.Children(material)) {
            if (slot == "DiffuseColor" || slot == "Diffuse") {
                converted.map_ = ReadTexture(texture, TextureColorSpace::SRGB);
            } else if (slot == "NormalMap") {
                converted.normal_map_ = ReadTexture(texture, TextureColorSpace::LINEAR);
            } else if (slot == "Bump") {
                converted.bump_map_ = ReadTexture(texture, TextureColorSpace::LINEAR);
            } else if (slot == "EmissiveColor") {
                converted.emissive_map_ = ReadTexture(texture, TextureColorSpace::SRGB);
            } else if (!lambert && slot == "SpecularColor") {
                converted.specular_map_ = ReadTexture(texture, TextureColorSpace::LINEAR);
            }
        }
        if (lambert) {
            // Preserve the common imported maps and discard the Phong-only highlight settings.
            MeshLambertMaterial diffuse;
            static_cast<MeshBasicMaterial&>(diffuse) = std::move(converted);
            static_cast<MeshLitParameters&>(diffuse) = std::move(converted);
            return materials_.emplace(material, std::move(diffuse)).first->second;
        }
    }
    return materials_.emplace(material, std::move(converted)).first->second;
}

/**
 * @brief Decode a texture with the sampling and color encoding of its FBX slot.
 * @param id FBX object or connection identifier.
 * @param color Color-space interpretation selected by the material slot.
 * @return Shared decoded texture, or an empty handle when the slot cannot be resolved.
 */
std::shared_ptr<const Texture> MaterialLibrary::ReadTexture(
    std::int64_t      id,
    TextureColorSpace color) {
    const auto key = std::pair{id, color};
    if (const auto found = textures_.find(key); found != textures_.end()) {
        return found->second;
    }
    const auto* texture = graph_.Object(id, "Texture");
    if (!texture) {
        return {};
    }
    TextureSampling sampling;
    sampling.mipmap_     = TextureSampling::Mipmap::LINEAR;
    sampling.wrap_u_     = Number(*texture, "WrapModeU", 0) == 0 ? TextureSampling::Wrap::REPEAT
                                                                 : TextureSampling::Wrap::CLAMP;
    sampling.wrap_v_     = Number(*texture, "WrapModeV", 0) == 0 ? TextureSampling::Wrap::REPEAT
                                                                 : TextureSampling::Wrap::CLAMP;
    const Element* video = nullptr;
    for (const auto& link : graph_.Children(id)) {
        if ((video = graph_.Object(link.object_, "Video"))) {
            break;
        }
    }
    std::shared_ptr<const Texture> result;
    if (const auto* content = video ? video->Find("Content") : nullptr;
        content && !content->values_.empty()) {
        if (const auto* bytes = std::get_if<std::span<const std::uint8_t>>(&content->values_[0])) {
            if (!bytes->empty()) {
                result = Texture::FromEncoded(*bytes, color, sampling);
            }
        } else if (const auto inlineBytes = DecodeBase64(*content); !inlineBytes.empty()) {
            result = Texture::FromEncoded(inlineBytes, color, sampling);
        }
    }
    // Texture and video records can each carry a locator. Try the texture's authored path before
    // the linked video path.
    for (const auto* record : {texture, video}) {
        if (!record || result) {
            continue;
        }
        for (const auto field : {"RelativeFilename", "RelativeFileName", "FileName", "Filename"}) {
            const auto* name = record->Find(field);
            if (!name || name->String().empty()) {
                continue;
            }
            const auto path = Path(name->String());
            // Copied models often lose exporter-specific folders. Try the authored relative
            // location, then a colocated file.
            for (const auto& candidate : {directory_ / path, directory_ / path.filename()}) {
                std::error_code error;
                if (!result && std::filesystem::is_regular_file(candidate, error)) {
                    result = Texture::Load(candidate, color, sampling);
                }
            }
        }
    }
    return textures_.emplace(key, std::move(result)).first->second;
}

}  // namespace XOS::Nerion::Detail::fbx
