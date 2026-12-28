/**
 * @file finish.h
 * @brief Immutable per-object PBR recipes shared by the inspector, history and project IO.
 */
#ifndef APP_SR3D_MODEL_FINISH_H
#define APP_SR3D_MODEL_FINISH_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace XOS::Sr3d::Detail {

/** @brief Stable project identifiers. Append new families at the end. */
enum class FinishKind {
    STANDARD,
    METAL,
    GLASS,
    CERAMIC,
    RESIN,
    CLAY,
    COUNT
};

/** @brief Integer ticks avoid cumulative drift when scrubbing or replaying a gesture. */
enum class Channel {
    COLOR,
    METAL,
    ROUGH,
    NORMAL,
    AO,
    REFLECT,
    ANISOTROPY,
    DIRECTION,
    TRANSMISSION,
    IOR,
    ABSORPTION,
    GLAZE,
    GLAZE_ROUGH,
    SCATTER,
    RADIUS,
    GRAIN,
    POROSITY,
    GRAIN_SIZE,
    COAT,
    COAT_ROUGH,
    SCALE_U,
    SCALE_V,
    ROTATION,
    THIN,
    COATED,
    // Keep the original 25 channel IDs stable for project versions 3 through 10.
    EMISSION,
    EMISSION_POWER,
    COUNT
};

/** @brief Fixed-point range and display divisor for one channel. */
struct ChannelRange {
    int low_{};
    int high_    = 100;
    int divisor_ = 100;
};

/** @brief Use the same limits in the UI and when validating files. */
constexpr ChannelRange Range(Channel key) {
    switch (key) {
    case Channel::EMISSION_POWER: return {0, 1600};
    case Channel::EMISSION:
    case Channel::COLOR:      return {0, 0xffffff, 1};
    case Channel::NORMAL:     return {0, 200};
    case Channel::DIRECTION:  return {0, 180, 1};
    case Channel::ROTATION:   return {0, 360, 1};
    case Channel::IOR:        return {100, 250};
    case Channel::ABSORPTION: return {1, 500, 10};
    case Channel::RADIUS:     return {1, 120, 10};
    case Channel::GRAIN_SIZE: return {1, 80, 10};
    case Channel::SCALE_U:
    case Channel::SCALE_V:    return {10, 1000};
    case Channel::THIN:
    case Channel::COATED:     return {0, 1, 1};
    default:                  return {};
    }
}

/** @brief An imported image is immutable, so history never duplicates texels. */
struct FinishImage {
    int                  width_{}, height_{};
    std::vector<uint8_t> rgba_;
};

/** @brief Zero clears a map, 1..3 denote built-ins, 4 denotes an imported image. */
struct FinishMap {
    uint8_t                            kind_{};
    std::shared_ptr<const FinishImage> image_;
    bool                               operator==(const FinishMap&) const = default;
};

/** @brief Stored authored values, independent of GPU lifetimes. */
struct Finish {
    FinishKind                                 kind_{FinishKind::STANDARD};
    int                                        preset_{};
    std::array<int32_t, int(Channel::COUNT)>   values_{};
    std::array<FinishMap, int(Channel::COUNT)> maps_{};
    bool                                       operator==(const Finish&) const = default;

    [[nodiscard]] int Get(Channel key) const {
        return values_[int(key)];
    }

    [[nodiscard]] float Number(Channel key) const {
        return float(Get(key)) / Range(key).divisor_;
    }

    /** @brief Give a newly authored emission tint or map a visible starting intensity. */
    void StartEmission(Channel key) {
        if (key == Channel::EMISSION && !Get(Channel::EMISSION_POWER)) {
            Set(Channel::EMISSION_POWER, 100);
        }
    }

    void Set(Channel key, int value) {
        const auto range  = Range(key);
        values_[int(key)] = std::clamp(value, range.low_, range.high_);
    }
};

