/**
 * @file harmony-backend.cc
 * @brief Implements HarmonyOS Bluetooth operations with the ArkTS application transport.
 */

#include "harmony-backend.h"

#include "../host-reply.h"
#include "harmony-dispatch.h"

namespace XOS::Bluetooth::Detail {
namespace {

/**
 * @brief Connect and service discovery bound used across the native bridge.
 */
constexpr auto kConnectTimeout = std::chrono::seconds(25);
/**
 * @brief Maximum wait for a regular GATT request or adapter status.
 */
constexpr auto kGattTimeout = std::chrono::seconds(12);
/**
 * @brief Additional time allowed for dispatch and completion of the scan window.
 */
constexpr auto kScanAllowance = std::chrono::seconds(4);

/**
 * @brief Converts an empty host response into an action result.
 * @param reply Result from the platform application host.
 * @return Success or the original host error.
 */
Action AsAction(const Result<Bytes>& reply) {
    return reply ? Action(std::monostate{}) : Action(reply.GetError());
}

/**
 * @brief Owns a HarmonyOS application host session and its native status fallback.
 */
class HarmonyBackend final : public Backend {
public:

    /**
     * @brief Holds the optional NDK provider without touching the ArkTS thread.
     * @param radio Owned direct adapter status provider.
     */
    explicit HarmonyBackend(std::unique_ptr<Backend>&& radio) : radio_(std::move(radio)) {
    }

    /**
     * @brief Releases subscriptions and the host GATT client without blocking ArkTS.
     */
    ~HarmonyBackend() override {
        Close();
    }

    /**
     * @brief Reads the adapter through the application host or synchronous NDK fallback.
     * @return Adapter status or a host/platform error.
     */
    Result<AdapterStatus> GetStatus() override {
        const auto status = DecodeHostStatus(Run(HarmonyCommand::STATUS));
        if (status.GetError() == Error::HOST_NOT_READY ||
            status.GetError() == Error::WRONG_THREAD) {
            const auto fallback = radio_->GetStatus();
            return fallback.GetError() == Error::UNSUPPORTED ? status : fallback;
        }
        return status;
    }

    /**
     * @brief Scans for Bluetooth advertisements through ConnectivityKit.
     * @param duration Requested scan window in milliseconds.
     * @return Host scan results or a portable error.
     */
    Result<std::vector<Device>> Scan(std::chrono::milliseconds duration) override {
        return DecodeHostDevices(
            Run(HarmonyCommand::SCAN,
                {},
                {},
                {},
                static_cast<std::uint32_t>(duration.count()),
                duration + kScanAllowance));
    }

    /**
     * @brief Connects to a scanned device and discovers its GATT services.
     * @param deviceId Opaque scan identifier supplied by HarmonyOS.
     * @return Connection result.
     */
    Action Connect(const std::string& deviceId) override {
        return AsAction(Run(HarmonyCommand::CONNECT, deviceId, {}, {}, 0, kConnectTimeout));
    }

    /**
     * @brief Releases the current GATT link, retaining the scan list for a later connection.
     * @return Disconnect result for the host session.
     */
    Action Disconnect() override {
        return session_ ? AsAction(Run(HarmonyCommand::DISCONNECT)) : Action(std::monostate{});
    }

    /**
     * @brief Reads the remote device's discovered services.
     * @return GATT service tree or a failure.
     */
    Result<std::vector<Service>> GetServices() override {
        return DecodeHostServices(Run(HarmonyCommand::SERVICES));
    }

    /**
     * @brief Reads the value of a remote GATT characteristic.
     * @param serviceUuid Canonical UUID of the containing service.
     * @param characteristicUuid Canonical UUID of the selected characteristic.
     * @return Owned value bytes or a portable failure.
     */
    Result<Bytes> Read(std::string_view serviceUuid, std::string_view characteristicUuid) override {
        return DecodeHostValue(Run(HarmonyCommand::READ, serviceUuid, characteristicUuid));
    }

    /**
     * @brief Writes a characteristic through the native ConnectivityKit GATT client.
     * @param serviceUuid Canonical UUID of the containing service.
     * @param characteristicUuid Canonical UUID of the selected characteristic.
     * @param value Bytes to send, borrowed for this call.
     * @param mode Desired write acknowledgment mode.
     * @return GATT write result.
     */
    Action Write(
        std::string_view              serviceUuid,
        std::string_view              characteristicUuid,
        std::span<const std::uint8_t> value,
        WriteMode                     mode) override {
        return AsAction(
            Run(HarmonyCommand::WRITE,
                serviceUuid,
                characteristicUuid,
                value,
                mode == WriteMode::WITH_RESPONSE ? 0 : 1));
    }

    /**
     * @brief Switches notifications or indications for the specified attribute.
     * @param serviceUuid Canonical UUID of the containing service.
     * @param characteristicUuid Canonical UUID of the selected characteristic.
     * @param enabled Whether characteristic updates should be delivered.
     * @return Subscription result.
     */
    Action SetNotifications(
        std::string_view serviceUuid,
        std::string_view characteristicUuid,
        bool             enabled) override {
        return AsAction(Run(HarmonyCommand::NOTIFY, serviceUuid, characteristicUuid, {}, enabled));
    }

private:

    /**
     * @brief Ends the current session and prevents its events from reaching a later connection.
     */
    void Close() noexcept {
        if (session_) {
            CloseHarmonySession(std::exchange(session_, 0));
            ReportDisconnected();
        }
    }

    /**
     * @brief Executes an ArkTS host operation with a bounded wait and owned inputs.
     * @param command Operation selected by the GATT method.
     * @param first Device ID or service UUID, where applicable.
     * @param second Characteristic UUID, where applicable.
     * @param value Borrowed payload to send.
     * @param option Scan duration in milliseconds or operation option.
     * @param timeout Maximum native wait for the host reply.
     * @return Owned packet or a portable transport or application error.
     */
    Result<Bytes> Run(
        HarmonyCommand                command,
        std::string_view              first   = {},
        std::string_view              second  = {},
        std::span<const std::uint8_t> value   = {},
        std::uint32_t                 option  = 0,
        std::chrono::milliseconds     timeout = kGattTimeout) {
        if (!session_) {
            const auto opened = OpenHarmonySession(NotificationSink());
            if (!opened) {
                return opened.GetError();
            }
            session_ = opened.Value();
        }
        auto reply = DispatchHarmony(
            {.session_ = session_,
             .command_ = command,
             .first_   = std::string(first),
             .second_  = std::string(second),
             .value_   = Bytes(value.begin(), value.end()),
             .option_  = option},
            timeout);
        // The host may still finish a timed-out operation. Retiring its token keeps late
        // completions and values isolated from the next session.
        if (reply.GetError() == Error::TIMEOUT || reply.GetError() == Error::HOST_NOT_READY) {
            Close();
        }
        return reply;
    }

    /**
     * @brief Owned NDK status provider used before the application host is available.
     */
    std::unique_ptr<Backend> radio_;
    /**
     * @brief Current ArkTS client token, with zero representing a closed session.
     */
    std::uint32_t session_ = 0;
};

}  // namespace

/**
 * @brief Creates an ArkTS bridge that discovers its host on first use.
 * @param radio Owned native radio status backend.
 * @return HarmonyOS client transport.
 */
std::unique_ptr<Backend> CreateHarmonyHostBackend(std::unique_ptr<Backend>&& radio) {
    return std::make_unique<HarmonyBackend>(std::move(radio));
}

}  // namespace XOS::Bluetooth::Detail
