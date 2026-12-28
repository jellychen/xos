/**
 * @file diagnostic.cc
 * @brief Validate numeric message formats and record branch-local device events.
 */

#include "diagnostic.h"

#include "float16-access.h"
#include "float16.h"
#include "float64-access.h"
#include "float64.h"
#include "index.h"
#include "linear-access.h"
#include "linear.h"
#include "../ir/recording.h"

#include <array>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

/**
 * @brief Trigger a debugger breakpoint when the current lane reaches this instruction.
 * @warning Executing the instruction without a debugger may terminate the process.
 * @throws std::logic_error Outside a recording. Unsupported devices reject compilation.
 */
void Breakpoint() {
    Detail::Recording::Current().Append(Op::BREAKPOINT, "void", {}, 0);
}

namespace {

/**
 * @brief Limit field padding and precision before calling a host formatter.
 * @param format Complete format string.
 * @param cursor Offset of the first digit, advanced past the field.
 * @throws std::invalid_argument For fields above 128.
 */
void Field(std::string_view format, std::size_t& cursor) {
    unsigned value = 0;
    while (cursor < format.size() && format[cursor] >= '0' && format[cursor] <= '9') {
        value = value * 10 + unsigned(format[cursor++] - '0');
        if (value > 128) {
            throw std::invalid_argument("Diagnostic field width or precision exceeds 128");
        }
    }
}

/**
 * @brief Parse one conversion without accepting pointers, dynamic widths or length modifiers.
 * @param format Original format.
 * @param cursor Offset after the percent sign, advanced past the conversion.
 * @return Conversion character.
 * @throws std::invalid_argument For invalid or unsupported conversions.
 */
char Conversion(std::string_view format, std::size_t& cursor) {
    constexpr std::string_view kFlags = "-+ #0";
    constexpr std::string_view kCodes = "diuoxXcfFeEgGaAs";
    const auto                 begin  = cursor;
    while (cursor < format.size() && kFlags.find(format[cursor]) != std::string_view::npos) {
        ++cursor;
    }
    const auto flags = format.substr(begin, cursor - begin);
    Field(format, cursor);
    const bool precision = cursor < format.size() && format[cursor] == '.';
    if (precision) {
        ++cursor;
        Field(format, cursor);
    }
    if (cursor == format.size() || kCodes.find(format[cursor]) == std::string_view::npos ||
        cursor - begin > 32) {
        throw std::invalid_argument("Unsupported diagnostic conversion");
    }
    const auto code = format[cursor++];
    const auto has  = [&](std::string_view codes) {
        return codes.find(code) != std::string_view::npos;
    };
    if ((code == 's' && cursor != begin + 1) ||
        (code == 'c' && (precision || flags.find_first_not_of('-') != std::string_view::npos)) ||
        (has("diu") && flags.find('#') != std::string_view::npos) ||
        (has("uoxX") && flags.find_first_of("+ ") != std::string_view::npos)) {
        throw std::invalid_argument("Invalid diagnostic conversion flags");
    }
    return code;
}

/**
 * @brief Append one floating conversion to a device record.
 * @param site Host metadata under construction.
 * @param words Payload in low-word-first order.
 * @param value Scalar snapshot in the current scope.
 * @param format Checked conversion, with no literal text.
 * @param component Narrow shaped components to binary32 as in Warp print.
 * @throws std::logic_error For an invalid scalar or recording.
 */
void FloatingField(
    Detail::Diagnostic& site,
    std::vector<Value>& words,
    Value               value,
    std::string_view    format,
    bool                component) {
    /*
     * Scalar doubles retain both words. Warp explicitly casts vector,
     * quaternion and matrix elements to float for display.
     */
    const bool wide = Detail::IsFloat64(value);
    if (wide && !component) {
        const auto parts = Bits64(value);
        words.insert(words.end(), parts.begin(), parts.end());
    } else {
        if (wide || Detail::IsFloat16(value)) {
            value = Float(value);
        } else if (
            Detail::Recording::Current().IsObject(value) ||
            Detail::Recording::Current().Resolve(value).type_ != "f32") {
            throw std::invalid_argument("Expected a floating diagnostic operand");
        }
        words.push_back(AsUInt(value));
    }
    site.fields_.push_back({std::string(format), wide && !component});
    site.text_.emplace_back();
}

/**
 * @brief Add the typed output of Warp print to a single diagnostic site.
 * @param site Format metadata including preceding literal text.
 * @param words Device payload, extended in row-major order.
 * @param value Scalar, vector, quaternion or matrix snapshot.
 * @throws std::logic_error For nonfloating operands, unsupported shapes or invalid scopes.
 */
void Display(Detail::Diagnostic& site, std::vector<Value>& words, Value value) {
    if (!Detail::IsLinear(value)) {
        FloatingField(site, words, value, "%g", false);
        site.text_.back() += '\n';
        return;
    }
    const auto data = Detail::ReadLinear(value);
    if (data->kind_ == Detail::LinearKind::TRANSFORM) {
        throw std::invalid_argument("Expected floating vector, quaternion or matrix");
    }

    /*
     * Plain vectors and each matrix row have a trailing space. Quaternions
     * omit it. Keep all components in one reservation even for 6x6 matrices.
     */
    const auto width = data->columns_ ? data->columns_ : data->rows_;
    for (std::size_t i = 0; i < data->elements_.size(); ++i) {
        FloatingField(site, words, data->elements_[i], "%g", true);
        const bool end = (i + 1) % width == 0;
        if (!end || data->kind_ != Detail::LinearKind::QUATERNION) {
            site.text_.back() += ' ';
        }
        if (end) {
            site.text_.back() += '\n';
        }
    }
}

/**
 * @brief Check a floating comparison and supply the default in its precision.
 * @param model First scalar component determining the expected format.
 * @param tolerance Optional scalar tolerance in the same format.
 * @return A validated absolute tolerance.
 * @throws std::logic_error For incompatible operand types or invalid scope.
 */
Value Limit(Value model, std::optional<Value> tolerance) {
    /*
     * Validate the coefficient type even when the value never exceeds
     * the threshold. No conditional device scope has been opened yet.
     */
    const auto wide = Detail::IsFloat64(model);
    if (wide) {
        if (tolerance) {
            (void)Bits64(*tolerance);
        }
    } else if (Detail::IsFloat16(model)) {
        if (tolerance) {
            Detail::CheckFloat16(model, *tolerance);
        }
    } else {
        const auto& graph = Detail::Recording::Current();
        const auto  valid = [&](Value v) {
            return !graph.IsObject(v) && graph.Resolve(v).type_ == "f32";
        };
        if (!valid(model) || (tolerance && !valid(*tolerance))) {
            throw std::invalid_argument("Expected matching floating operands and tolerance");
        }
    }
    if (tolerance) {
        return *tolerance;
    }
    return wide ? Float64(1e-6) : Detail::FloatLike(model, 1e-6f);
}

}  // namespace

