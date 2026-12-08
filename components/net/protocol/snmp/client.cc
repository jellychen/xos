/**
 * @file client.cc
 * @brief Encodes SNMPv2c GET and decodes a matching single-varbind response.
 */

#include "client.h"
#include "core/completion.h"
#include "core/curl-support.h"
#include "core/datagram.h"
#include "core/error.h"
#include "core/io-task.h"
#include "core/io-wait.h"

#include <charconv>
#include <random>

namespace Net {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

/**
 * @brief Wrap content in a definite-length BER element.
 * @param tag ASN.1 identifier byte.
 * @param content Encoded field content.
 * @return Complete encoded field.
 */
std::string Element(std::uint8_t tag, std::string_view content) {
    std::string result(1, static_cast<char>(tag));
    if (content.size() < 128) {
        result.push_back(static_cast<char>(content.size()));
    } else if (content.size() < 256) {
        result.append({static_cast<char>(0x81), static_cast<char>(content.size())});
    } else {
        result.append(
            {static_cast<char>(0x82),
             static_cast<char>(content.size() >> 8),
             static_cast<char>(content.size())});
    }
    result.append(content);
    return result;
}

/**
 * @brief Consume one BER header and its bounded contents.
 * @param bytes Input advanced past the returned element on success.
 * @return Identifier byte and borrowed value, or an empty optional on malformed input.
 */
std::optional<std::pair<std::uint8_t, std::string_view>> Take(std::string_view& bytes) {
    if (bytes.size() < 2) {
        return std::nullopt;
    }
    const auto  tag    = static_cast<std::uint8_t>(bytes[0]);
    const auto  first  = static_cast<std::uint8_t>(bytes[1]);
    std::size_t length = first;
    bytes.remove_prefix(2);
    if ((first & 0x80) != 0) {
        const auto width = static_cast<std::size_t>(first & 0x7f);
        if (width == 0 || width > 2 || width > bytes.size()) {
            return std::nullopt;
        }
        length = 0;
        for (std::size_t index = 0; index < width; ++index) {
            length = (length << 8) | static_cast<std::uint8_t>(bytes[index]);
        }
        bytes.remove_prefix(width);
    }
    if (length > bytes.size()) {
        return std::nullopt;
    }
    const auto value = bytes.substr(0, length);
    bytes.remove_prefix(length);
    return std::pair{tag, value};
}

/**
 * @brief Consume a BER element only if its identifier matches the expected tag.
 * @param bytes Remaining BER input.
 * @param tag Expected identifier byte.
 * @return Borrowed contents, or an empty optional if the element cannot be read.
 */
std::optional<std::string_view> Take(std::string_view& bytes, std::uint8_t tag) {
    const auto result = Take(bytes);
    if (!result || result->first != tag) {
        return std::nullopt;
    }
    return result->second;
}

/**
 * @brief Consume a BER field that must match a specified tag.
 * @param bytes Remaining BER input.
 * @param tag Expected identifier byte.
 * @return Borrowed field contents.
 * @throws Error If the expected field is not present.
 */
std::string_view Require(std::string_view& bytes, std::uint8_t tag) {
    const auto result = Take(bytes, tag);
    if (!result) {
        throw Error(ErrorKind::TRANSPORT, "Invalid SNMP response");
    }
    return *result;
}

/**
 * @brief Append one base-128 encoded OID arc.
 * @param buffer Destination BER object identifier.
 * @param arc Combined or individual arc value.
 */
void AppendArc(std::string& buffer, std::uint64_t arc) {
    char  encoded[10];
    auto* next = encoded + sizeof(encoded);
    *--next    = static_cast<char>(arc & 0x7f);
    while ((arc >>= 7) != 0) {
        *--next = static_cast<char>((arc & 0x7f) | 0x80);
    }
    buffer.append(next, encoded + sizeof(encoded));
}

/**
 * @brief Parse and encode a dotted numeric object identifier.
 * @param oid Dotted identifier, optionally beginning with a dot.
 * @return BER object identifier content.
 * @throws std::invalid_argument If an arc is missing or invalid.
 */
std::string Oid(std::string_view oid) {
    if (oid.starts_with('.')) {
        oid.remove_prefix(1);
    }
    const auto read = [](std::string_view& rest) {
        const auto    split  = rest.find('.');
        const auto    part   = rest.substr(0, split);
        const auto*   end    = part.data() + part.size();
        std::uint32_t value  = 0;
        const auto    result = std::from_chars(part.data(), end, value);
        if (part.empty() || result.ec != std::errc{} || result.ptr != end) {
            throw std::invalid_argument("Invalid SNMP object identifier");
        }
        rest.remove_prefix(split == std::string_view::npos ? rest.size() : split + 1);
        return value;
    };
    if (oid.empty() || oid.ends_with('.')) {
        throw std::invalid_argument("Invalid SNMP object identifier");
    }
    const auto first  = read(oid);
    const auto second = read(oid);
    if (first > 2 || (first < 2 && second > 39)) {
        throw std::invalid_argument("Invalid SNMP root arcs");
    }
    std::string result;
    AppendArc(result, static_cast<std::uint64_t>(first) * 40 + second);
    for (unsigned int count = 2; !oid.empty(); ++count) {
        if (count == 128) {
            throw std::invalid_argument("SNMP object identifier exceeds 128 arcs");
        }
        AppendArc(result, read(oid));
    }
    return result;
}

/**
 * @brief Encode a positive INTEGER request identifier.
 * @param id Positive 31-bit request identifier.
 * @return Minimal BER INTEGER content.
 */
std::string RequestId(std::uint32_t id) {
    std::string bytes{
        static_cast<char>(id >> 24),
        static_cast<char>(id >> 16),
        static_cast<char>(id >> 8),
        static_cast<char>(id)};
    while (bytes.size() > 1 && bytes[0] == 0 && (static_cast<std::uint8_t>(bytes[1]) & 0x80) == 0) {
        bytes.erase(0, 1);
    }
    return bytes;
}

/**
 * @brief Correlate a UDP reply before interpreting its status and varbind.
 * @param wire Received datagram bytes.
 * @param community Expected SNMPv2c community.
 * @param requestId Expected BER-encoded request identifier.
 * @return Borrowed response fields, or an empty result for uncorrelated traffic.
 */
std::optional<std::string_view>
MatchResponse(std::string_view wire, std::string_view community, std::string_view requestId) {
    auto envelope = Take(wire, 0x30);
    if (!envelope || !wire.empty() || Take(*envelope, 2) != std::string_view("\x01", 1) ||
        Take(*envelope, 4) != community) {
        return std::nullopt;
    }
    auto response = Take(*envelope, 0xa2);
    if (!response || !envelope->empty() || Take(*response, 2) != requestId) {
        return std::nullopt;
    }
    return response;
}

/**
 * @brief Send a read-only GET, with one retry if the deadline allows it.
 * @param address Numeric agent address.
 * @param community Configured read community.
 * @param oid Pre-encoded BER OID.
 * @param port Agent UDP port.
 * @param deadline Total query deadline, including a possible retransmission.
 * @return Operation completing with the reply matching the request and varbind.
 */
Detail::IoTask<SnmpValue> ReadObject(
    std::string address,
    std::string community,
    std::string oid,
    std::uint16_t port,
    Clock::time_point deadline) {
    const auto requestId =
        RequestId(static_cast<std::uint32_t>(std::random_device{}()) & 0x7fffffff);
    const auto request = Element(
        0x30,
        Element(2, std::string_view("\x01", 1)) + Element(4, community) +
            Element(
                0xa0,
                Element(2, requestId) + Element(2, std::string_view("\0", 1)) +
                    Element(2, std::string_view("\0", 1)) +
                    Element(0x30, Element(0x30, Element(6, oid) + Element(5, "")))));
    Detail::Datagram socket(address, port);
    while (!socket.TrySend(request)) {
        co_await Detail::AwaitSocket(socket.Handle(), CURL_WAIT_POLLOUT);
    }
    const auto sentAt    = Clock::now();
    const auto remaining = deadline - sentAt;
    auto       retryAt   = remaining >= 400ms ? sentAt + remaining / 2 : Clock::time_point::max();
    for (;;) {
        const auto received = socket.TryReceive();
        const auto matched = received ? MatchResponse(*received, community, requestId) : std::nullopt;
        if (!matched) {
            if (Clock::now() >= retryAt) {
                // Reuse the request ID so an original reply delayed in transit still matches.
                while (!socket.TrySend(request)) {
                    co_await Detail::AwaitSocket(socket.Handle(), CURL_WAIT_POLLOUT);
                }
                retryAt = Clock::time_point::max();
            }
            auto readable = Detail::AwaitSocket(socket.Handle(), CURL_WAIT_POLLIN);
            readable.wake_ = retryAt;
            co_await readable;
            continue;
        }

        auto       response = *matched;
        const auto status   = Require(response, 2);
        static_cast<void>(Require(response, 2));
        if (status != std::string_view("\0", 1)) {
            throw Error(ErrorKind::TRANSPORT, "SNMP agent returned an error status");
        }
        auto bindings = Require(response, 0x30);
        auto binding  = Require(bindings, 0x30);
        if (!response.empty() || !bindings.empty() || Require(binding, 6) != oid) {
            throw Error(ErrorKind::TRANSPORT, "SNMP response did not match the requested object");
        }
        const auto value = Take(binding);
        if (!value || !binding.empty()) {
            throw Error(ErrorKind::TRANSPORT, "Invalid SNMP varbind value");
        }
        co_return SnmpValue{value->first, std::string(value->second)};
    }
}

}  // namespace

