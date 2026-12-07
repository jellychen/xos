/**
 * @file webusb-connection.cc
 * @brief Adapts WebUSB promises to the C++ synchronous USB interface through Asyncify.
 */

#include "webusb-connection.h"

#include <emscripten.h>
#include <bitset>
#include <utility>

namespace XOS::Usb::Detail {
namespace {

using emscripten::EM_VAL;
using emscripten::val;

// clang-format off
/**
 * @brief Perform a browser call and return its value or a stable error classification.
 */
EM_ASYNC_JS(EM_VAL, UsbWebCall,
    (EM_VAL receiver, const char* method, EM_VAL argsHandle, unsigned timeout), {
    const target = Emval.toValue(receiver);
    const args = Emval.toValue(argsHandle);
    const name = UTF8ToString(method);
    const result = (code, value) => Emval.toHandle([code, value]);
    const errors = {
        SecurityError: 2, NotAllowedError: 2, NotFoundError: 3, NetworkError: 3,
        TimeoutError: 4, InvalidStateError: 5, TypeError: 6, NotSupportedError: 1,
    };
    if (!target || typeof target[name] !== "function") {
        return result(1);
    }

    const key = Symbol.for("XOS.Usb.WebConnections");
    const connections = globalThis[key] || (globalThis[key] = new WeakMap());
    const state = connections.get(target);
    let timer;
    try {
        if (name === "open") {
            if (state) {
                return result(5);
            }
            connections.set(target, {pending: false});
            try {
                await target.open();
            } catch (error) {
                connections.delete(target);
                throw error;
            }
            return result(0);
        }
        if (name === "close") {
            try {
                await target.close();
            } finally {
                connections.delete(target);
            }
            return result(0);
        }
        if (state?.pending) {
            return result(5);
        }
        const pending = target[name](...args);
        if (!timeout || !state) {
            return result(0, await pending);
        }

        // Timed-out requests remain busy until the browser settles them. No JS
        // completion can touch the caller's WASM memory after this function returns.
        state.pending = true;
        const completed = pending.then(value => {
            state.pending = false;
            return [0, value];
        }, error => {
            state.pending = false;
            throw error;
        });
        const expired = new Promise(resolve => {
            timer = setTimeout(() => resolve([4]), Math.min(timeout, 2147483647));
        });
        return Emval.toHandle(await Promise.race([completed, expired]));
    } catch (error) {
        return result(errors[error.name] ?? 9);
    } finally {
        clearTimeout(timer);
    }
});

/**
 * @brief Get the WebUSB service from the browser environment.
 */
EM_JS(EM_VAL, UsbWebTarget, (), {
    return Emval.toHandle(globalThis.navigator?.usb);
});
// clang-format on

/**
 * @brief Map the browser adapter's error classification to an independent USB result.
 * @param code Stable adapter error ordinal.
 * @param operation USB operation name.
 * @return Portable USB error.
 */
Error BrowserError(int code, const char* operation) noexcept {
    switch (code) {
    case 1:  return {ErrorCode::UNSUPPORTED, operation};
    case 2:  return {ErrorCode::ACCESS_DENIED, operation};
    case 3:  return {ErrorCode::DISCONNECTED, operation};
    case 4:  return {ErrorCode::TIMED_OUT, operation};
    case 5:  return {ErrorCode::BUSY, operation};
    case 6:  return {ErrorCode::INVALID_ARGUMENT, operation};
    default: return {ErrorCode::IO, operation};
    }
}

/**
 * @brief Wait for a WebUSB browser API operation and preserve its failure.
 * @param target Receiver of the browser method.
 * @param method WebUSB method name.
 * @param args Array of method arguments.
 * @param timeout Maximum asynchronous wait in milliseconds, or zero.
 * @return Browser result value or a USB error.
 */
Result<val> Call(const val& target, const char* method, const val& args, unsigned int timeout = 0) {
    auto result =
        val::take_ownership(UsbWebCall(target.as_handle(), method, args.as_handle(), timeout));
    const auto code = result[0].as<int>();
    if (code != 0) {
        return Result<val>::Failure(BrowserError(code, method));
    }
    return Result<val>::Success(result[1]);
}

/**
 * @brief Convert a browser transfer to a byte count and copy received data into the caller buffer.
 * @param transfer Browser result or error.
 * @param input Whether to copy a device response.
 * @param bytes Caller-owned data storage.
 * @return Byte count or a USB transfer error.
 */
Result<std::size_t> Finish(const Result<val>& transfer, bool input, std::span<std::uint8_t> bytes) {
    if (!transfer) {
        return Result<std::size_t>::Failure(transfer.GetError());
    }
    constexpr auto kOperation = "Transfer WebUSB data";
    const auto&    result     = transfer.GetValue();
    const auto     status     = result["status"].as<std::string>();
    if (status != "ok") {
        return Result<std::size_t>::Failure({
            status == "stall"    ? ErrorCode::STALL
            : status == "babble" ? ErrorCode::BUFFER_OVERFLOW
                                 : ErrorCode::IO,
            kOperation,
        });
    }
    if (!input) {
        return Result<std::size_t>::Success(result["bytesWritten"].as<std::size_t>());
    }
    const auto data = result["data"];
    if (data.isNull() || data.isUndefined()) {
        return Result<std::size_t>::Success(0);
    }
    const auto count = data["byteLength"].as<std::size_t>();
    if (count > bytes.size()) {
        return Result<std::size_t>::Failure({ErrorCode::BUFFER_OVERFLOW, kOperation});
    }
    const auto source = val::global("Uint8Array").new_(data["buffer"], data["byteOffset"], count);
    const val  output(emscripten::typed_memory_view(count, bytes.data()));
    output.call<void>("set", source);
    return Result<std::size_t>::Success(count);
}

/**
 * @brief Owns the browser's open USBDevice for the lifetime of a USB connection.
 */
class WebConnection final : public Connection {
public:

