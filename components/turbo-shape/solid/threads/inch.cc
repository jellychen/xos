/**
 * @file inch.cc
 * @brief Reads and formats special-size screws with integral decimal units.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "inch.h"

#include "catalogue.h"
#include "dimensions.h"
#include "tolerance.h"

#include <charconv>
#include <cmath>
#include <numeric>

namespace XOS::TS::Solid::Threads::Detail {

namespace {
/**
 * @brief Parses a complete unsigned field.
 * @param s Decimal digits.
 * @return Integer or a negative sentinel.
 */
int Number(std::string_view s) noexcept {
    if (s.empty() || s.size() > 8 || s.front() == '-') {
        return -1;
    }
    int  n = 0;
    auto r = std::from_chars(s.data(), s.data() + s.size(), n);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size() ? n : -1;
}

/**
 * @brief Converts an inch dimension or TPI to integer units.
 * @param text Number, gauge or mixed fraction.
 * @param size Select diameter ten-thousandths instead of hundredths of a turn.
 * @return Integer measure, zero for malformed fields.
 */
int Units(std::string_view text, bool size) noexcept {
    const int scale = size ? 10000 : 100;
    if (size && text.starts_with("#")) {
        int n = Number(text.substr(1));
        return n >= 0 && n <= 12 ? 600 + 130 * n : 0;
    }
    if (auto slash = text.find('/'); slash != text.npos) {
        auto split = text.find_last_of(" -", slash);
        auto whole = split == text.npos ? 0 : Number(text.substr(0, split));
        auto a     = Number(text.substr(split + 1, slash - (split + 1))),
             b     = Number(text.substr(slash + 1));
        if (whole < 0 || whole > 1000 || a < 0 || b <= 0 || a >= b || (size ? 16 : 4) % b) {
            return 0;
        }
        return whole * scale + a * scale / b;
    }
    auto point = text.find('.');
    int  major = point == 0 ? 0 : Number(text.substr(0, point));
    if (major < 0 || major > 1000) {
        return 0;
    }
    if (point == text.npos) {
        return major * scale;
    }
    auto digits = text.substr(point + 1);
    while (digits.ends_with("0")) {
        digits.remove_suffix(1);
    }
    int fraction = 0, base = scale;
    for (auto c : digits) {
        base /= 10;
        if (!base || c < '0' || c > '9') {
            return 0;
        }
        fraction += (c - '0') * base;
    }
    return major * scale + fraction;
}

/**
 * @brief Writes a gauge number, reduced sixteenth or decimal diameter.
 * @param item Requested family.
 * @param value Diameter in ten-thousandths of an inch.
 * @return Canonical diameter field.
 */
std::string Diameter(Item item, int value) {
    if (item == Item::UNS && value >= 600 && value <= 2160 && (value - 600) % 130 == 0) {
        return "#" + std::to_string((value - 600) / 130);
    }
    const auto whole = std::to_string(value / 10000);
    const int  part  = value % 10000;
    if (!part) {
        return whole;
    }
    if (part % 625 == 0) {
        const int  g    = std::gcd(part, 10000);
        const auto head = value < 10000 ? "" : whole + (item == Item::BUTTRESS_INCH ? "-" : " ");
        return head + std::to_string(part / g) + "/" + std::to_string(10000 / g);
    }
    auto digits = std::to_string(10000 + part).substr(1);
    if (item != Item::ACME && item != Item::STUB_ACME && part % 10 == 0) {
        digits.pop_back();
    }
    return whole + "." + digits;
}

/**
 * @brief Builds a special size after validating the native grid.
 * @param item Native family.
 * @param size Diameter in ten-thousandths.
 * @param turns Threads per inch in hundredths.
 * @return Resolved off-list form.
 */
