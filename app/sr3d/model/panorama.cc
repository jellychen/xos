/**
 * @file panorama.cc
 * @brief Decode HDR pixels once and prefilter the portable document copy.
 */
#include "panorama.h"
#include "components/nerion/asset/image/decode-hdr.h"
#include "components/nerion/asset/image/decode-raster.h"
#include "components/nerion/scene/texture.h"
#include "components/nerion/scene/ibl/environment.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <glm/gtc/packing.hpp>
#include <sstream>
#include <stdexcept>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Bound the source allocation before handing RGBE data to the decoder.
 * @param path Local panorama path.
 * @throws std::invalid_argument For unsupported headers, axes or dimensions.
 */
void CheckSource(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    char          line[1024]{};
    for (int i = 0; i < 128 && stream.getline(line, sizeof(line)); ++i) {
        if (line[0] != '\0' && line[0] != '\r') {
            continue;
        }
        int         width = 0, height = 0;
        std::string vertical, horizontal;
        if (stream.getline(line, sizeof(line)) &&
            (std::istringstream(line) >> vertical >> height >> horizontal >> width) &&
            vertical == "-Y" && horizontal == "+X" && width > 0 && width <= 8192 && height > 0 &&
            height <= 4096) {
            return;
        }
        break;
    }
    throw std::invalid_argument("Expected a Radiance panorama up to 8192 x 4096");
}

/**
 * @brief Decode sRGB once per code value, not once per sample.
 */
std::array<float, 256> LinearValues() {
    std::array<float, 256> table{};
    for (std::size_t i = 0; i < table.size(); ++i) {
        const float v = float(i) / 255.f;
        table[i]      = v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
    }
    return table;
}

/**
 * @brief Box-filter source radiance while retaining the original resolution for display.
 * @param result Document copy being constructed on the worker.
 * @param w Width in pixels.
 * @param h Height in pixels.
 * @param sample Read one linear channel from the decoder's native storage.
 */
template <class Sample>
void Filter(Panorama& result, int w, int h, const Sample& sample) {
    if (w <= 0 || w > 8192 || h <= 0 || h > 4096) {
        throw std::invalid_argument("Invalid panorama dimensions");
    }
    result.source_width_  = w;
    result.source_height_ = h;
    const int width = result.width_ = std::min(w, Panorama::max_width_);
    const int height = result.height_ = std::min(h, Panorama::max_height_);
    result.rgb_.resize(width * height * 3);
    for (int y = 0; y < height; ++y) {
        const int top = y * h / height, bottom = (y + 1) * h / height;
        for (int x = 0; x < width; ++x) {
            const int left = x * w / width, right = (x + 1) * w / width;
            const int samples = (right - left) * (bottom - top);
            for (int c = 0; c < 3; ++c) {
                double sum = 0;
                for (int j = top; j < bottom; ++j) {
                    for (int i = left; i < right; ++i) {
                        sum += sample(j * w + i, c);
                    }
                }
                result.rgb_[3 * (y * width + x) + c] =
                    glm::packHalf1x16(static_cast<float>(std::min(sum / samples, 65504.)));
            }
        }
    }
}

}

/**
 * @brief Reject invalid half-floats before constructing the shared native environment.
 * @throws std::invalid_argument If a restored panorama cannot be used.
 */
void Panorama::Bake() {
    if (!source_width_ && !source_height_) {
        source_width_  = width_;
        source_height_ = height_;
    }
    if (source_width_ < width_ || source_height_ < height_ || source_width_ > 8192 ||
        source_height_ > 4096 || width_ < 1 || width_ > max_width_ || height_ < 1 ||
        height_ > max_height_ || name_.empty() || name_.size() > 1024 ||
        name_.find('\0') != std::string::npos ||
        rgb_.size() != static_cast<std::size_t>(width_ * height_ * 3)) {
        throw std::invalid_argument("Invalid embedded panorama");
    }
    std::vector<float> linear(rgb_.size());
    for (std::size_t i = 0; i < rgb_.size(); ++i) {
        linear[i] = glm::unpackHalf1x16(rgb_[i]);
        if (!std::isfinite(linear[i]) || linear[i] < 0) {
            throw std::invalid_argument("Invalid environment radiance");
        }
    }
    /*
     * Reinhard compression is only for the thumbnail. Preserve the full radiance for IBL.
     */
    preview_.resize(preview_width_ * preview_height_ * 4, 255);
    for (int y = 0; y < preview_height_; ++y) {
        const int row = y * height_ / preview_height_;
        for (int x = 0; x < preview_width_; ++x) {
            const int column = x * width_ / preview_width_;
            for (int c = 0; c < 3; ++c) {
                const float value   = linear[3 * (row * width_ + column) + c];
                const float light   = hdr_ ? value / (1.f + value) : std::min(1.f, value);
                const float display = light <= .0031308f
                                          ? light * 12.92f
                                          : 1.055f * std::pow(light, 1.f / 2.4f) - .055f;
                preview_[4 * (y * preview_width_ + x) + c] = std::uint8_t(255 * display + .5f);
            }
        }
    }
    map_ = Nerion::Environment::FromEquirectangular(
        {width_, height_}, linear, Nerion::Environment::Resolution::COMPACT);
}

/**
 * @brief Box-filter the source in linear space so small highlights retain their energy.
 * @param path Confirmed local image file.
 * @param builtin Mark a selected catalog resource.
 * @return Ready-to-render environment with repeatable project round trips.
 * @throws std::exception If the file cannot be read or decoded.
 */
std::shared_ptr<const Panorama> Panorama::Load(const std::filesystem::path& path, bool builtin) {
    if (std::filesystem::file_size(path) > 128ull * 1024 * 1024) {
        throw std::invalid_argument("Panorama exceeds 128 MiB");
    }
    auto       result = std::make_shared<Panorama>();
    const auto name   = path.filename().u8string();
    result->name_.assign(name.begin(), name.end());
    result->builtin_ = builtin;
    auto extension   = path.extension().u8string();
    for (auto& letter : extension) {
        if (letter >= u8'A' && letter <= u8'Z') {
            letter += u8'a' - u8'A';
        }
    }
    result->hdr_ = extension == u8".hdr";
    if (result->hdr_) {
        CheckSource(path);
        const auto source = Nerion::Detail::DecodeHdrImage(path);
        Filter(*result, source.size_.width_, source.size_.height_, [&](int i, int c) {
            return source.pixels_.get()[3 * i + c];
        });
    } else {
        const auto        texture = Nerion::Detail::DecodeRasterImage(path, {8192, 4096});
        const auto&       source  = texture->GetImage();
        static const auto table   = LinearValues();
        Filter(*result, source.size_.width_, source.size_.height_, [&](int i, int c) {
            return table[source.pixels_[4 * i + c]] * (source.pixels_[4 * i + 3] / 255.f);
        });
    }
    result->Bake();
    return result;
}
}
