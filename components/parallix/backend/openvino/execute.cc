/**
 * @file execute.cc
 * @brief Bind OpenVINO inference to explicit native NPU, GPU and CPU plugins.
 */

#include "execute.h"

#include "../../core/dense-batch.h"
#include "../../core/transfer-plan.h"

#include <algorithm>
#include <memory>
#include <mutex>
#include <stdexcept>

#include <openvino/openvino.hpp>
#include <openvino/op/add.hpp>
#include <openvino/op/matmul.hpp>
#include <openvino/op/relu.hpp>

namespace XOS::Parallix::OpenVino {
namespace {

/**
 * @brief List concrete plugins without automatic, heterogeneous or multi-device scheduling.
 * @param core Runtime used to discover plugin identifiers.
 * @return Stable sorted device IDs, including individual adapter suffixes.
 * @throws std::runtime_error When plugin discovery fails.
 */
std::vector<std::string> Adapters(const ov::Core& core) {
    auto devices = core.get_available_devices();
    std::erase_if(devices, [](const std::string& id) {
        const auto kind = std::string_view(id).substr(0, id.find('.'));
        return kind != "NPU" && kind != "GPU" && kind != "CPU";
    });
    std::ranges::sort(devices);
    return devices;
}

/**
 * @brief Compile a fixed-shape dense graph whose three inputs can be rebound.
 * @param core Runtime retaining the selected plugin.
 * @param device Exact plugin name from discovery.
 * @param batch Borrowed dimensions and activation.
 * @return Graph compiled only for the requested plugin.
 * @throws std::runtime_error If compilation or the execution device check fails.
 */
ov::CompiledModel
Compile(ov::Core& core, const std::string& device, const Detail::DenseBatch& batch) {
    const auto layout = batch.layout_;
    const auto tensor = [](const ov::Shape& shape) {
        return std::make_shared<ov::op::v0::Parameter>(ov::element::f32, shape);
    };
    const auto                x       = tensor({batch.rows_, layout.inputs_});
    const auto                w       = tensor({layout.outputs_, layout.inputs_});
    const auto                b       = tensor({layout.outputs_});
    auto                      product = std::make_shared<ov::op::v0::MatMul>(x, w, false, true);
    std::shared_ptr<ov::Node> output  = std::make_shared<ov::op::v1::Add>(product, b);
    if (layout.relu_) {
        output = std::make_shared<ov::op::v0::Relu>(output);
    }

    /*
     * Keep runtime weights outside the compiled model. An execution
     * request can therefore use new values without recompiling the graph.
     */
    auto graph =
        std::make_shared<ov::Model>(ov::OutputVector{output}, ov::ParameterVector{x, w, b});
    auto       model  = core.compile_model(graph, device);
    const auto active = model.get_property(ov::execution_devices);
    if (active.size() != 1 ||
        (active.front() != device &&
         (device.find('.') != std::string::npos || !active.front().starts_with(device + ".")))) {
        throw std::runtime_error("OpenVINO did not select the requested device " + device);
    }
    return model;
}

/**
 * @brief Reuse an immutable executable across workers with independent inference requests.
 */
struct Program {
    /**
     * @brief Runtime retaining the native plugins and executable.
     */
    ov::Core core_;

    /**
     * @brief Protect shape specialization and replacement.
     */
    std::mutex mutex_;

    /**
     * @brief Most recent shape, activation and executable. Zero rows means no entry.
     */
    DenseLayout       layout_{};
    std::uint32_t     rows_{};
    ov::CompiledModel model_;

    /**
     * @brief Get a retained graph without keeping pointers to any host arrays.
     * @param device Device identifier fixed when the computer was created.
     * @param batch Validated tensor dimensions.
     * @return Shared executable for the requested batch.
     * @throws std::runtime_error On compiler or plugin errors.
     */
    ov::CompiledModel Get(const std::string& device, const Detail::DenseBatch& batch) {
        std::lock_guard lock(mutex_);
        if (rows_ != batch.rows_ || layout_ != batch.layout_) {
            model_  = Compile(core_, device, batch);
            rows_   = batch.rows_;
            layout_ = batch.layout_;
        }
        return model_;
    }
};

}

/**
 * @brief Expose the native OpenVINO plugin ID and the adapter name.
 * @return Owned labels in stable device order.
 * @throws std::runtime_error On plugin failure.
 */
std::vector<std::string> DeviceNames() {
    try {
        ov::Core core;
        auto     names = Adapters(core);
        for (auto& name : names) {
            name += " " + core.get_property(name, ov::device::full_name);
        }
        return names;
    } catch (const ov::Exception& error) {
        throw std::runtime_error(error.what());
    }
}

/**
 * @brief Select one physical device without implicit migration to another plugin.
 * @param ordinal Backend-local index from the sorted native device list.
 * @return Synchronous inference executor with a per-computer model cache.
 * @throws std::invalid_argument For invalid ordinals.
 * @throws std::runtime_error On discovery or plugin errors.
 */
Detail::Submit Create(std::uint32_t ordinal) {
    try {
        auto       program = std::make_shared<Program>();
        const auto names   = Adapters(program->core_);
        if (ordinal >= names.size()) {
            throw std::invalid_argument("Invalid OpenVINO ordinal");
        }
        const auto device = names[ordinal];
        return [program, device](std::span<const Detail::Invocation> batch, std::uint32_t repeats) {
            if (!Detail::HasWork(batch, "OpenVINO") || !repeats) {
                return;
            }
            const auto data  = Detail::BindDense(batch, "OpenVINO");
            const auto shape = data.layout_;
            try {
                auto       model   = program->Get(device, data);
                auto       request = model.create_infer_request();
                const auto wrap    = [](const ov::Shape& dimensions, std::span<float> values) {
                    return ov::Tensor(ov::element::f32, dimensions, values.data());
                };
                request.set_input_tensor(0, wrap({data.rows_, shape.inputs_}, data.input_));
                request.set_input_tensor(1, wrap({shape.outputs_, shape.inputs_}, data.weights_));
                request.set_input_tensor(2, wrap({shape.outputs_}, data.bias_));
                request.set_output_tensor(wrap({data.rows_, shape.outputs_}, data.output_));
                request.infer();
            } catch (const ov::Exception& error) {
                throw std::runtime_error(error.what());
            }
        };
    } catch (const ov::Exception& error) {
        throw std::runtime_error(error.what());
    }
}

}  // namespace XOS::Parallix::OpenVino
