/**
 * @file client.cc
 * @brief DNS wire encoding and checked response decoding over HTTPS.
 */

#include "client.h"
#include "core/completion.h"
#include "protocol/http/client-impl.h"
#include "protocol/http/fields.h"
#include "core/url.h"
#include "common/strings/ascii.h"

#include <algorithm>
#include <charconv>
#include <limits>

namespace Net {
namespace {

/**
 * @brief DNS over HTTPS media type and maximum message size defined by RFC 8484.
 */
constexpr std::string_view kMediaType    = "application/dns-message";
constexpr std::size_t      kMessageLimit = 65535;

/**
 * @brief Report a malformed DNS response to the caller.
 * @throws Error With a DNS transport diagnostic.
 */
[[noreturn]] void Malformed() {
    throw Error(ErrorKind::TRANSPORT, "Invalid DNS response");
}

/**
 * @brief Read a DNS field without sign extension from the byte buffer.
 * @param wire DNS wire data.
 * @param offset Field offset in the buffer.
 * @return Byte as an unsigned integer.
 */
unsigned int Byte(std::string_view wire, std::size_t offset) {
    return static_cast<unsigned char>(wire[offset]);
}

/**
 * @brief Read an unsigned DNS field in network byte order.
 * @param wire DNS byte range containing the field.
 * @param offset Starting byte offset.
 * @return Decoded host-order value.
 */
std::uint16_t Number16(std::string_view wire, std::size_t offset) {
    return static_cast<std::uint16_t>((Byte(wire, offset) << 8) | Byte(wire, offset + 1));
}

/**
 * @brief Check whether records of this type have a supported decoder.
 * @param type DNS resource record type.
 * @return True if the type is supported.
 */
bool Supported(DnsType type) {
    switch (type) {
    case DnsType::A:
    case DnsType::AAAA:
    case DnsType::NS:
    case DnsType::CNAME:
    case DnsType::PTR:
    case DnsType::MX:
    case DnsType::TXT:
    case DnsType::SRV:   return true;
    }
    return false;
}

/**
 * @brief Check whether a byte can be used literally in a DNS presentation name.
 * @param value Label byte to check.
 * @return True for letters, digits, hyphen or underscore.
 */
bool LiteralLabelByte(char value) {
    const auto lower = XOS::Common::LowerAscii(value);
    return (lower >= 'a' && lower <= 'z') || (value >= '0' && value <= '9') || value == '-' ||
           value == '_';
}

/**
 * @brief Encode a DNS query containing one question and requesting recursive resolution.
 * @param name ASCII name in presentation form, with an optional final dot.
 * @param type Supported DNS resource record type.
 * @return DNS message suitable for a DoH POST body.
 * @throws std::invalid_argument If the name or type is invalid.
 */
std::string Query(std::string_view name, DnsType type) {
    if (!Supported(type) || name.empty()) {
        throw std::invalid_argument("Invalid DNS question");
    }
    if (name.ends_with('.')) {
        name.remove_suffix(1);
    }
    if (name.size() > 253 || name.ends_with('.')) {
        throw std::invalid_argument("Invalid DNS name length or empty label");
    }

    std::string wire(12, '\0');
    wire[2] = 1;  // Recursion desired.
    wire[5] = 1;  // One question.
    while (!name.empty()) {
        const auto dot   = name.find('.');
        const auto label = name.substr(0, dot);
        if (label.empty() || label.size() > 63 ||
            !std::all_of(label.begin(), label.end(), LiteralLabelByte)) {
            throw std::invalid_argument("Invalid DNS label");
        }
        wire.push_back(static_cast<char>(label.size()));
        wire.append(label);
        name.remove_prefix(dot == std::string_view::npos ? name.size() : dot + 1);
    }
    const auto value = static_cast<std::uint16_t>(type);
    wire.append({0, static_cast<char>(value >> 8), static_cast<char>(value & 0xff), 0, 1});
    return wire;
}

/**
 * @brief Decode a potentially compressed DNS name without reading beyond its enclosing field.
 * @param wire Entire DNS message, used to resolve compression pointers.
 * @param offset Starting offset, advanced past the encoded name.
 * @param limit End of the field containing the original encoded name.
 * @return Name in DNS presentation form.
 * @throws Error If the name or a compression pointer is invalid.
 */
std::string Name(std::string_view wire, std::size_t& offset, std::size_t limit) {
    std::string result;
    auto        position     = offset;
    std::size_t expandedSize = 1;
    std::size_t jumps        = 0;
    bool        jumped       = false;
    for (;;) {
        if (position >= limit) {
            Malformed();
        }
        const auto start = position;
        const auto size  = Byte(wire, position++);
        if ((size & 0xc0) == 0xc0) {
            if (position >= limit || ++jumps > 128) {
                Malformed();
            }
            const auto destination =
                static_cast<std::size_t>(((size & 0x3f) << 8) | Byte(wire, position++));
            if (destination < 12 || destination >= start) {
                Malformed();
            }
            if (!jumped) {
                offset = position;
                jumped = true;
            }
            position = destination;
            limit    = start;
            continue;
        }
        if (size == 0) {
            if (!jumped) {
                offset = position;
            }
            return result.empty() ? "." : std::move(result);
        }
        if (size > 63 || size > limit - position || expandedSize + size + 1 > 255) {
            Malformed();
        }

        if (!result.empty()) {
            result.push_back('.');
        }
        for (const char value : wire.substr(position, size)) {
            if (LiteralLabelByte(value)) {
                result.push_back(value);
            } else {
                const auto byte = static_cast<unsigned char>(value);
                result.push_back('\\');
                result.push_back(static_cast<char>('0' + byte / 100));
                result.push_back(static_cast<char>('0' + (byte / 10) % 10));
                result.push_back(static_cast<char>('0' + byte % 10));
            }
        }
        position += size;
        expandedSize += size + 1;
    }
}

/**
 * @brief Convert an IPv4 or IPv6 address to presentation text.
 * @param data Exactly four IPv4 or sixteen IPv6 bytes.
 * @param type Address record type.
 * @return Numeric address without a hostname lookup.
 */
std::string Address(std::string_view data, DnsType type) {
    std::string       result;
    const std::size_t step = type == DnsType::A ? 1 : 2;
    if (data.size() != (step == 1 ? 4u : 16u)) {
        Malformed();
    }
    for (std::size_t offset = 0; offset < data.size(); offset += step) {
        if (offset != 0) {
            result.push_back(step == 1 ? '.' : ':');
        }
        char digits[4];
        const auto [end, code] = std::to_chars(
            digits,
            digits + sizeof(digits),
            step == 1 ? Byte(data, offset) : Number16(data, offset),
            step == 1 ? 10 : 16);
        if (code != std::errc{}) {
            Malformed();
        }
        result.append(digits, end);
    }
    return result;
}

/**
 * @brief Decode address, name, text and service values for a supported DNS record.
 * @param wire Complete DNS response providing compression targets.
 * @param type Wire record type.
 * @param offset Start of the record data.
 * @param end First byte after the record data.
 * @return Decoded record value in presentation form, or raw text bytes for TXT.
 */
std::string RecordValue(std::string_view wire, DnsType type, std::size_t offset, std::size_t end) {
    if (type == DnsType::A || type == DnsType::AAAA) {
        return Address(wire.substr(offset, end - offset), type);
    }
    std::string value;
    if (type == DnsType::TXT) {
        if (offset == end) {
            Malformed();
        }
        while (offset < end) {
            const auto count = Byte(wire, offset++);
            if (count > end - offset) {
                Malformed();
            }
            value.append(wire.substr(offset, count));
            offset += count;
        }
        return value;
    }

    const auto fields = type == DnsType::MX ? 1u : type == DnsType::SRV ? 3u : 0u;
    if (end - offset < fields * 2) {
        Malformed();
    }
    for (unsigned int field = 0; field < fields; ++field) {
        value.append(std::to_string(Number16(wire, offset))).push_back(' ');
        offset += 2;
    }
    value.append(Name(wire, offset, end));
    if (offset != end) {
        Malformed();
    }
    return value;
}

/**
 * @brief Parse a DNS response after validating its HTTP media type and echoed question.
 * @param response Successful HTTP response from the resolver.
 * @param query Original DNS query wire data.
 * @return DNS response code and supported answer records.
 */
DnsResponse ParseResponse(const Response& response, std::string_view query) {
    auto media = response.Header("Content-Type");
    media      = XOS::Common::TrimAsciiWhitespace(media.substr(0, media.find(';')));
    if (!XOS::Common::EqualsIgnoreAsciiCase(media, kMediaType)) {
        throw Error(ErrorKind::TRANSPORT, "Unexpected DNS over HTTPS response media type");
    }

    const std::string_view wire(response.body_);
    if (wire.size() < 12 || Number16(wire, 0) != 0 || Number16(wire, 4) != 1) {
        Malformed();
    }
    const auto flags = Number16(wire, 2);
    if ((flags & 0xfa00) != 0x8000) {
        Malformed();
    }
    std::size_t offset   = 12;
    std::size_t original = 12;
    const auto  name     = Name(wire, offset, wire.size());
    const auto  expected = Name(query, original, query.size());
    if (wire.size() - offset < 4 || !XOS::Common::EqualsIgnoreAsciiCase(name, expected) ||
        wire.substr(offset, 4) != query.substr(original, 4)) {
        Malformed();
    }
    offset += 4;

    std::uint32_t age       = 0;
    const auto    ageHeader = XOS::Common::TrimAsciiWhitespace(response.Header("Age"));
    if (!ageHeader.empty()) {
        const auto [end, code] =
            std::from_chars(ageHeader.data(), ageHeader.data() + ageHeader.size(), age);
        if (end != ageHeader.data() + ageHeader.size()) {
            age = 0;
        } else if (code == std::errc::result_out_of_range) {
            age = std::numeric_limits<std::uint32_t>::max();
        }
    }

    DnsResponse decoded;
    decoded.response_code_ = flags & 0x0f;
    const auto answers     = static_cast<std::size_t>(Number16(wire, 6));
    const auto records     = answers + Number16(wire, 8) + Number16(wire, 10);
    for (std::size_t index = 0; index < records; ++index) {
        auto owner = Name(wire, offset, wire.size());
        if (wire.size() - offset < 10) {
            Malformed();
        }
        const auto type        = Number16(wire, offset);
        const auto recordClass = Number16(wire, offset + 2);
        const auto ttl         = (static_cast<std::uint32_t>(Number16(wire, offset + 4)) << 16) |
                                 Number16(wire, offset + 6);
        const auto length      = Number16(wire, offset + 8);
        offset += 10;
        if (length > wire.size() - offset) {
            Malformed();
        }
        const auto end        = offset + length;
        const auto recordType = static_cast<DnsType>(type);
        if (index < answers && recordClass == 1 && Supported(recordType)) {
            decoded.answers_.push_back(
                {std::move(owner),
                 recordType,
                 ttl - std::min(ttl, age),
                 RecordValue(wire, recordType, offset, end)});
        } else if (type == 41 && index >= answers + Number16(wire, 8)) {
            decoded.response_code_ |= static_cast<std::uint16_t>((ttl >> 24) << 4);
        }
        offset = end;
    }
    if (offset != wire.size()) {
        Malformed();
    }
    return decoded;
}

}  // namespace

/**
 * @brief Retains one resolver and its reusable HTTP client.
 */
struct DnsClient::Impl {
    /**
     * @brief Initialize a TLS-only resolver.
     * @param endpoint Absolute HTTPS URL.
     * @param options HTTP transport settings.
     */
    Impl(const Url& endpoint, ClientOptions options)
        : endpoint_(endpoint.String()), client_(std::make_shared<Client::Impl>(std::move(options))) {
    }

