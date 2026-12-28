/**
 * @file specification.cc
 * @brief Parses nominal callouts and decimal custom profiles.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "specification.h"

#include "catalogue.h"
#include "dimensions.h"
#include "inch.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Threads {

namespace {
/**
 * @brief Strips ASCII padding without taking ownership.
 * @param s Input label.
 * @return Trimmed view.
 */
std::string_view Trim(std::string_view s) noexcept {
    constexpr std::string_view blank = " \t\r\n\v\f";
    const auto                 start = s.find_first_not_of(blank);
    if (start == s.npos) {
        return {};
    }
    return s.substr(start, s.find_last_not_of(blank) - start + 1);
}

/**
 * @brief Parses a positive decimal with no more than six significant fractional digits.
 * @param s Numeric token after separator normalization.
 * @return Length in millimetres or angle in degrees.
 */
double Decimal(std::string_view s) noexcept {
    s = Trim(s);
    if (s.starts_with('+')) {
        s.remove_prefix(1);
    }
    std::uint64_t value = 0, scale = 1;
    bool          point = false;
    for (char c : s) {
        if ((c == '.' || c == ',') && !point) {
            point = true;
            continue;
        }
        if (c < '0' || c > '9') {
            return 0.;
        }
        if (point && scale == 1000000) {
            if (c != '0') {
                return 0.;
            }
            continue;
        }
        value = value * 10 + unsigned(c - '0');
        if (point) {
            scale *= 10;
        }
        if (value > 10000 * scale) {
            return 0.;
        }
    }
    return double(value) / double(scale);
}

/**
 * @brief Formats a positive length rounded to millionths, without locale effects.
 * @param value Length or angle in its display unit.
 * @return Decimal text without trailing zeros.
 */
std::string Label(double value) {
    const auto count = std::uint64_t(std::round(value * 1.e6));
    auto       out   = std::to_string(count / 1000000);
    if (const auto rest = count % 1000000) {
        out += '.';
        out += std::to_string(1000000 + rest).substr(1);
        while (out.back() == '0') {
            out.pop_back();
        }
    }
    return out;
}

/**
 * @brief Reads an explicit metric diameter and pitch or a custom tooth definition.
 * @param text Lowercase normalized designation.
 * @return Resolved dimensions or no value on invalid syntax.
 */
std::optional<Specification> Numeric(std::string_view text) {
    const bool custom = text.starts_with("custom");
    if (custom) {
        text = Trim(text.substr(6));
    }
    const auto pos = text.find_first_not_of("abcdefghijklmnopqrstuvwxyz");
    if (pos == text.npos) {
        return {};
    }
    const auto token = text.substr(0, pos);
    text.remove_prefix(pos);
    const auto first = text.find('x');
    if (first == text.npos) {
        return {};
    }
    const auto d = Decimal(text.substr(0, first));
    text.remove_prefix(first + 1);
    const auto last = text.find('x');
    const auto p    = Decimal(text.substr(0, last));
    if (!(d > 0. && p > 0. && p <= d)) {
        return {};
    }
    if (custom) {
        constexpr std::array<std::string_view, 6> tokens{"", "tr", "acme", "s", "butt", "square"};
        const auto                                it = std::ranges::find(tokens, token);
        if (it == tokens.end() || (token.empty() != (last != text.npos))) {
            return {};
        }
        const auto form  = Custom(it - tokens.begin());
        const auto angle = token.empty() ? Decimal(text.substr(last + 1)) : 60.;
        const auto name  = CustomDesignation(form, d, p, angle);
        if (!name) {
            return {};
        }
        return Detail::Resolve(Item::CUSTOM, {*name, d, p}, form, angle, false);
    }
    if (last != text.npos) {
        return {};
    }
    Item item;
    if (token == "m") {
        item = Item::ISO_METRIC_FINE;
    } else if (token == "mj") {
        item = Item::MJ;
    } else if (token == "tr") {
        item = Item::TRAPEZOIDAL;
    } else if (token == "s") {
        item = Item::BUTTRESS_METRIC;
    } else {
        return {};
    }
    if (token == "m") {
        if (const auto coarse = SizeOf(Item::ISO_METRIC_COARSE, d, p)) {
            return Find(*coarse);
        }
    }
    const auto name = WriteSize(item, d, p);
    if (!name) {
        return {};
    }
    if (const auto* row = Detail::Lookup(*name, item)) {
        return Detail::Resolve(item, *row, {}, 0., true);
    }
    return Detail::Resolve(item, {*name, d, p}, {}, 0., false);
}

