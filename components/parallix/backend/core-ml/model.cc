/**
 * @file model.cc
 * @brief Write the small subset of Apple's public Core ML protobuf schema used by Dense.
 */

#include "model.h"

#include <bit>
#include <limits>
#include <stdexcept>

namespace XOS::Parallix::CoreMl {
namespace {

/**
 * @brief Append a wire-format unsigned varint.
 * @param output Message being assembled.
 * @param value Unsigned field key, value or length.
 */
void Varint(std::string& output, std::uint64_t value) {
    while (value >= 128) {
        output.push_back(static_cast<char>((value & 127) | 128));
        value >>= 7;
    }
    output.push_back(static_cast<char>(value));
}

/**
 * @brief Append an integer or enum field.
 * @param output Parent message.
 * @param field Field number in the corresponding schema.
 * @param value Scalar value.
 */
void Integer(std::string& output, unsigned field, std::uint64_t value) {
    Varint(output, field << 3);
    Varint(output, value);
}

/**
 * @brief Append a length-delimited message, string or packed field.
 * @param output Parent message.
 * @param field Field number in the corresponding schema.
 * @param data Borrowed bytes copied into the parent.
 */
void Bytes(std::string& output, unsigned field, std::string_view data) {
    Varint(output, (field << 3) | 2);
    Varint(output, data.size());
    output.append(data);
}

/**
 * @brief Describe one exact-rank NCHW float32 multi-array feature.
 * @param name Model feature name.
 * @param rows Batch dimension.
 * @param width Number of channels.
 * @return Encoded FeatureDescription from Model.proto and FeatureTypes.proto.
 */
std::string Feature(std::string_view name, std::uint32_t rows, std::uint32_t width) {
    std::string array, type, feature;
    for (auto extent : {rows, width, 1u, 1u}) {
        Integer(array, 1, extent);
    }
    Integer(array, 2, 65568);
    Bytes(type, 5, array);
    Bytes(feature, 1, name);
    Bytes(feature, 3, type);
    return feature;
}

/**
 * @brief Encode float32 weights without a decimal conversion.
 * @param values Borrowed consecutive weights on a little-endian Apple target.
 * @return Encoded packed floatValue field of WeightParams.
 */
std::string Weights(std::span<const float> values) {
    static_assert(std::endian::native == std::endian::little && sizeof(float) == 4);
    std::string data;
    Bytes(data, 1, {reinterpret_cast<const char*>(values.data()), values.size_bytes()});
    return data;
}

}

/**
 * @brief Emit a version 4 neural network using exact array shapes.
 * @param batch Validated row-major tensor storage.
 * @return In-memory Model message for MLModelAsset.
 * @throws std::length_error For an oversized protobuf message.
 */
std::string Model(const Detail::DenseBatch& batch) {
    constexpr std::size_t kMetadataAllowance = 4096;
    if (batch.weights_.size_bytes() + batch.bias_.size_bytes() >
        std::numeric_limits<std::int32_t>::max() - kMetadataAllowance) {
        throw std::length_error("Core ML weights exceed the model size limit");
    }
    const auto  shape = batch.layout_;
    std::string description, network, layer, dense, model;
    Bytes(description, 1, Feature("x", batch.rows_, shape.inputs_));
    Bytes(description, 10, Feature("y", batch.rows_, shape.outputs_));

    /*
     * NeuralNetwork.proto uses innerProduct (140) with a neuron-major
     * weight matrix. Feature and layer names are fixed internal symbols.
     */
    Integer(network, 5, 1);
    Integer(dense, 1, shape.inputs_);
    Integer(dense, 2, shape.outputs_);
    Integer(dense, 10, 1);
    Bytes(dense, 20, Weights(batch.weights_));
    Bytes(dense, 21, Weights(batch.bias_));
    Bytes(layer, 1, "dense");
    Bytes(layer, 2, "x");
    Bytes(layer, 3, shape.relu_ ? "sum" : "y");
    Bytes(layer, 140, dense);
    Bytes(network, 1, layer);
    if (shape.relu_) {
        std::string activation;
        Bytes(activation, 10, "");
        layer.clear();
        Bytes(layer, 1, "relu");
        Bytes(layer, 2, "sum");
        Bytes(layer, 3, "y");
        Bytes(layer, 130, activation);
        Bytes(network, 1, layer);
    }
    Integer(model, 1, 4);
    Bytes(model, 2, description);
    Bytes(model, 500, network);
    return model;
}

}  // namespace XOS::Parallix::CoreMl
