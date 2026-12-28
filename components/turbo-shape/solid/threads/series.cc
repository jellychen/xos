/**
 * @file series.cc
 * @brief Selects sizes in the original order without constructing thread geometry.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "series.h"
#include "catalogue.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Threads {

namespace {
#include "catalogue.inc"

/**
 * @brief Converts one ASCII letter for locale-independent catalogue lookup.
 * @param c Byte of a designation.
 * @return Folded byte.
 */
constexpr char Lower(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
}

/**
 * @brief Compares designations in the order used by the static index.
 * @param a First label.
 * @param b Second label.
 * @return Negative, zero or positive according to byte order.
 */
int Compare(std::string_view a, std::string_view b) noexcept {
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        const int delta =
            static_cast<unsigned char>(Lower(a[i])) - static_cast<unsigned char>(Lower(b[i]));
        if (delta) {
            return delta;
        }
    }
    return (a.size() > b.size()) - (a.size() < b.size());
}
}

/**
 * @brief Lists the thread series in catalogue order.
 * @return Immutable process-lifetime range, including the custom entry.
 */
std::span<const Series> Items() noexcept {
    return kItems;
}

/**
 * @brief Reads one series without allocating.
 * @param item Catalogue identifier.
 * @return Stable descriptor or null for an invalid identifier.
 */
const Series* ItemInfo(Item item) noexcept {
    const auto index = std::size_t(item);
    return index < std::size(kItems) ? &kItems[index] : nullptr;
}

/**
 * @brief Lists the nominal rows of a series.
 * @param item Catalogue identifier.
 * @return Process-lifetime range in the original order.
 */
std::span<const Size> Designations(Item item) noexcept {
    const auto* series = ItemInfo(item);
    return series ? series->sizes_ : std::span<const Size>{};
}

/**
 * @brief Lists sizes for a given material side, expanding BSPT mates.
 * @param item Catalogue identifier.
 * @param side External shaft or internal hole.
 * @return Owned labels in mating order.
 */
std::vector<std::string> DesignationsOn(Item item, Side side) {
    std::vector<std::string> result;
    const auto               rows  = Designations(item);
    const bool               mates = item == Item::BSPT_R && side == Side::INTERNAL;
    result.reserve(rows.size() * (mates ? 2 : 1));
    for (const auto& row : rows) {
        if (mates) {
            const std::string number(row.name_.substr(1));
            result.push_back("Rc" + number);
            result.push_back("Rp" + number);
        } else if (row.sides_ & (side == Side::EXTERNAL ? 1 : 2)) {
            result.emplace_back(row.name_);
        }
    }
    return result;
}

/**
 * @brief Matches a listed major diameter and pitch.
 * @param item Catalogue identifier.
 * @param major Diameter in millimetres.
 * @param pitch Axial pitch in millimetres.
 * @return First label matching both dimensions within the strict 1e-9 mm threshold.
 */
std::optional<std::string_view> SizeOf(Item item, double major, double pitch) noexcept {
    const auto* series = ItemInfo(item);
    if (!series) {
        return {};
    }
    const double k = series->inch_ ? 25.4 : 1.;
    for (const auto& row : series->sizes_) {
        if (std::abs(row.major_ * k - major) < 1.e-9 && std::abs(row.pitch_ * k - pitch) < 1.e-9) {
            return row.name_;
        }
    }
    return {};
}

/**
 * @brief Lists all pitches for a basic diameter.
 * @param item Catalogue identifier.
 * @param major Diameter in millimetres.
 * @return Stable labels in catalogue order.
 */
std::vector<std::string_view> SizesAt(Item item, double major) {
    std::vector<std::string_view> result;
    const auto*                   series = ItemInfo(item);
    if (series) {
        const double k = series->inch_ ? 25.4 : 1.;
        for (const auto& row : series->sizes_) {
            if (std::abs(row.major_ * k - major) < 1.e-9) {
                result.push_back(row.name_);
            }
        }
    }
    return result;
}

/**
 * @brief Finds the largest listed basic diameter.
 * @param item Catalogue identifier.
 * @return Diameter in millimetres or no value for an empty series.
 */
std::optional<double> LargestMajor(Item item) noexcept {
    const auto* series = ItemInfo(item);
    if (!series || series->sizes_.empty()) {
        return {};
    }
    return std::ranges::max_element(series->sizes_, {}, &Size::major_)->major_ *
           (series->inch_ ? 25.4 : 1.);
}

namespace Detail {
/**
 * @brief Looks up a canonical label using ASCII case folding.
 * @param name Trimmed designation.
 * @param item Receives the owning series on success.
 * @return Borrowed size or null.
 */
const Size* Lookup(std::string_view name, Item& item) noexcept {
    const auto it =
        std::lower_bound(std::begin(kByName), std::end(kByName), name, [](auto id, auto key) {
            return Compare(kSizes[id].name_, key) < 0;
        });
    if (it == std::end(kByName) || Compare(kSizes[*it].name_, name) != 0) {
        return nullptr;
    }
    const auto* row   = &kSizes[*it];
    const auto  owner = std::upper_bound(
        std::begin(kItems), std::end(kItems), row, [](auto p, const Series& series) {
            return p < series.sizes_.data();
        });
    item = std::prev(owner)->item_;
    return row;
}

/**
 * @brief Reads the additional standard dimensions of one nominal row.
 * @param size Listed row.
 * @return Native supplemental dimensions, zero for absent columns.
 */
std::array<double, 5> Extra(const Size& size) noexcept {
    if (!size.detail_ || size.detail_ > std::size(kExtra)) {
        return {};
    }
    return kExtra[size.detail_ - 1];
}
}

}
