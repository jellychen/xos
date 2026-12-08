/**
 * @file client.cc
 * @brief Sends NTPv4 requests and validates replies before computing offset.
 */

#include "client.h"
#include "core/completion.h"
#include "core/curl-support.h"
#include "core/datagram.h"
#include "core/error.h"
#include "core/io-task.h"
#include "core/io-wait.h"
#include "common/memory/endian.h"

#include <array>
#include <bit>
#include <limits>
#include <random>
#include <span>

namespace Net {
namespace {

using Wall  = std::chrono::system_clock;
using Clock = std::chrono::steady_clock;

/**
 * @brief Epoch difference between Unix timestamps and NTP timestamps, in seconds.
 */
constexpr std::int64_t kEpoch = 2'208'988'800;

/**
 * @brief Generate a nonzero request token while keeping the local send time private.
 * @return Eight random bytes for the client's transmit timestamp field.
 */
std::array<char, 8> RequestToken() {
    thread_local std::random_device entropy;
    std::uniform_int_distribution<std::uint64_t> token(1, std::numeric_limits<std::uint64_t>::max());
    return std::bit_cast<std::array<char, 8>>(token(entropy));
}

/**
 * @brief Decode an NTP timestamp in the era closest to the request.
 * @param bytes NTP wire bytes containing an eight-byte timestamp.
 * @param reference Local request time used to choose the NTP era.
 * @return Reconstructed server time.
 */
Wall::time_point Decode(std::string_view bytes, Wall::time_point reference) {
    using namespace std::chrono;
    const auto span = std::span(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    const auto raw  = XOS::Common::ReadBigEndian<std::uint64_t>(span).value();
    if (raw == 0) {
        throw Error(ErrorKind::TRANSPORT, "NTP server supplied a missing timestamp");
    }
    const auto localWhole      = floor<seconds>(reference.time_since_epoch());
    const auto localEraSeconds = static_cast<std::uint32_t>(localWhole.count() + kEpoch);
    const auto eraDifference =
        std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(raw >> 32) - localEraSeconds);
    const auto nanos = ((raw & 0xffffffff) * 1'000'000'000) >> 32;
    return Wall::time_point(
        duration_cast<Wall::duration>(localWhole + seconds(eraDifference) + nanoseconds(nanos)));
}

/**
 * @brief Exchange one NTP packet using nonblocking datagram I/O.
 * @param address Numeric server IP address.
 * @param port Server UDP port.
 * @return Operation completing with a validated time sample.
 */
Detail::IoTask<NtpSample> QueryNtp(std::string address, std::uint16_t port) {
    Detail::Datagram socket(address, port);
    std::string      request(48, '\0');
    request[0]       = 0x23;
    const auto token = RequestToken();
    request.replace(40, 8, token.data(), token.size());
    Wall::time_point  sentAt;
    Clock::time_point sendStart;
    for (;;) {
        sentAt    = Wall::now();
        sendStart = Clock::now();
        if (socket.TrySend(request)) {
            break;
        }
        co_await Detail::AwaitSocket(socket.Handle(), CURL_WAIT_POLLOUT);
    }

    for (;;) {
        const auto bytes = socket.TryReceive();
        if (!bytes) {
            co_await Detail::AwaitSocket(socket.Handle(), CURL_WAIT_POLLIN);
            continue;
        }
        const std::string_view wire(*bytes);
        const auto             receivedAt = sentAt + (Clock::now() - sendStart);
        if (wire.size() < 48 ||
            wire.substr(24, 8) != std::string_view(token.data(), token.size())) {
            co_await Detail::AwaitSocket(socket.Handle(), CURL_WAIT_POLLIN);
            continue;
        }
        const auto flags   = static_cast<std::uint8_t>(wire[0]);
        const auto version = (flags >> 3) & 7;
        const auto stratum = static_cast<std::uint8_t>(wire[1]);
        if ((flags & 7) != 4 || (version != 3 && version != 4) || (flags >> 6) == 3 ||
            stratum == 0 || stratum > 15) {
            throw Error(ErrorKind::TRANSPORT, "NTP server rejected the query or is unsynchronized");
        }
        const auto arrival   = Decode(wire.substr(32, 8), sentAt);
        const auto departure = Decode(wire.substr(40, 8), sentAt);
        if (departure < arrival) {
            throw Error(ErrorKind::TRANSPORT, "NTP server timestamps are out of order");
        }
        using std::chrono::duration_cast;
        using std::chrono::nanoseconds;
        const auto offset =
            duration_cast<nanoseconds>(((arrival - sentAt) + (departure - receivedAt)) / 2);
        const auto delay =
            duration_cast<nanoseconds>((receivedAt - sentAt) - (departure - arrival));
        co_return NtpSample{departure, offset, delay, stratum};
    }
}

}  // namespace

/**
 * @brief Exchange one NTP client packet and calculate clock offset and network delay.
 * @param address Numeric server IP address.
 * @param port Server UDP port.
 * @param timeout Positive operation timeout in milliseconds.
 * @param stop Optional cancellation token.
 * @return Time sample from a matching server reply.
 */
NtpSample NtpClient::Query(
    std::string_view          address,
    std::uint16_t             port,
    std::chrono::milliseconds timeout,
    Net::StopToken           stop) {
    return QueryAsync(address, port, timeout, stop).get();
}

/**
 * @brief Run an NTP query on the shared I/O reactor.
 * @param address Numeric server IP address copied before returning.
 * @param port Server UDP port.
 * @param timeout Positive operation timeout in milliseconds.
 * @param stop Optional cancellation token.
 * @return Future for the measured network time sample.
 */
std::future<NtpSample> NtpClient::QueryAsync(
    std::string_view          address,
    std::uint16_t             port,
    std::chrono::milliseconds timeout,
    Net::StopToken           stop) {
    return Detail::SubmitFuture<NtpSample>([&](auto completion) {
        StartQuery(address, port, timeout, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param address Numeric server IP address copied before returning.
 * @param onComplete Owned callback for the completed outcome.
 * @param port Server UDP port.
 * @param timeout Positive operation timeout in milliseconds.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> NtpClient::QueryWithCallback(
    std::string_view address,
    AsyncCallback<NtpSample> onComplete,
    std::uint16_t port,
    std::chrono::milliseconds timeout,
    Net::StopToken stop) {
    return Detail::SubmitCallback<NtpSample>(std::move(onComplete), [&](auto completion) {
        StartQuery(address, port, timeout, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param address Numeric server IP address copied before returning.
 * @param port Server UDP port.
 * @param timeout Positive operation timeout in milliseconds.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void NtpClient::StartQuery(
    std::string_view address,
    std::uint16_t port,
    std::chrono::milliseconds timeout,
    Net::StopToken stop,
    Detail::Completion<NtpSample> completion) {
    QueryNtp(std::string(address), port).Start(std::move(completion), Detail::Deadline(timeout), stop);
}

}  // namespace Net