/**
 * @brief Format scalar operands when the device batch returns.
 * @param format Checked C-style numeric conversions and literal text.
 * @param arguments Matching floating or unsigned values in format order.
 * @throws std::logic_error For unsupported or mismatched conversions.
 */
void Printf(std::string_view format, std::span<const Value> arguments) {
    if (arguments.size() > 32) {
        throw std::invalid_argument(
            "the maximum number of variadic arguments that can be passed to \x60printf\x60 is 32");
    }
    auto&              recording = Detail::Recording::Current();
    Detail::Diagnostic site;
    std::vector<Value> words;
    std::size_t        arg = 0;

    /*
     * Keep literals and conversions separate. Strings are known while
     * recording and consume no device storage. Nested percent signs in
     * string arguments are never interpreted a second time.
     */
    for (std::size_t i = 0; i < format.size();) {
        const auto start = i;
        if (format[i++] != '%') {
            site.text_.back() += format[start];
            continue;
        }
        if (i < format.size() && format[i] == '%') {
            ++i;
            site.text_.back() += '%';
            continue;
        }
        const auto code = Conversion(format, i);
        if (arg == arguments.size()) {
            throw std::invalid_argument("Missing diagnostic argument");
        }
        const auto value = arguments[arg++];
        if (code == 's') {
            site.text_.back() += recording.Recall<std::string>(value);
            continue;
        }
        const auto field = format.substr(start, i - start);
        if (std::string_view("fFeEgGaA").find(code) != std::string_view::npos) {
            FloatingField(site, words, value, field, false);
            continue;
        }
        const auto type = recording.Resolve(value).type_;
        if (!recording.IsObject(value) && type == "u32") {
            words.push_back(value);
        } else if (!recording.IsObject(value) && type == "bool") {
            words.push_back(Select(value, UInt(1), UInt(0)));
        } else {
            throw std::invalid_argument("Diagnostic argument type mismatch");
        }
        site.fields_.push_back({std::string(field)});
        site.text_.emplace_back();
    }
    if (arg != arguments.size()) {
        throw std::invalid_argument("Extra diagnostic arguments");
    }
    recording.Message(std::move(site), words);
}

/**
 * @brief Record a formatted message with an inline list of arguments.
 * @param format Checked C-style numeric conversions and literal text.
 * @param arguments Matching scalar values.
 * @throws std::logic_error For unsupported or mismatched conversions.
 */
void Printf(std::string_view format, std::initializer_list<Value> arguments) {
    Printf(format, std::span<const Value>(arguments));
}

/**
 * @brief Emit literal text followed by a newline.
 * @param text Text copied into this graph.
 * @throws std::logic_error Outside a recording.
 */
void Print(std::string_view text) {
    Detail::Diagnostic site;
    site.text_.front() = std::string(text) + '\n';
    auto& recording    = Detail::Recording::Current();
    recording.Message(std::move(site), {});
    recording.Printed();
}