/**
 * @brief Read an SNMP object synchronously.
 * @param address Numeric agent address.
 * @param community Configured read community.
 * @param oid Dotted numeric object identifier.
 * @param port Agent UDP port.
 * @param timeout Positive query timeout in milliseconds.
 * @param stop Optional cancellation token.
 * @return ASN.1 tag and value bytes.
 */
SnmpValue SnmpClient::Get(
    std::string_view          address,
    std::string_view          community,
    std::string_view          oid,
    std::uint16_t             port,
    std::chrono::milliseconds timeout,
    Net::StopToken           stop) {
    return GetAsync(address, community, oid, port, timeout, stop).get();
}

/**
 * @brief Read an SNMP object on the shared I/O reactor.
 * @param address Numeric agent address copied before return.
 * @param community Configured read community copied before return.
 * @param oid Dotted numeric object identifier encoded before return.
 * @param port Agent UDP port.
 * @param timeout Positive query timeout in milliseconds.
 * @param stop Optional cancellation token.
 * @return Future for the ASN.1 value.
 */
std::future<SnmpValue> SnmpClient::GetAsync(
    std::string_view          address,
    std::string_view          community,
    std::string_view          oid,
    std::uint16_t             port,
    std::chrono::milliseconds timeout,
    Net::StopToken           stop) {
    return Detail::SubmitFuture<SnmpValue>([&](auto completion) {
        StartGet(address, community, oid, port, timeout, stop, std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param address Numeric agent address copied before return.
 * @param community SNMPv2c community copied before return.
 * @param oid Dotted OID encoded before return.
 * @param onComplete Owned callback for the completed outcome.
 * @param port Agent's UDP port.
 * @param timeout Positive total query timeout in milliseconds, including any retry.
 * @param stop Optional cancellation token.
 * @return Future for callback dispatch.
 */
std::future<void> SnmpClient::GetWithCallback(
    std::string_view address,
    std::string_view community,
    std::string_view oid,
    AsyncCallback<SnmpValue> onComplete,
    std::uint16_t port,
    std::chrono::milliseconds timeout,
    Net::StopToken stop) {
    return Detail::SubmitCallback<SnmpValue>(std::move(onComplete), [&](auto completion) {
        StartGet(address, community, oid, port, timeout, stop, std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param address Numeric agent address copied before return.
 * @param community SNMPv2c community copied before return.
 * @param oid Dotted OID encoded before return.
 * @param port Agent's UDP port.
 * @param timeout Positive total query timeout in milliseconds, including any retry.
 * @param stop Optional cancellation token.
 * @param completion Owned result endpoint.
 */
void SnmpClient::StartGet(
    std::string_view address,
    std::string_view community,
    std::string_view oid,
    std::uint16_t port,
    std::chrono::milliseconds timeout,
    Net::StopToken stop,
    Detail::Completion<SnmpValue> completion) {
    if (community.empty() || community.size() > 255) {
        throw std::invalid_argument("SNMP community must contain 1 to 255 bytes");
    }
    const auto deadline = Detail::Deadline(timeout);
    ReadObject(std::string(address), std::string(community), Oid(oid), port, deadline)
        .Start(std::move(completion), deadline, stop);
}

}  // namespace Net