/**
 * @brief Reads the number of thread starts from a metric lead and pitch.
 * @param text Whitespace-free metric designation, rewritten with the pitch alone.
 * @return Number of starts or zero for an invalid lead.
 */
int Starts(std::string& text) {
    const auto cross = text.find('x');
    if (cross == text.npos) {
        return 1;
    }
    std::string_view tail   = std::string_view(text).substr(cross + 1);
    const bool       metric = text.starts_with("m");
    const bool       plan   = text.starts_with("tr") || text.starts_with("s");
    const auto       sep    = metric ? tail.find('p', 2) : tail.find("(p");
    if (metric && tail.starts_with("ph") && sep != tail.npos) {
        tail.remove_prefix(2);
    } else if (plan && sep != tail.npos && tail.ends_with(")")) {
        tail.remove_suffix(1);
    } else {
        return 1;
    }
    auto       lead  = Decimal(tail.substr(0, metric ? sep - 2 : sep));
    auto       pitch = tail.substr(metric ? sep - 1 : sep + 2);
    const auto a = std::llround(lead * 1.e6), b = std::llround(Decimal(pitch) * 1.e6);
    if (!b || !a || a % b || a / b > 8) {
        return 0;
    }
    text.replace(cross + 1, text.npos, std::string(pitch));
    return int(a / b);
}

/**
 * @brief Checks the written grade without silently changing its case.
 * @param item Resolved series.
 * @param label Written suffix, normalized for inch series.
 * @return True when the suffix belongs to the designation grammar.
 */
bool Suffix(Item item, std::string& label) {
    if (label.empty()) {
        return true;
    }
    if (item == Item::ISO_METRIC_COARSE || item == Item::ISO_METRIC_FINE ||
        item == Item::CAMERA_FILTER || item == Item::MJ) {
        if (label.size() != 2 && label.size() != 4) {
            return false;
        }
        const auto a = label[0], b = label.size() == 2 ? a : label[2], c = label[1];
        if (label.size() == 4 && (label[3] != c || a == b)) {
            return false;
        }
        if (c == 'H' || c == 'G') {
            return a >= '4' && a <= '8' && b >= '4' && b <= '8';
        }
        return c >= 'e' && c <= 'h' && a >= '3' && a <= '9' && (b == '4' || b == '6' || b == '8');
    }
    for (auto& c : label) {
        if (c >= 'a' && c <= 'z') {
            c = char(c - 32);
        }
    }
    if (item == Item::BSPP_G) {
        return label == "A" || label == "B";
    }
    if (label.size() != 2 || label[0] < '0' || label[0] > '9') {
        return false;
    }
    if (item == Item::ACME || item == Item::STUB_ACME) {
        return label[1] == 'G' || label[1] == 'C';
    }
    if (label[1] != 'A' && label[1] != 'B') {
        return false;
    }
    if (item == Item::BUTTRESS_INCH) {
        label.resize(1);
        return true;
    }
    return item >= Item::UNC && item <= Item::UNS && label[0] >= '1' && label[0] <= '3';
}

/**
 * @brief Parses an unadorned catalogue size, including a mating pipe designation.
 * @param base Normalized label without grade or handedness.
 * @return Resolved size.
 */