/** @brief Create a canonical recipe from a validated family and local preset index. */
inline Finish Recipe(FinishKind kind, int preset = 0) {
    using C = Channel;

    struct Sample {
        int color_, rough_, effect_, detail_, ior_ = 150;
    };

    static constexpr Sample kSamples[][4] = {
        {  {0x42454e, 36, 65, 0},
         {0xe6e3dd, 68, 0, 18},
         {0x366494, 20, 12, 50},
         {0xac9d8e, 38, 32, 38}      },
        { {0xf5d29d, 34, 100, 0},
         {0xdde4ed, 12, 100, 0},
         {0xef956d, 42, 100, 68},
         {0x9a9ea6, 65, 92, 0}       },
        {{0xb8ddf9, 13, 94, 120},
         {0xf0f6ff, 3, 100, 120, 161},
         {0xefa449, 19, 80, 40, 154},
         {0xdfe8ef, 63, 72, 120, 147}},
        { {0x75c2bc, 24, 62, 16},
         {0xe7e4df, 30, 51, 23},
         {0x325592, 14, 92, 9},
         {0x39404a, 55, 19, 45}      },
        { {0xe6e1d9, 33, 70, 25},
         {0xedaa52, 26, 83, 45},
         {0xdeacad, 51, 32, 12},
         {0x5bb997, 21, 89, 55}      },
        { {0xc76846, 54, 12, 38},
         {0xebdcc8, 64, 8, 25},
         {0x863f31, 76, 50, 62},
         {0x514845, 87, 35, 47}      }
    };
    const auto& s = kSamples[int(kind)][preset];
    Finish      f{kind, preset};
    f.Set(C::COLOR, s.color_);
    f.Set(C::EMISSION, 0xffffff);
    f.Set(C::ROUGH, s.rough_);
    f.Set(C::IOR, s.ior_);
    f.Set(C::NORMAL, 100);
    f.Set(C::AO, 100);
    f.Set(C::REFLECT, 100);
    f.Set(C::SCALE_U, 100);
    f.Set(C::SCALE_V, 100);
    f.Set(C::GRAIN_SIZE, 10);
    f.Set(C::ABSORPTION, 120);
    f.Set(C::RADIUS, 25);
    f.Set(C::COAT, kind == FinishKind::RESIN ? 21 : 32);
    f.Set(C::COAT_ROUGH, 16);
    switch (kind) {
    case FinishKind::STANDARD:
        f.Set(C::METAL, s.effect_);
        f.Set(C::REFLECT, s.detail_);
        if (preset == 2) {
            f.Set(C::COATED, 1);
            f.Set(C::COAT, 47);
        }
        break;
    case FinishKind::METAL:
        f.Set(C::METAL, s.effect_);
        f.Set(C::ANISOTROPY, s.detail_);
        f.Set(C::DIRECTION, preset == 2 ? 90 : 0);
        break;
    case FinishKind::GLASS:
        f.Set(C::TRANSMISSION, s.effect_);
        f.Set(C::ABSORPTION, s.detail_);
        break;
    case FinishKind::CERAMIC:
        f.Set(C::GLAZE, s.effect_);
        f.Set(C::GLAZE_ROUGH, s.detail_);
        break;
    case FinishKind::RESIN:
        f.Set(C::SCATTER, s.effect_);
        f.Set(C::RADIUS, s.detail_);
        f.Set(C::COATED, 1);
        break;
    case FinishKind::CLAY:
        f.Set(C::GRAIN, s.effect_);
        f.Set(C::POROSITY, s.detail_);
        break;
    default: break;
    }
    return f;
}

/** @brief Copy just the modified recipe on commit. Other types and images remain shared. */
struct FinishBook {
    FinishKind                                                        active_ = FinishKind::METAL;
    std::array<std::shared_ptr<const Finish>, int(FinishKind::COUNT)> choices_{};

    [[nodiscard]] const Finish& Current() const {
        static const auto initial = Recipe(FinishKind::METAL);
        const auto&       item    = choices_[int(active_)];
        return item ? *item : initial;
    }

    void Store(Finish next) {
        if (next == Current()) {
            return;
        }
        active_                = next.kind_;
        choices_[int(active_)] = std::make_shared<const Finish>(std::move(next));
    }

    void Select(FinishKind kind) {
        if (kind != active_) {
            if (!choices_[int(kind)]) {
                Store(Recipe(kind));
            } else {
                active_ = kind;
            }
        }
    }

    bool operator==(const FinishBook&) const = default;
};

/** @brief Reserve one command range per scalar channel. RGB has a dedicated command. */
inline constexpr int kChannelStride = 4096;

/** @brief Pack a scalar edit into the standard window command payload. */
constexpr int FinishEdit(Channel key, int value) {
    return int(key) * kChannelStride + value;
}

/** @brief Decode in exactly the same way during preview and final commit. */
inline bool ApplyFinishEdit(Finish& finish, int payload) {
    if (payload < kChannelStride || payload / kChannelStride >= int(Channel::COUNT)) {
        return false;
    }
    const auto key = static_cast<Channel>(payload / kChannelStride);
    if (key == Channel::EMISSION) {
        return false;
    }
    finish.Set(key, payload % kChannelStride);
    // Older projects keep a non-zero coat strength behind an independent enable bit.
    if (key == Channel::COAT) {
        finish.Set(Channel::COATED, finish.Get(key) > 0);
    }
    return true;
}
}
#endif
