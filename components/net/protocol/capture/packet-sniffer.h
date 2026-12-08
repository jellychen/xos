/**
 * @file packet-sniffer.h
 * @brief Read ARP and ICMP observations from a network interface or capture file.
 */

#ifndef NXR_NET_PROTOCOL_CAPTURE_PACKET_SNIFFER_H
#define NXR_NET_PROTOCOL_CAPTURE_PACKET_SNIFFER_H

#include "core/async-callback.h"
#include "core/stop-token.h"
#include "packet.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Net {

/**
 * @brief Owns a passive packet capture. Overlapping and reentrant reads report backpressure.
 */
class PacketSniffer final {
public:

    using Callback = std::function<void(const CapturedPacket&)>;

    /**
     * @brief Enumerate interface names accepted by Open.
     * @return Interface names supplied by the capture backend.
     * @throws Error If interface enumeration fails.
     */
    [[nodiscard]] static std::vector<std::string> Interfaces();

    /**
     * @brief Open a live capture without enabling promiscuous mode.
     * @param interfaceName Capture interface identifier from Interfaces.
     * @return Owning live capture.
     * @throws Error If the interface cannot be opened or its link type is unsupported.
     * @throws std::invalid_argument If the interface name is empty or contains a null byte.
     */
    [[nodiscard]] static PacketSniffer Open(std::string_view interfaceName);

    /**
     * @brief Load a bounded snapshot of a PCAP or PCAPNG file synchronously.
     * @param path Regular capture file to read.
     * @return Owning offline capture positioned before the first packet.
     * @throws Error If the file is unreadable, its link type is unsupported or the snapshot is
     * full.
     */
    [[nodiscard]] static PacketSniffer OpenFile(const std::filesystem::path& path);

    /**
     * @brief Transfer capture ownership.
     * @param other Capture to move from.
     */
    PacketSniffer(PacketSniffer&& other) noexcept;

    /**
     * @brief Replace the current capture with a transferred capture.
     * @param other Capture to move from.
     * @return This object.
     */
    PacketSniffer& operator=(PacketSniffer&& other) noexcept;

    /**
     * @brief Close the owned capture handle.
     */
    ~PacketSniffer();

    /**
     * @brief Read the next supported observation and skip unrelated or malformed packets.
     * @param timeout Positive live read deadline, in milliseconds. Ignored for offline files.
     * @param stop Optional token to stop waiting or searching for a packet.
     * @return An observation, or an empty optional on timeout, cancellation or end of file.
     * @throws Error If the capture backend reports a read failure.
     * @throws Error If another reader is using this capture.
     * @throws std::invalid_argument If the live timeout is invalid.
     * @throws std::logic_error If this object was moved from.
     */
    [[nodiscard]] std::optional<CapturedPacket> Next(
        std::chrono::milliseconds timeout = std::chrono::milliseconds{1000},
        Net::StopToken           stop    = {});

    /**
     * @brief Read one observation without transferring ownership of the capture.
     * @param timeout Positive live read deadline in milliseconds, ignored for offline sources.
     * @param stop Optional token to stop waiting or searching for a packet.
     * @return Future for an observation or an empty result on timeout, cancellation or EOF.
     * @details An offline source is an in-memory snapshot and can produce a ready future.
     * @throws Error If the source is busy or a live read cannot be admitted.
     * @throws std::logic_error If the capture has been moved.
     * @throws std::invalid_argument If the live timeout is invalid.
     */
    [[nodiscard]] std::future<std::optional<CapturedPacket>> NextAsync(
        std::chrono::milliseconds timeout = std::chrono::milliseconds{1000},
        Net::StopToken            stop    = {});

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param onComplete Owned callback for the completed outcome.
     * @param timeout Positive live read deadline in milliseconds, ignored for offline sources.
     * @param stop Optional token to stop waiting or searching for a packet.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> NextWithCallback(
        AsyncCallback<std::optional<CapturedPacket>> onComplete,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{1000},
        Net::StopToken stop = {});

    /**
     * @brief Deliver observations synchronously until the read window ends.
     * @param callback Handler invoked with a packet borrowed until the handler returns.
     * @param duration Positive read window in milliseconds.
     * @param stop Optional token to stop reading early.
     * @throws Error If a capture read fails.
     * @throws Error If another reader is using this capture.
     */
    void Capture(
        const Callback&           callback,
        std::chrono::milliseconds duration,
        Net::StopToken           stop = {});

    /**
     * @brief Consume this capture and deliver observations asynchronously.
     * @param callback Handler invoked with a packet borrowed until the handler returns.
     * @param duration Positive read window in milliseconds.
     * @param stop Optional token to stop reading early.
     * @return Future for capture completion or failure. Final handler release may follow it.
     * @throws Error If another reader is using the capture or admission fails.
     * @details On admission failure, the capture remains available for retry unless another move
     * has replaced the source.
     */
    [[nodiscard]] std::future<void> CaptureAsync(
        Callback                  callback,
        std::chrono::milliseconds duration,
        Net::StopToken            stop = {}) &&;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param callback Handler invoked with a packet borrowed until the handler returns.
     * @param duration Positive read window in milliseconds.
     * @param onComplete Owned callback for the completed outcome.
     * @param stop Optional token to stop reading early.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> CaptureWithCallback(
        Callback callback,
        std::chrono::milliseconds duration,
        AsyncCallback<void> onComplete,
        Net::StopToken stop = {}) &&;

private:

    /**
     * @brief Submit with the selected completion.
     * @param timeout Positive live read deadline in milliseconds, ignored for offline sources.
     * @param stop Optional token to stop waiting or searching for a packet.
     * @param completion Owned result endpoint.
     */
    void StartNext(
        std::chrono::milliseconds timeout,
        Net::StopToken stop,
        Detail::Completion<std::optional<CapturedPacket>> completion);

    /**
     * @brief Submit with the selected completion.
     * @param callback Handler invoked with a packet borrowed until the handler returns.
     * @param duration Positive read window in milliseconds.
     * @param stop Optional token to stop reading early.
     * @param completion Owned result endpoint.
     */
    void StartCapture(
        Callback callback,
        std::chrono::milliseconds duration,
        Net::StopToken stop,
        Detail::Completion<void> completion) &&;


    struct Impl;

    /**
     * @brief Take ownership of an initialized capture.
     * @param impl Capture state.
     */
    explicit PacketSniffer(std::shared_ptr<Impl> impl) noexcept;

    /**
     * @brief Atomically accessed capture state, retained while a reader is active.
     */
    std::shared_ptr<Impl> impl_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_CAPTURE_PACKET_SNIFFER_H