std::optional<Specification> Base(std::string_view base) {
    const bool  mate = base.starts_with("rc ") || base.starts_with("rp ");
    std::string external;
    if (mate) {
        external = "R" + std::string(base.substr(2));
    }
    Item item{};
    if (auto* row = Detail::Lookup(mate ? std::string_view(external) : base, item)) {
        auto size = *row;
        if (mate) {
            external.insert(1, 1, base[1]);
            size.name_ = external;
        }
        return Detail::Resolve(item, size, {}, 0., !mate);
    }
    if (auto inch = Detail::InchCallout(base)) {
        return inch;
    }
    return Numeric(base);
}
}

/**
 * @brief Reads a listed designation or a supported numeric thread callout.
 * @param name Designation with optional class, lead and left-hand suffix.
 * @return Resolved dimensions or no value on refusal.
 */
std::optional<Specification> Find(std::string_view name) {
    name = Trim(name);
    if (name.empty() || name.size() > 192) {
        return {};
    }
    std::string text;
    text.reserve(name.size());
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (name.substr(i).starts_with("×")) {
            text += 'x';
            ++i;
        } else if (name.substr(i).starts_with("–")) {
            text += '-';
            i += 2;
        } else {
            text += name[i];
        }
    }
    if (text.size() > 64) {
        return {};
    }
    auto folded = text;
    for (auto& c : folded) {
        if (c >= 'A' && c <= 'Z') {
            c = char(c + 32);
        }
    }
    const bool left = folded.ends_with("lh");
    if (left) {
        folded.resize(folded.size() - 2);
        while (!folded.empty() && (folded.back() == '-' || folded.back() == ' ')) {
            folded.pop_back();
        }
    }
    Item item{};
    if (auto* row = Detail::Lookup(folded, item)) {
        auto result = Detail::Resolve(item, *row, {}, 0., true);
        if (result) {
            result->left_hand_ = left;
        }
        return result;
    }
    std::string label;
    if (auto at = folded.rfind('-'); at != folded.npos) {
        const auto tail = Trim(std::string_view(text).substr(at + 1, folded.size() - at - 1));
        if ((tail.size() == 2 || tail.size() == 4) && tail[0] >= '0' && tail[0] <= '9' &&
            ((tail[1] >= 'a' && tail[1] <= 'z') || (tail[1] >= 'A' && tail[1] <= 'Z'))) {
            label = tail;
            folded.resize(at);
        }
    }
    const bool metric =
        folded.starts_with('m') || folded.starts_with("tr") ||
        (folded.starts_with('s') && !folded.starts_with("square") && !folded.starts_with("sti"));
    int starts = 1;
    if (metric) {
        std::erase_if(folded, [](char c) { return c == ' ' || c == '\t'; });
        starts = Starts(folded);
        if (!starts) {
            return {};
        }
    }
    if (folded.starts_with("bspp")) {
        folded.replace(0, 4, "g");
    }
    if (folded.starts_with("bspt")) {
        folded.replace(0, 4, "r");
    }
    if (folded.starts_with("g") || folded.starts_with("r")) {
        if (folded.starts_with("g") && (folded.ends_with('a') || folded.ends_with('b'))) {
            label = folded.back();
            folded.pop_back();
        }
        const std::size_t pos = folded.starts_with("rc") || folded.starts_with("rp") ? 2 : 1;
        if (folded.size() > pos && folded[pos] >= '0' && folded[pos] <= '9') {
            folded.insert(pos, 1, ' ');
        }
    }
    auto t = Base(Trim(folded));
    if (!t || !Suffix(t->item_, label)) {
        return {};
    }
    t->left_hand_ = left;
    t->starts_    = std::uint8_t(starts);
    t->class_     = std::move(label);
    return t;
}