    /**
     * @brief Apply the transport requirements for a DNS wire POST.
     * @param options Per-query transport settings to update.
     */
    static void Configure(RequestOptions& options) {
        std::erase_if(options.headers_, [](const auto& header) {
            return Detail::SameHeaderName(header.first, "Content-Type") ||
                   Detail::SameHeaderName(header.first, "Accept");
        });
        options.headers_.emplace_back("Content-Type", kMediaType);
        options.headers_.emplace_back("Accept", kMediaType);
        options.follow_redirects_    = false;
        options.throw_on_http_error_ = true;
        options.max_response_body_bytes_ =
            std::min(options.max_response_body_bytes_.value_or(kMessageLimit), kMessageLimit);
    }

    /**
     * @brief Absolute HTTPS DNS endpoint.
     */
    std::string endpoint_;

    /**
     * @brief HTTP client that owns reusable connection state.
     */
    std::shared_ptr<Client::Impl> client_;
};

/**
 * @brief Configure the resolver and its TLS transport.
 * @param endpoint Absolute HTTPS resolver URL.
 * @param options HTTP transport settings.
 * @throws std::invalid_argument If the supplied service is not an HTTPS endpoint.
 */
DnsClient::DnsClient(std::string_view endpoint, ClientOptions options) {
    const Url url(endpoint);
    if (url.Scheme() != "https" || endpoint.find('#') != std::string_view::npos) {
        throw std::invalid_argument("DNS over HTTPS requires an HTTPS endpoint without a fragment");
    }
    impl_ = std::make_shared<Impl>(url, std::move(options));
}

/**
 * @brief Resolve one DNS question synchronously.
 * @param name ASCII name or IDNA A-label form.
 * @param type Requested DNS record type.
 * @param options Per-query HTTP configuration.
 * @return DNS result.
 */
DnsResponse DnsClient::Resolve(std::string_view name, DnsType type, RequestOptions options) const {
    const auto query = Query(name, type);
    Impl::Configure(options);
    return ParseResponse(
        impl_->client_->RequestAsync(Method::POST, impl_->endpoint_, query, std::move(options)).get(),
        query);
}

/**
 * @brief Resolve one DNS question asynchronously.
 * @param name ASCII name encoded before returning.
 * @param type Requested DNS record type.
 * @param options Per-query HTTP configuration.
 * @return Future for the DNS result.
 */
std::future<DnsResponse>
DnsClient::ResolveAsync(std::string_view name, DnsType type, RequestOptions options) const {
    return Detail::SubmitFuture<DnsResponse>([&](auto completion) {
        StartResolve(name, type, std::move(options), std::move(completion));
    });
}

/**
 * @brief Submit the operation and dispatch its result on the shared Net callback thread.
 * @param name ASCII domain name encoded before returning.
 * @param onComplete Owned callback for the completed outcome.
 * @param type Requested record type.
 * @param options Per-query HTTP deadline, cancellation and headers.
 * @return Future for callback dispatch.
 */
std::future<void> DnsClient::ResolveWithCallback(
    std::string_view name,
    AsyncCallback<DnsResponse> onComplete,
    DnsType type,
    RequestOptions options) const {
    return Detail::SubmitCallback<DnsResponse>(std::move(onComplete), [&](auto completion) {
        StartResolve(name, type, std::move(options), std::move(completion));
    });
}

/**
 * @brief Submit with the selected completion.
 * @param name ASCII domain name encoded before returning.
 * @param type Requested record type.
 * @param options Per-query HTTP deadline, cancellation and headers.
 * @param completion Owned result endpoint.
 */
void DnsClient::StartResolve(
    std::string_view name,
    DnsType type,
    RequestOptions options,
    Detail::Completion<DnsResponse> completion) const {
    auto query = Query(name, type);
    Impl::Configure(options);
    auto target = std::make_shared<Detail::Completion<DnsResponse>>(std::move(completion));
    impl_->client_->RequestWithHandler(
        Method::POST, impl_->endpoint_, query, std::move(options),
        [target, query](Response response, std::exception_ptr failure) noexcept {
            if (!failure) {
                try {
                    target->set_value(ParseResponse(response, query));
                    return;
                } catch (...) {
                    failure = std::current_exception();
                }
            }
            target->set_exception(std::move(failure));
        });
}

}  // namespace Net