    /**
     * @brief Retain a browser USBDevice already opened by the adapter.
     * @param device Browser USBDevice reference.
     */
    explicit WebConnection(val device) noexcept : device_(std::move(device)) {
    }

    /**
     * @brief Close the browser device and release its claims.
     */
    ~WebConnection() override {
        static_cast<void>(Call(device_, "close", val::array()));
    }

    /**
     * @brief Return the browser's active configuration.
     * @return Configuration value or zero when unconfigured.
     */
    Result<int> GetConfiguration() override {
        auto config = device_["configuration"];
        return Result<int>::Success(config.isNull() ? 0 : config["configurationValue"].as<int>());
    }

    /**
     * @brief Select an advertised USB configuration.
     * @param value Configuration value.
     * @return Success or the browser error.
     */
    Result<void> SetConfiguration(int value) override {
        if (claims_.any()) {
            return Result<void>::Failure({ErrorCode::BUSY, "Set USB configuration"});
        }
        if (value <= 0) {
            return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Unconfigure WebUSB device"});
        }
        auto args = val::array();
        args.set(0, value);
        return Command("selectConfiguration", args);
    }

    /**
     * @brief Claim an interface through the browser.
     * @param number USB interface number.
     * @return Success or a WebUSB error.
     */
    Result<void> Claim(std::uint8_t number) override {
        if (claims_[number]) {
            return Result<void>::Success();
        }
        auto args = val::array();
        args.set(0, number);
        auto status = Command("claimInterface", args);
        if (status) {
            claims_.set(number);
        }
        return status;
    }

    /**
     * @brief Release an interface through the browser.
     * @param number Claimed interface.
     * @return Success or a WebUSB error.
     */
    Result<void> Release(std::uint8_t number) override {
        if (!claims_[number]) {
            return Result<void>::Success();
        }
        auto args = val::array();
        args.set(0, number);
        auto status = Command("releaseInterface", args);
        if (status) {
            claims_.reset(number);
        }
        return status;
    }

    /**
     * @brief Switch the active alternate setting of a claimed interface.
     * @param number Claimed interface.
     * @param setting Alternate setting number.
     * @return Success or a WebUSB error.
     */
    Result<void> SetAlternate(std::uint8_t number, std::uint8_t setting) override {
        auto args = val::array();
        args.set(0, number);
        args.set(1, setting);
        return Command("selectAlternateInterface", args);
    }

    /**
     * @brief Clear a stalled endpoint through the browser.
     * @param endpoint The address including its direction bit.
     * @return Success or a WebUSB error.
     */
    Result<void> ClearHalt(std::uint8_t endpoint) override {
        auto args = val::array();
        args.set(0, (endpoint & 0x80) != 0 ? "in" : "out");
        args.set(1, endpoint & 0x0f);
        return Command("clearHalt", args);
    }

