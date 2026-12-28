/**
 * @file textures.cc
 * @brief Check packed textures and differentiable sampling.
 */

#include "textures.h"

#include "comparison.h"
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/texture.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {

/**
 * @brief Include a partially active second workgroup.
 */
constexpr unsigned kSamples = 67;

/**
 * @brief Match the axis order and filters of texture-reference.py.
 * @return Sampler layouts in reference file order.
 */
std::vector<TextureLayout> Layouts() {
    using enum TextureAddress;
    using enum TextureFilter;
    using enum TextureFormat;
    return {
        {{7}, 1, 1, F32, LINEAR, LINEAR, {CLAMP}, false},
        {{5, 3}, 2, 0, U8, LINEAR, LINEAR, {WRAP, MIRROR}},
        {{4, 2, 3}, 1, 0, F32, LINEAR, LINEAR, {CLAMP, BORDER, WRAP}},
        {{3, 3}, 4, 0, F16, CLOSEST, CLOSEST, {BORDER, MIRROR}},
        {{9}, 1, 0, I8, CLOSEST, LINEAR, {WRAP}},
        {{6, 5}, 1, 1, I16, LINEAR, LINEAR, {BORDER, CLAMP}, false},
        {{4, 2, 2}, 2, 1, U16, LINEAR, LINEAR, {MIRROR, WRAP, BORDER}},
        {{7}, 1, 0, I32, DEFAULT, DEFAULT, {MIRROR}},
        {{5, 3, 2}, 4, 0, U32, DEFAULT, DEFAULT, {WRAP, BORDER, CLAMP}},
        {{8, 4}, 1, 1, F32, DEFAULT, DEFAULT, {MIRROR}},
        {{8}, 1, 0, F32, LINEAR, LINEAR, {BORDER}},
        {{10}, 1, 0, F32, CLOSEST, CLOSEST, {MIRROR}},
    };
}

/**
 * @brief Check invalid resource descriptions and mismatched graph arguments.
 * @throws std::runtime_error If a malformed texture was accepted.
 */
void CheckTextureErrors() {
    const auto reject = [](const auto& test) {
        try {
            (void)Kernel([&] {
                Buffer("output").Store(Tid(), Constant(0));
                test();
            });
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Invalid texture operation accepted");
    };
    reject([] { (void)Texture(Table("data"), {{}}); });
    reject([] {
        (void)Texture(
            Table("data"),
            {
                {1, 2, 3, 4}
        });
    });
    reject([] {
        (void)Texture(
            Table("data"),
            {
                {1, 0}
        });
    });
    reject([] { (void)Texture(Table("data"), {{4}, 3}); });
    reject([] {
        (void)Texture(
            Table("data"),
            {
                {2, 3},
                1, 3
        });
    });
    reject([] {
        (void)Texture(
            Table("data"),
            {
                {65536, 65536}
        });
    });
    reject([] { (void)Texture(Table("data"), {{65536}, 1, 0}); });
    reject([] {
        (void)Texture(Table("data"), {{4}, 1, 1, TextureFormat::U32, TextureFilter::LINEAR});
    });
    reject([] {
        (void)Texture(
            Table("data"),
            {{4}, 1, 2, TextureFormat::I32, TextureFilter::CLOSEST, TextureFilter::LINEAR});
    });
    reject([] {
        (void)Texture(
            Table("data"),
            {
                .shape_ = {1},
                  .address_ = {TextureAddress::BORDER, TextureAddress::WRAP}
        });
    });
    reject([] { (void)Texture(Input("data"), {{1}, 1, 1, TextureFormat::F16}); });
    reject([] { (void)Texture(Tid(), {{4}}); });
    reject([] {
        (void)TextureSample(
            Texture(
                Table("data"),
                {
                    {2, 2}
        }),
            {Constant(0)});
    });
    reject([] { (void)TextureSample(Texture(Table("data"), {{2}}), {UInt(0)}); });
    reject([] { (void)TextureSample(Texture(Table("data"), {{2}}), {Constant(0)}, UInt(1)); });
    reject([] {
        (void)PackTexture(
            {
                {2, 2}
        },
            {});
    });
    reject([] {
        const auto tex = Texture(Table("data"), {{2}});
        (void)Exercised::ApplyComponents(
            "texture_sample", std::array{tex, Constant(0), Constant(0), Constant(0)});
    });
    Value foreign{};
    (void)Kernel([&] {
        foreign = Texture(Table("data"), {{2}});
        Buffer("output").Store(Tid(), TextureSample(foreign, {Constant(0)})[0]);
    });
    reject([&] { (void)TextureSample(foreign, {Constant(0)}); });
}

/**
 * @brief Compare every mip word with the source runtime's packing.
 * @param input Reference stream positioned at the next packed image.
 * @param layout Static description matching the reference.
 * @return Locally generated texture words for the device.
 * @throws std::runtime_error For a corrupt file or incorrectly generated mip.
 */
std::vector<std::uint32_t> LoadImage(std::ifstream& input, const TextureLayout& layout) {
    const auto                 offsets = layout.LevelOffsets();
    const auto                 pack    = layout.ChannelsPerWord();
    std::vector<std::uint32_t> expected(1 + (offsets.back() - 1) / pack);
    for (auto& word : expected) {
        if (!(input >> word)) {
            throw std::runtime_error("Truncated packed image");
        }
    }
    const auto bytes = std::as_bytes(std::span(expected)).first(offsets[1] * (4 / pack));
    auto       words = PackTexture(layout, bytes);
    if (words != expected) {
        throw std::runtime_error("Texture mip chain mismatch");
    }
    return words;
}

}  // namespace

/**
 * @brief Record sampling and gradient probes.
 * @param names Optional inventory of exercised Warp names.
 * @return One graph per texture layout.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> TextureProbes(std::set<std::string_view>* names) {
    std::vector<Kernel> programs;
    for (const auto& layout : Layouts()) {
        programs.push_back(Kernel([&] {
            const auto t = Tid(), points = Input("points");
            const auto direct  = layout.format_ == TextureFormat::F32 && layout.levels_ == 1;
            const auto texture = Texture(direct ? Input("pixels") : Table("packed"), layout);
            std::array<Value, 4> point{};
            for (unsigned i = 0; i < point.size(); ++i) {
                point[i] = points[t * UInt(4) + UInt(i)];
            }
            std::vector<Value> args{texture};
            args.insert(args.end(), point.begin(), point.begin() + layout.shape_.size());
            if (layout.levels_ != 1) {
                args.push_back(point[3]);
            }
            if (names) {
                names->insert("texture_sample");
            }
            const auto components = Exercised::ApplyComponents("texture_sample", args);
            if (components.size() != layout.channels_) {
                throw std::logic_error("Invalid texture sample width");
            }
            for (unsigned i = 0; i < components.size(); ++i) {
                Buffer("out" + std::to_string(i)).Store(t, components[i]);
            }
            if (components.size() == 1) {
                const auto derivatives = Gradients(components[0], point);
                for (unsigned i = 0; i < point.size(); ++i) {
                    Buffer("grad" + std::to_string(i)).Store(t, derivatives[i]);
                }
            }
        }));
    }
    return programs;
}

/**
 * @brief Compare packed levels, samples and gradients with Warp CPU.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestTextures(const Computer& computer) {
    CheckTextureErrors();
    const auto                      layouts  = Layouts();
    const auto                      programs = TextureProbes();
    std::ifstream                   input("benchmark/parallix/texture-reference.txt");
    std::array<float, kSamples * 4> points{};
    for (auto& value : points) {
        if (!(input >> value)) {
            throw std::runtime_error("Truncated texture coordinates");
        }
    }
    for (unsigned index = 0; index < layouts.size(); ++index) {
        const auto&                                 graph  = programs[index];
        const auto&                                 layout = layouts[index];
        const auto                                  words  = LoadImage(input, layout);
        std::vector<View>                           bindings{View(points)};
        std::vector<std::span<const std::uint32_t>> tables;
        std::vector<float>                          pixels;
        if (graph.Tables().empty()) {
            pixels.resize(words.size());
            std::memcpy(pixels.data(), words.data(), words.size() * sizeof(float));
            bindings.emplace_back(pixels);
        } else {
            tables.emplace_back(words);
        }
        std::vector<std::array<float, kSamples>> outputs(graph.Buffers().size() - bindings.size());
        for (auto& output : outputs) {
            output.fill(std::numeric_limits<float>::quiet_NaN());
            bindings.emplace_back(output);
        }
        /*
         * Remove the final word. Even a sample that touches only the
         * base image must reject an incomplete resource before writing.
         */
        const auto run = [&](const auto& images, const auto& views) {
            computer.Run(graph, Dispatch{kSamples, {}, {}, {}, images, {}, views});
        };
        auto shortTables = tables;
        auto shortViews  = bindings;
        if (tables.empty()) {
            shortViews[1] = View(std::span(pixels).first(pixels.size() - 1));
        } else {
            shortTables[0] = shortTables[0].first(words.size() - 1);
        }
        bool rejected = false;
        try {
            run(shortTables, shortViews);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        for (const auto& output : outputs) {
            if (!rejected || !std::ranges::all_of(output, [](float x) { return std::isnan(x); })) {
                throw std::runtime_error("Truncated texture reached device execution");
            }
        }
        run(tables, bindings);
        for (unsigned field = 0; field < outputs.size(); ++field) {
            for (unsigned lane = 0; lane < kSamples; ++lane) {
                float expected;
                if (!(input >> expected)) {
                    throw std::runtime_error("Truncated texture samples");
                }
                const auto value    = outputs[field][lane];
                const auto gradient = field >= layout.channels_;
                Observe(gradient ? "texture.gradient" : "texture.channel", value);
                if (std::bit_cast<std::uint32_t>(value) != std::bit_cast<std::uint32_t>(expected)) {
                    throw std::runtime_error(
                        "Texture " + std::to_string(index) + " field " + std::to_string(field) +
                        " lane " + std::to_string(lane) + " got " + std::to_string(value) +
                        " expected " + std::to_string(expected));
                }
            }
        }
    }
    std::string extra;
    if (input >> extra) {
        throw std::runtime_error("Excess texture reference columns");
    }
}

}  // namespace XOS::Parallix
