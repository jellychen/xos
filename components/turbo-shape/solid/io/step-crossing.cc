/**
 * @file step-crossing.cc
 * @brief Validates a single STEP crossing and records correspondence samples.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "step-crossing.h"
#include "geometry.h"
#include "solid/query/body-query.h"

namespace XOS::TS::Solid {

/**
 * @brief Encodes one UTF-8 label as a quoted STEP Part 21 string.
 * @param text Unicode input with optional ASCII controls.
 * @return Quoted literal or an empty string for malformed UTF-8.
 */
std::string StepString(std::string_view text) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string    result;
    result.reserve(text.size() + 2);
    result.push_back('\'');
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        if (first < 128) {
            if (first < 32 || first == 127) {
                continue;
            }
            if (first == '\'' || first == '\\') {
                result.push_back(char(first));
            }
            result.push_back(char(first));
            continue;
        }
        if (first < 0xc2 || first > 0xf4) {
            return {};
        }
        const unsigned extra = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        if (text.size() - i < extra) {
            return {};
        }
        unsigned value = first & (0x3fU >> extra);
        for (unsigned j = 0; j < extra; ++j) {
            const auto byte = static_cast<unsigned char>(text[i++]);
            if ((byte & 0xc0) != 0x80) {
                return {};
            }
            value = (value << 6) | (byte & 0x3f);
        }
        if ((extra == 2 && value < 0x800) || (extra == 3 && value < 0x10000) ||
            (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff) {
            return {};
        }
        const bool wide = value > 0xffff;
        result += wide ? "\\X4\\" : "\\X2\\";
        for (int shift = wide ? 28 : 12; shift >= 0; shift -= 4) {
            result.push_back(hex[(value >> shift) & 15]);
        }
        result += "\\X0\\";
    }
    result.push_back('\'');
    return result;
}

/**
 * @brief Writes exactly one validated body in memory.
 * @param body Source solid.
 * @return Complete STEP file or no value on unsupported geometry.
 */
std::optional<std::string> StepCrossing::Write(const Body& body) {
    std::string bytes;
    if (!body || !SaveGeometry(body, GeometryFormat::STEP, bytes)) {
        return {};
    }
    return bytes;
}

/**
 * @brief Accepts one complete solid with a single identity placement.
 * @param step Complete STEP file in memory.
 * @return Checked body or an empty snapshot on failure.
 */
Body StepCrossing::Read(std::string_view step) {
    auto data = LoadGeometry(step, GeometryFormat::STEP);
    if (!data || data.bodies_.size() != 1 || !data.circular_sheets_.empty() ||
        !data.curves_.empty() || !data.surfaces_.empty()) {
        return {};
    }
    if (!data.assembly_.parts_.empty()) {
        const auto placed = data.Instances();
        if (placed.size() != 1 || placed.front().transform_ != glm::dmat4(1.)) {
            return {};
        }
    }
    auto& body = data.bodies_.front();
    if (!body || !body.Check()) {
        return {};
    }
    return std::move(body);
}

/**
 * @brief Collects one internal point per face and the parameter midpoint of each edge.
 * @param body Source solid.
 * @return Ordered marks or no value if any entity lacks a sample.
 */
std::optional<RecordMarks> StepCrossing::Marks(const Body& body) {
    if (!body) {
        return {};
    }
    const auto&     shell = body.Shell();
    const BodyQuery query(body);
    RecordMarks     result;
    result.faces_.reserve(shell.faces_.size());
    result.edges_.reserve(shell.edges_.size());
    for (std::size_t i = 0; i < shell.faces_.size(); ++i) {
        const auto p = query.FaceInternalPoint(i);
        if (!p) {
            return {};
        }
        result.faces_.push_back(*p);
    }
    for (std::size_t i = 0; i < shell.edges_.size(); ++i) {
        const auto p = shell.EdgePoint(i, .5);
        if (!p) {
            return {};
        }
        result.edges_.push_back(*p);
    }
    return result;
}
}
