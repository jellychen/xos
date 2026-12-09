/**
 * @file inference-request.cc
 * @brief Reuses the session's named inference path with owned inputs and results.
 */

#include "inference-request.h"
#include "session.h"

#include <algorithm>
#include <utility>

namespace XOS::Onnx {

/**
 * @brief Moves a native value into a named input slot.
 * @param name Model input name.
 * @param value Native value to move.
 * @return Success or a categorized validation error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<void> InferenceRequest::SetInput(std::string_view name, Ort::Value&& value) {
    return Detail::TryOperation(
        "Set ONNX input '" + std::string(name) + "'",
        ErrorCode::INVALID_INPUT,
        [&] { StoreInput(name, std::move(value)); },
        ErrorCode::INVALID_INPUT);
}

/**
 * @brief Runs the stored inputs through the session's named feed.
 * @param session Opened session to execute.
 * @param outputNames Requested output names, empty for all results.
 * @param options Native per-run settings.
 * @return Owned outputs or the original inference error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<InferenceOutputs> InferenceRequest::Run(
    Session&                          session,
    std::span<const std::string_view> outputNames,
    const Ort::RunOptions&            options) const {
    // Borrow the stored names for this call without borrowing them into the result.
    const std::vector<std::string_view> inputNames(input_names_.begin(), input_names_.end());
    auto result = session.TryRunNamed(inputNames, input_values_, outputNames, options);
    if (!result) {
        return Result<InferenceOutputs>::Failure(std::move(result).GetError());
    }

    // Copy the names alongside the native values so the result can outlive this request.
    auto names = outputNames.empty()
                     ? session.GetOutputNames()
                     : std::vector<std::string>(outputNames.begin(), outputNames.end());
    return Result<InferenceOutputs>::Success(
        InferenceOutputs(std::move(names), std::move(result).GetValue()));
}

/**
 * @brief Adapts inline output names to the synchronous named run.
 * @param session Opened session to execute.
 * @param outputNames Inline output selection, empty for all results.
 * @param options Native per-run settings.
 * @return Owned outputs or the inference error.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Result<InferenceOutputs> InferenceRequest::Run(
    Session&                                session,
    std::initializer_list<std::string_view> outputNames,
    const Ort::RunOptions&                  options) const {
    return Run(session, std::span(outputNames.begin(), outputNames.size()), options);
}

/**
 * @brief Updates or inserts a validated input without invalidating previous bindings on failure.
 * @param name Model input name.
 * @param value Native input value to move.
 * @throws std::invalid_argument If the name contains a NUL, is empty or the value is null.
 * @throws std::bad_alloc If the new binding cannot be allocated.
 */
void InferenceRequest::StoreInput(std::string_view name, Ort::Value&& value) {
    if (name.empty() || name.find('\0') != std::string_view::npos) {
        throw std::invalid_argument("Provide a nonempty input name without NUL characters");
    }
    if (static_cast<const OrtValue*>(value) == nullptr) {
        throw std::invalid_argument("Provide a valid native input value");
    }

    // Preserve ordering when a request updates a previously bound input.
    const auto match = std::ranges::find(input_names_, name);
    if (match != input_names_.end()) {
        input_values_[static_cast<std::size_t>(match - input_names_.begin())] = std::move(value);
        return;
    }

    input_names_.emplace_back(name);
    try {
        input_values_.push_back(std::move(value));
    } catch (...) {
        // The name and native value arrays must always have the same number of bindings.
        input_names_.pop_back();
        throw;
    }
}

}