    /**
     * @brief Reset the device using WebUSB.
     * @return Success or a WebUSB error.
     */
    Result<void> Reset() override {
        return Command("reset", val::array());
    }

    /**
     * @brief Send or receive data using a bulk or interrupt endpoint.
     * @param type Transfer kind already selected by the endpoint.
     * @param endpoint USB address with direction.
     * @param bytes Borrowed transfer buffer.
     * @param timeout Browser wait limit in milliseconds.
     * @return Byte count or a WebUSB error.
     */
    Result<std::size_t> Transfer(
        [[maybe_unused]] TransferType type,
        std::uint8_t                  endpoint,
        std::span<std::uint8_t>       bytes,
        unsigned int                  timeout) override {
        const bool input = (endpoint & 0x80) != 0;
        auto       args  = val::array();
        args.set(0, endpoint & 0x0f);
        args.set(
            1,
            input ? val(bytes.size())
                  : val(emscripten::typed_memory_view(bytes.size(), bytes.data())));
        return Finish(
            Call(device_, input ? "transferIn" : "transferOut", args, timeout), input, bytes);
    }

    /**
     * @brief Run a USB control transfer using the browser's setup fields.
     * @param request Packed USB control request fields.
     * @param bytes Borrowed control data.
     * @param timeout Browser wait limit in milliseconds.
     * @return Byte count or a WebUSB error.
     */
    Result<std::size_t> Control(
        const ControlRequest&   request,
        std::span<std::uint8_t> bytes,
        unsigned int            timeout) override {
        constexpr const char* kTypes[]      = {"standard", "class", "vendor"};
        constexpr const char* kRecipients[] = {"device", "interface", "endpoint", "other"};
        const auto            type          = (request.request_type_ >> 5) & 3;
        const auto            recipient     = request.request_type_ & 0x1f;
        if (type >= 3 || recipient >= 4) {
            return Result<std::size_t>::Failure(
                {ErrorCode::INVALID_ARGUMENT, "Transfer WebUSB control request"});
        }
        auto setup = val::object();
        setup.set("requestType", kTypes[type]);
        setup.set("recipient", kRecipients[recipient]);
        setup.set("request", request.request_);
        setup.set("value", request.value_);
        setup.set("index", request.index_);
        const bool input = (request.request_type_ & 0x80) != 0;
        auto       args  = val::array();
        args.set(0, setup);
        args.set(
            1,
            input ? val(bytes.size())
                  : val(emscripten::typed_memory_view(bytes.size(), bytes.data())));
        return Finish(
            Call(device_, input ? "controlTransferIn" : "controlTransferOut", args, timeout),
            input,
            bytes);
    }

private:

    /**
     * @brief Invoke a WebUSB command returning only status.
     * @param method Browser method name.
     * @param args Browser method arguments.
     * @return Success or a WebUSB error.
     */
    Result<void> Command(const char* method, const val& args) {
        auto invoked = Call(device_, method, args);
        return invoked ? Result<void>::Success() : Result<void>::Failure(invoked.GetError());
    }

    /**
     * @brief Retained browser USBDevice object.
     */
    val device_;

    /**
     * @brief Claims made by this connection. Browser close releases them together.
     */
    std::bitset<256> claims_;
};

}  // namespace

/**
 * @brief Enumerate devices already authorized through the browser.
 * @return JavaScript array of authorized devices or discovery error.
 */
Result<val> ListWebDevices() {
    return Call(val::take_ownership(UsbWebTarget()), "getDevices", val::array());
}

/**
 * @brief Create a connection to an authorized browser device.
 * @param device USBDevice granted to the current origin.
 * @return Owning connection or a WebUSB error.
 */
Result<std::unique_ptr<Connection>> OpenWebDevice(const val& device) {
    auto opened = Call(device, "open", val::array());
    if (!opened) {
        return Result<std::unique_ptr<Connection>>::Failure(opened.GetError());
    }
    try {
        return Result<std::unique_ptr<Connection>>::Success(
            std::make_unique<WebConnection>(device));
    } catch (...) {
        static_cast<void>(Call(device, "close", val::array()));
        throw;
    }
}

}  // namespace XOS::Usb::Detail