std::optional<Specification> Special(Item item, int size, int turns) {
    if (turns <= 0 || turns > 100000 || size <= 0 || size > 10000000) {
        return {};
    }
    std::string suffix;
    switch (item) {
    case Item::ACME:
    case Item::STUB_ACME:
        if (size > 1000000) {
            return {};
        }
        suffix = item == Item::ACME ? " ACME" : " Stub ACME";
        break;
    case Item::UNS:           suffix = " UNS"; break;
    case Item::BUTTRESS_INCH: suffix = " BUTT"; break;
    default:                  return {};
    }
    auto label = Diameter(item, size) + "-" + std::to_string(turns / 100);
    if (turns % 100 == 50) {
        label += " 1/2";
    } else if (turns % 100) {
        label += "." + std::to_string(100 + turns % 100).substr(1);
        if (label.back() == '0') {
            label.pop_back();
        }
    }
    label += suffix;
    return Resolve(item, {label, size / 10000., 1. / (turns / 100.)}, {}, 0., false);
}
}

/**
 * @brief Reads a fractional or decimal inch callout with a series symbol.
 * @param text Lowercase callout without handedness or class.
 * @return Canonical specification or no matching size.
 */
std::optional<Specification> InchCallout(std::string_view text) {
    Item item;
    if (text.ends_with(" stub acme")) {
        item = Item::STUB_ACME;
        text.remove_suffix(10);
    } else if (text.ends_with(" acme")) {
        item = Item::ACME;
        text.remove_suffix(5);
    } else if (text.ends_with(" butt")) {
        item = Item::BUTTRESS_INCH;
        text.remove_suffix(5);
    } else if (text.ends_with(" uns")) {
        item = Item::UNS;
        text.remove_suffix(4);
    } else if (text.ends_with(" un")) {
        item = Item::UNS;
        text.remove_suffix(3);
    } else if (text.ends_with(" unc")) {
        item = Item::UNC;
        text.remove_suffix(4);
    } else if (text.ends_with(" unf")) {
        item = Item::UNF;
        text.remove_suffix(4);
    } else if (text.ends_with(" unef")) {
        item = Item::UNEF;
        text.remove_suffix(5);
    } else {
        return {};
    }
    auto sep = text.rfind('-');
    if (sep == text.npos) {
        return {};
    }
    if (auto tail = text.substr(sep + 1);
        tail.find('/') != tail.npos && tail.find(' ') == tail.npos && sep > 0) {
        sep = text.rfind('-', sep - 1);
        if (sep == text.npos) {
            return {};
        }
    }
    const auto size = Units(text.substr(0, sep), true), turns = Units(text.substr(sep + 1), false);
    if (size <= 0 || turns <= 0) {
        return {};
    }
    const auto listed = [&](Item choice) -> std::optional<Specification> {
        auto name = SizeOf(choice, size / 10000. * 25.4, 1. / (turns / 100.) * 25.4);
        if (!name) {
            return {};
        }
        auto* row = Lookup(*name, choice);
        return row ? Resolve(choice, *row, {}, 0., true) : std::nullopt;
    };
    if (item == Item::UNS) {
        for (auto choice : {Item::UNC, Item::UNF, Item::UNEF, Item::UN_CONSTANT_PITCH, Item::UNS}) {
            if (auto t = listed(choice)) {
                return t;
            }
        }
    } else if (auto t = listed(item)) {
        return t;
    }
    auto t = Special(item, size, turns);
    if (t && item == Item::BUTTRESS_INCH && turns % 100 == 50 &&
        HandbookButtress(size / 10000., turns / 100.)) {
        auto pos = t->name_.find(" 1/2 BUTT");
        if (pos != std::string::npos) {
            t->name_.replace(pos, 4, ".5");
        }
    }
    return t;
}

/**
 * @brief Formats an unlisted inch size on the standard precision grid.
 * @param item Selected inch series.
 * @param major Major diameter in millimetres.
 * @param pitch Pitch in millimetres.
 * @return Standard label for a valid size.
 */
std::optional<std::string> InchLabel(Item item, double major, double pitch) {
    const double d = major / 25.4, n = 25.4 / pitch;
    const double size = std::round(d * 10000.), turns = std::round(n * 100.);
    if (!(size >= 1. && size <= 10000000. && turns >= 1. && turns <= 100000. &&
          std::abs(size / 10000. - d) <= 1.e-6 && std::abs(turns / 100. - n) <= 1.e-6)) {
        return {};
    }
    if (auto t = Special(item, int(size), int(turns))) {
        return std::move(t->name_);
    }
    return {};
}

}
