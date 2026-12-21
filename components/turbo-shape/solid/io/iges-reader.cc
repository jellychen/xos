/**
 * @file iges-reader.cc
 * @brief Imports standalone IGES curves and tensor surfaces with checked directory pointers.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "codec.h"

#include <algorithm>
#include <array>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using View = std::string_view;

/**
 * @brief Reads a numeric parameter list, including Fortran double exponents.
 * @param fields Complete parameter record.
 * @param values Reusable numeric workspace.
 * @return True only for a terminated list with no missing values.
 */
bool Parameters(View fields, std::vector<double>& values) {
    values.clear();
    while (!fields.empty()) {
        const auto end = fields.find_first_of(",;");
        if (end == fields.npos || values.size() >= 4 * kMaxControls + 2 * kMaxRecords + 24) {
            return false;
        }
        auto                 token = Trim(fields.substr(0, end));
        const auto           d     = token.find_first_of("dD");
        std::array<char, 64> digits;
        if (d != token.npos) {
            if (token.size() > digits.size()) {
                return false;
            }
            std::copy(token.begin(), token.end(), digits.begin());
            digits[d] = 'E';
            token     = {digits.data(), token.size()};
        }
        double n;
        if (!Number(token, n)) {
            return false;
        }
        values.push_back(n);
        if (fields[end] == ';') {
            return Trim(fields.substr(end + 1)).empty();
        }
        fields.remove_prefix(end + 1);
    }
    return false;
}

/**
 * @brief Reconstructs the homogeneous net and restricts it to the authored native bounds.
 * @param fields Type 126 or 128 numeric fields including the type code.
 * @param result Candidate document.
 * @return True only for valid knot dimensions, weights and parameter bounds.
 */
bool Spline(std::span<const double> fields, Geometry& result) {
    const bool     surface = fields.front() == 128.;
    const unsigned axes    = surface ? 2 : 1;
    const unsigned head    = surface ? 10 : 7;
    if (fields.size() <= head) {
        return false;
    }
    std::size_t                         count  = 1;
    std::size_t                         cursor = head;
    std::array<std::optional<Basis>, 2> basis;
    for (unsigned d = 0; d < axes; ++d) {
        const double top = fields[1 + d], order = fields[1 + axes + d];
        if (top < 1. || top >= kMaxRecords || std::floor(top) != top || order < 1. || order > 16. ||
            std::floor(order) != order) {
            return false;
        }
        const auto n = std::size_t(top) + 1, length = n + std::size_t(order) + 1;
        if (n > kMaxControls / count || length > fields.size() - cursor) {
            return false;
        }
        basis[d] = Basis::Create(unsigned(order), fields.subspan(cursor, length));
        if (!basis[d]) {
            return false;
        }
        count *= n;
        cursor += length;
    }
    for (unsigned i = 1 + axes * 2; i < head; ++i) {
        if (fields[i] != 0. && fields[i] != 1.) {
            return false;
        }
    }
    const auto end = cursor + 4 * count;
    if (fields.size() != end + 2 * axes && (surface || fields.size() != end + 5)) {
        return false;
    }
    std::vector<glm::dvec4> controls;
    controls.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto w  = fields[cursor + i];
        const auto at = cursor + count + 3 * i;
        if (!(w > 0.)) {
            return false;
        }
        controls.emplace_back(fields[at] * w, fields[at + 1] * w, fields[at + 2] * w, w);
    }
    if (!surface) {
        auto curve = Curve::Create(*basis[0], controls);
        if (!curve) {
            return false;
        }
        if (basis[0]->Range() != glm::dvec2(fields[end], fields[end + 1]) ||
            !basis[0]->IsClamped()) {
            curve = curve->Segment(fields[end], fields[end + 1]);
            if (!curve) {
                return false;
            }
        }
        result.curves_.push_back(std::move(*curve));
        return true;
    }
    auto sheet = Surface::Nurbs(Tensor{
        {std::move(*basis[0]), std::move(*basis[1])},
        std::move(controls)
    });
    if (!sheet) {
        return false;
    }
    for (unsigned d = 0; d < 2; ++d) {
        const auto range = glm::dvec2(fields[end + 2 * d], fields[end + 2 * d + 1]);
        if (range != *sheet.Domain().range_[d] ||
            !std::get<Tensor>(*sheet.Form()).basis_[d].IsClamped()) {
            sheet = sheet.Segment(d, range.x, range.y);
            if (!sheet) {
                return false;
            }
        }
    }
    result.surfaces_.push_back(std::move(sheet));
    return true;
}

/**
 * @brief Resolves a line, a planar arc or one supported rational spline.
 * @param fields Parameter values.
 * @param result Candidate geometry.
 * @return Whether the entity was represented exactly.
 */