/**
 * @brief Emit a scalar, floating aggregate or recorded text literal with a newline.
 * @param value Floating scalar, vector, matrix, quaternion, unsigned, boolean or text value.
 * @throws std::logic_error For invalid arguments or recording scopes.
 */
void Print(Value value) {
    auto& recording = Detail::Recording::Current();
    if (Detail::IsLinear(value) || Detail::IsFloat64(value) || Detail::IsFloat16(value)) {
        Detail::Diagnostic site;
        std::vector<Value> words;
        Display(site, words, value);
        recording.Message(std::move(site), words);
        recording.Printed(value);
        return;
    }
    if (recording.IsObject(value)) {
        Print(recording.Recall<std::string>(value));
        return;
    }
    const auto type = recording.Resolve(value).type_;
    if (type == "bool") {
        Detail::Diagnostic site;
        site.fields_.push_back({"bool"});
        site.text_.emplace_back("\n");
        recording.Message(std::move(site), std::array{Select(value, UInt(1), UInt(0))});
        recording.Printed();
        return;
    }
    Printf(type == "f32" ? "%g\n" : "%u\n", {value});
    recording.Printed(type == "f32" ? value : Value{});
}

/**
 * @brief Emit a vector in component order.
 * @param value Three floating components.
 * @throws std::logic_error For invalid operands or recording scopes.
 */
void Print(const Vector3& value) {
    Printf("%g %g %g \n", {value.x_, value.y_, value.z_});
    Detail::Recording::Current().Printed();
}

/**
 * @brief Compare two matching floating scalars or shapes using absolute error.
 * @param actual Observed scalar, vector, matrix or quaternion.
 * @param expected Reference with identical shape and precision.
 * @param tolerance Optional scalar of the component type, defaulting to 1e-6.
 * @throws std::logic_error For incompatible operands, unsupported types or invalid scopes.
 */
void ExpectNear(Value actual, Value expected, std::optional<Value> tolerance) {
    /*
     * Preserve the scalar subtraction precision and the exact reduction
     * order. Warp specializes vec3f without a zero initializer, so three
     * NaNs behave differently with a negative tolerance.
     */
    const auto shaped = Detail::IsLinear(actual);
    Value      limit, difference;
    if (shaped) {
        const auto a = Detail::ReadLinear(actual), b = Detail::ReadLinear(expected);
        if (a->kind_ != b->kind_ || a->rows_ != b->rows_ || a->columns_ != b->columns_ ||
            a->kind_ == Detail::LinearKind::TRANSFORM) {
            throw std::invalid_argument("Expected matching vector, quaternion or matrix shapes");
        }
        /*
         * Both shapes are homogeneous. Checking their first members
         * rejects mixed formats before expanding a large reduction.
         */
        const auto first = a->elements_.front();
        limit            = Limit(first, tolerance);
        (void)Limit(first, b->elements_.front());
        const bool special =
            !a->columns_ && a->rows_ == 3 && !Detail::IsFloat16(first) && !Detail::IsFloat64(first);
        const auto error = [&](std::size_t i) { return Abs(a->elements_[i] - b->elements_[i]); };
        difference       = special ? error(0) : Detail::FloatLike(first, 0.f);
        for (std::size_t i = special ? 1 : 0; i < a->elements_.size(); ++i) {
            difference = Max(difference, error(i));
        }
    } else {
        limit = Limit(actual, tolerance);
        (void)Limit(actual, expected);
        difference = Abs(actual - expected);
    }

    /*
     * Only a failed comparison reserves device storage or performs the
     * display conversions. Keep the entire message together across lanes.
     */
    If(limit < difference, [&] {
        Detail::Diagnostic site;
        std::vector<Value> words;
        site.text_.front() = "Error, expect_near() failed with tolerance ";
        Display(site, words, limit);
        site.text_.back() += "    Expected: ";
        Display(site, words, expected);
        site.text_.back() += "    Actual: ";
        Display(site, words, actual);
        site.text_.back() += shaped ? "    Max absolute difference: " : "    Absolute difference: ";
        Display(site, words, difference);
        Detail::Recording::Current().Message(std::move(site), words);
    });
}

/**
 * @brief Compare three components using the maximum absolute difference.
 * @param actual Observed vector.
 * @param expected Expected vector.
 * @param tolerance Optional f32 absolute tolerance, defaulting to 1e-6.
 * @throws std::logic_error For invalid operands or recording scopes.
 */
void ExpectNear(const Vector3& actual, const Vector3& expected, std::optional<Value> tolerance) {
    ExpectNear(
        Vec({actual.x_, actual.y_, actual.z_}),
        Vec({expected.x_, expected.y_, expected.z_}),
        tolerance);
}

namespace Warp {

/**
 * @brief Copy a static string into the current recording for a named call.
 * @param value Literal message or format string.
 * @return Scoped nonarithmetic text handle.
 * @throws std::logic_error Outside a recording.
 */
Value Text(std::string_view value) {
    return XOS::Parallix::Detail::Recording::Current().Keep(std::string(value), UInt(0));
}

}  // namespace Warp
}  // namespace XOS::Parallix
