/**
 * @file inference-outputs.cc
 * @brief Resolves names in the owned result of an inference request.
 */

#include "inference-outputs.h"

#include <algorithm>
#include <utility>

namespace XOS::Onnx {

/**
 * @brief Stores the names and native values returned by the session.
 * @param names Names in result order.
 * @param outputs Native values in matching order.
 */
InferenceOutputs::InferenceOutputs(
    std::vector<std::string>&& names,
    std::vector<Ort::Value>&&  outputs)
    : names_(std::move(names)), outputs_(std::move(outputs)) {
}

/**
 * @brief Lists the outputs held by this result.
 * @return Borrowed names in result order.
 */
const std::vector<std::string>& InferenceOutputs::GetOutputNames() const& noexcept {
    return names_;
}

/**
 * @brief Locates the native value corresponding to an output name.
 * @param name Model output name.
 * @return Borrowed output or null if the result does not contain that name.
 */
const Ort::Value* InferenceOutputs::FindOutput(std::string_view name) const& noexcept {
    const auto match = std::ranges::find(names_, name);
    if (match == names_.end()) {
        return nullptr;
    }
    return &outputs_[static_cast<std::size_t>(match - names_.begin())];
}

/**
 * @brief Resolves a selected output or the only output for an unnamed query.
 * @param name Exact output name or empty for a single-output result.
 * @return Borrowed native value.
 * @throws Detail::OperationError If the lookup is missing or ambiguous.
 */
const Ort::Value& InferenceOutputs::RequireOutput(std::string_view name) const {
    if (name.empty()) {
        if (outputs_.size() == 1) {
            return outputs_.front();
        }
        throw Detail::OperationError(
            ErrorCode::INVALID_OUTPUT,
            "Specify an output name. This result contains " + std::to_string(outputs_.size()) +
                " outputs");
    }

    const auto* output = FindOutput(name);
    if (output == nullptr) {
        throw Detail::OperationError(
            ErrorCode::INVALID_OUTPUT, "Output '" + std::string(name) + "' was not returned");
    }
    return *output;
}

}