bool Build(std::span<const double> fields, Geometry& result) {
    if (fields[0] == 126. || fields[0] == 128.) {
        return Spline(fields, result);
    }
    std::optional<Curve> curve;
    if (fields[0] == 110. && fields.size() == 7) {
        curve = Curve::LineChecked(
            {fields[1], fields[2], fields[3]}, {fields[4], fields[5], fields[6]});
    } else if (fields[0] == 100. && fields.size() == 8) {
        const glm::dvec3 center(fields[2], fields[3], fields[1]);
        const glm::dvec3 a(fields[4] - center.x, fields[5] - center.y, 0.);
        const glm::dvec3 b(fields[6] - center.x, fields[7] - center.y, 0.);
        if (std::abs(glm::length(a) - glm::length(b)) > 1.e-10 * glm::length(a)) {
            return false;
        }
        auto angle = std::atan2(a.x * b.y - a.y * b.x, a.x * b.x + a.y * b.y);
        if (angle <= 0.) {
            angle += 2. * std::numbers::pi;
        }
        curve = Curve::Arc(center, a, {0., 0., 1.}, angle);
    }
    if (!curve) {
        return false;
    }
    result.curves_.push_back(std::move(*curve));
    return true;
}
}

/**
 * @brief Checks the section sequence, entity ownership and the complete parameter stream.
 * @param bytes Fixed-column IGES text.
 * @param result Candidate geometry.
 * @return Whole-file status.
 */
ReadStatus ReadIges(View bytes, Geometry& result) {
    constexpr View             order = "SGDPT";
    std::array<std::size_t, 5> counts{};
    std::size_t                section = 0;
    std::vector<View>          directory, lines;
    while (!bytes.empty()) {
        if (bytes.size() < 80) {
            return ReadStatus::INVALID;
        }
        const auto row = bytes.substr(0, 80);
        bytes.remove_prefix(80);
        if (bytes.starts_with('\r')) {
            bytes.remove_prefix(1);
        }
        if (bytes.starts_with('\n')) {
            bytes.remove_prefix(1);
        }
        const auto  part = order.find(row[72]);
        std::size_t number;
        if (part == order.npos || part < section || part > section + 1 ||
            !Number(Trim(row.substr(73)), number) || number != ++counts[part]) {
            return ReadStatus::INVALID;
        }
        section = part;
        if (part == 1 && number == 1 && !row.starts_with("1H,,1H;,") && !row.starts_with(",,")) {
            return ReadStatus::UNSUPPORTED;
        }
        if (part == 2) {
            directory.push_back(row);
        }
        if (part == 3) {
            lines.push_back(row);
        }
        if (part == 4) {
            for (unsigned i = 0; i < 4; ++i) {
                if (row[i * 8] != order[i] || !Number(Trim(row.substr(i * 8 + 1, 7)), number) ||
                    number != counts[i]) {
                    return ReadStatus::INVALID;
                }
            }
        }
    }
    if (!counts[0] || !counts[1] || counts[4] != 1 || directory.size() % 2 ||
        directory.size() > 2 * kMaxRecords) {
        return ReadStatus::INVALID;
    }

    std::string         fields;
    std::vector<double> values;
    std::size_t         used = 0;
    for (std::size_t i = 0; i < directory.size(); i += 2) {
        const auto  a = directory[i], b = directory[i + 1];
        unsigned    type, other;
        std::size_t first, count;
        if (!Number(Trim(a.substr(0, 8)), type) || !Number(Trim(b.substr(0, 8)), other) ||
            type != other || !Number(Trim(a.substr(8, 8)), first) || !first ||
            !Number(Trim(b.substr(24, 8)), count) || !count || first - 1 > lines.size() ||
            count > lines.size() - (first - 1)) {
            return ReadStatus::INVALID;
        }
        const auto transform = Trim(a.substr(48, 8));
        if ((!transform.empty() && transform != "0") ||
            (type != 100 && type != 110 && type != 126 && type != 128)) {
            return ReadStatus::UNSUPPORTED;
        }
        fields.clear();
        for (std::size_t j = first - 1; j < first - 1 + count; ++j) {
            const auto  row = lines[j];
            std::size_t pointer;
            if (!Number(Trim(row.substr(64, 8)), pointer) || pointer != i + 1) {
                return ReadStatus::INVALID;
            }
            fields.append(row.substr(0, 64));
        }
        used += count;
        if (!Parameters(fields, values) || values.front() != type || !Build(values, result)) {
            return ReadStatus::INVALID;
        }
    }
    return used == lines.size() ? ReadStatus::SUCCESS : ReadStatus::INVALID;
}
}

}