/**
 * @brief Checks and formats one custom size to six decimal places.
 * @param profile Basic form.
 * @param major Diameter in millimetres.
 * @param pitch Pitch in millimetres.
 * @param angle Included V angle in degrees, ignored for other forms.
 * @return Canonical designation or no value on an invalid dimension.
 */
std::optional<std::string>
CustomDesignation(Custom profile, double major, double pitch, double angle) {
    if (!(major > 0. && major <= 10000. && pitch > 0. && pitch <= major) ||
        profile > Custom::SQUARE) {
        return {};
    }
    const auto d = std::round(major * 1.e6) / 1.e6, p = std::round(pitch * 1.e6) / 1.e6;
    if (profile == Custom::V) {
        angle = std::round(angle * 1.e6) / 1.e6;
        if (!(angle >= 20. && angle <= 90.)) {
            return {};
        }
    }
    if (d <= 0. || p <= 0. || p > d ||
        !Detail::Resolve(Item::CUSTOM, {"", d, p}, profile, angle, false)) {
        return {};
    }
    constexpr std::array<std::string_view, 6> tokens{"", "Tr", "Acme", "S", "Butt", "Square"};
    auto out = "Custom " + std::string(tokens[std::size_t(profile)]) + Label(d) + "x" + Label(p);
    if (profile == Custom::V) {
        out += "x" + Label(angle);
    }
    return out;
}

/**
 * @brief Resolves a listed size first, then applies supported special sizing rules.
 * @param item Requested series.
 * @param major Diameter in millimetres.
 * @param pitch Pitch in millimetres.
 * @return Canonical label or no value for an unsupported combination.
 */
std::optional<std::string> WriteSize(Item item, double major, double pitch) {
    if (const auto label = SizeOf(item, major, pitch)) {
        return std::string(*label);
    }
    if (!(major > 0. && major <= 10000. && pitch > 0. && pitch <= major)) {
        return {};
    }
    if (item == Item::UNS || item == Item::ACME || item == Item::STUB_ACME ||
        item == Item::BUTTRESS_INCH) {
        return Detail::InchLabel(item, major, pitch);
    }
    std::string prefix;
    switch (item) {
    case Item::ISO_METRIC_COARSE:
    case Item::ISO_METRIC_FINE:   prefix = "M"; break;
    case Item::MJ:                prefix = "MJ"; break;
    case Item::BUTTRESS_METRIC:   prefix = "S"; break;
    case Item::TRAPEZOIDAL:       prefix = "Tr "; break;
    default:                      return {};
    }
    const auto d = std::round(major * 1.e6) / 1.e6, p = std::round(pitch * 1.e6) / 1.e6;
    if (std::abs(major - d) > 1.e-9 || std::abs(pitch - p) > 1.e-9) {
        return {};
    }
    if (item == Item::TRAPEZOIDAL) {
        constexpr std::array<double, 22> pitches{1.5, 2,  3,  4,  5,  6,  7,  8,  9,  10, 12,
                                                 14,  16, 18, 20, 22, 24, 28, 32, 36, 40, 44};
        if (!std::ranges::binary_search(pitches, p)) {
            return {};
        }
    }
    if (!Detail::Resolve(item, {"", d, p}, {}, 0., false)) {
        return {};
    }
    return prefix + Label(d) + "x" + Label(p);
}

/**
 * @brief Appends a class and handedness to a resolved thread name.
 * @param name Basic designation.
 * @param tolerance Optional class text of at most 64 bytes.
 * @param left Append the left-hand suffix.
 * @return Formatted callout or no value on a bad base or class length.
 */
std::optional<std::string>
Spell(std::string_view name, std::optional<std::string_view> tolerance, bool left) {
    if (tolerance && tolerance->size() > 64) {
        return {};
    }
    auto t = Find(name);
    if (!t) {
        return {};
    }
    auto& out = t->name_;
    if (tolerance) {
        out += '-';
        out += *tolerance;
    }
    if (left) {
        out += "-LH";
    }
    return std::move(out);
}

}
