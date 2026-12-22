/**
 * @file wire.cc
 * @brief Implements the memberlist packet and stream formats for modern and legacy peers.
 */

#include "wire.h"
#include "aes-gcm.h"
#include "compression.h"
#include "backend/entropy.h"

#include <algorithm>
#include <limits>

namespace XOS::Memberlist::Detail {

namespace {

// Upstream metadata, local name and advertised version vector receive limits.
constexpr std::size_t kMaxMetadata = 512;
constexpr std::size_t kMaxName     = 4096;
constexpr std::size_t kMaxNodes    = 1024 * 1024;
constexpr auto        kMaxNumber   = std::numeric_limits<std::uint32_t>::max();

/**
 * @brief Returns the wire byte of a message type.
 * @param type Discriminator.
 * @return Integral wire representation.
 */
std::uint8_t Tag(MessageType type) {
    return static_cast<std::uint8_t>(type);
}

/**
 * @brief Returns the significant address octets.
 * @param address IPv4 or IPv6 endpoint.
 * @return A view of the network-order bytes.
 */
std::span<const std::uint8_t> IpBytes(const Address& address) {
    return std::span(address.ip_).first(address.size_);
}

/**
 * @brief Updates the IP portion of an endpoint while preserving its port.
 * @param parser Cursor that tracks invalid input.
 * @param address Target endpoint.
 */
void ReadAddress(MessagePack& parser, Address& address) {
    auto ip = parser.ReadBytes(16);
    if (!ip.empty() && ip.size() != 4 && ip.size() != 16) {
        parser.Reject();
        return;
    }

    // Go frequently encodes an IPv4 address as a 16-byte mapped address.
    if (ip.size() == 16 && ip[10] == 255 && ip[11] == 255 &&
        std::all_of(ip.begin(), ip.begin() + 10, [](auto byte) { return byte == 0; })) {
        ip = ip.subspan(12);
    }
    address.size_ = static_cast<std::uint8_t>(ip.size());
    std::fill(address.ip_.begin(), address.ip_.end(), 0);
    std::copy(ip.begin(), ip.end(), address.ip_.begin());
}

/**
 * @brief Writes a typed field name and its numeric value.
 * @param output Append destination.
 * @param key Memberlist record key.
 * @param value Nonnegative integer to encode.
 */
void Number(Bytes& output, std::string_view key, std::uint64_t value) {
    WriteText(output, key);
    WriteUnsigned(output, value);
}

/**
 * @brief Writes a named boolean field.
 * @param output Append destination.
 * @param key Memberlist record key.
 * @param value Boolean to encode.
 */
void Boolean(Bytes& output, std::string_view key, bool value) {
    WriteText(output, key);
    output.push_back(value ? 0xc3 : 0xc2);
}

/**
 * @brief Writes a named byte array field.
 * @param output Append destination.
 * @param key Memberlist record key.
 * @param value Borrowed bytes.
 */
void Data(Bytes& output, std::string_view key, std::span<const std::uint8_t> value) {
    WriteText(output, key);
    WriteBytes(output, value);
}

/**
 * @brief Writes a named string field.
 * @param output Append destination.
 * @param key Memberlist record key.
 * @param value Borrowed string.
 */
void Text(Bytes& output, std::string_view key, std::string_view value) {
    WriteText(output, key);
    WriteText(output, value);
}

/**
 * @brief Writes fields shared by advertisements and push/pull records.
 * @param output Append destination.
 * @param node Member state to encode.
 * @param stream Whether the record is part of a push/pull snapshot.
 */
void WriteNode(Bytes& output, const Node& node, bool stream) {
    output.push_back(stream ? 0x87 : 0x86);
    Text(output, stream ? "Name" : "Node", node.name_);
    Data(output, "Addr", IpBytes(node.address_));
    Number(output, "Port", node.address_.port_);
    Data(output, "Meta", node.metadata_);
    Number(output, "Incarnation", node.incarnation_);
    Data(output, "Vsn", node.versions_);
    if (stream) {
        Number(output, "State", static_cast<std::uint8_t>(node.state_));
    }
}

/**
 * @brief Decodes a node advertisement or state record.
 * @param parser Cursor at the map header.
 * @param node Output member state.
 */
void ReadNode(MessagePack& parser, Node& node) {
    // An omitted version vector is used by legacy peers.
    node.versions_.fill(0);
    const auto fields = parser.ReadMap();
    for (unsigned index = 0; index < fields && parser.Status() == ParseError::NONE; ++index) {
        const auto key = AsText(parser.ReadBytes(128));
        if (key == "Name" || key == "Node") {
            node.name_ = AsText(parser.ReadBytes(kMaxName));
        } else if (key == "Addr") {
            ReadAddress(parser, node.address_);
        } else if (key == "Port") {
            node.address_.port_ = static_cast<std::uint16_t>(parser.ReadUnsigned(65535));
        } else if (key == "Meta") {
            const auto metadata = parser.ReadBytes(kMaxMetadata);
            node.metadata_.assign(metadata.begin(), metadata.end());
        } else if (key == "Incarnation") {
            node.incarnation_ = static_cast<std::uint32_t>(parser.ReadUnsigned(kMaxNumber));
        } else if (key == "State") {
            node.state_ = static_cast<State>(parser.ReadUnsigned(3));
        } else if (key == "Vsn") {
            const auto versions = parser.ReadBytes(32);
            if (!versions.empty() && versions.size() < node.versions_.size()) {
                parser.Reject();
                return;
            }
            std::copy_n(
                versions.begin(),
                std::min(versions.size(), node.versions_.size()),
                node.versions_.begin());
        } else {
            parser.Skip();
        }
    }
    if (node.name_.empty() || (node.address_.size_ == 0 && node.state_ == State::ALIVE)) {
        parser.Reject();
    }
}

/**
 * @brief Decodes a stream length map and any included state.
 * @param parser Cursor at the map header.
 * @param message Output frame.
 */
void ReadStreamBody(MessagePack& parser, WireMessage& message) {
    // Delay allocation of each node and the user data until enough bytes are parsed.
    std::size_t count  = 0;
    std::size_t size   = 0;
    const auto  fields = parser.ReadMap();
    for (unsigned index = 0; index < fields && parser.Status() == ParseError::NONE; ++index) {
        const auto key = AsText(parser.ReadBytes(128));
        if (key == "Nodes" && message.type_ == MessageType::PUSH_PULL) {
            count = static_cast<std::size_t>(parser.ReadUnsigned(kMaxNodes));
        } else if (key == "Join" && message.type_ == MessageType::PUSH_PULL) {
            message.join_ = parser.ReadBool();
        } else if (
            key == (message.type_ == MessageType::PUSH_PULL ? "UserStateLen" : "UserMsgLen")) {
            size = static_cast<std::size_t>(parser.ReadUnsigned(kMaxStreamBytes));
        } else {
            parser.Skip();
        }
    }

    for (std::size_t index = 0; index < count && parser.Status() == ParseError::NONE; ++index) {
        Node node;
        ReadNode(parser, node);
        if (parser.Status() == ParseError::NONE) {
            message.nodes_.push_back(std::move(node));
        }
    }
    const auto bytes = parser.Take(size);
    message.bytes_.assign(bytes.begin(), bytes.end());
}

/**
 * @brief Reads fields in a ping, acknowledgement, or membership notification.
 * @param parser Cursor at a named record.
 * @param message Output record.
 */
void ReadControl(MessagePack& parser, WireMessage& message) {
    const auto fields = parser.ReadMap();
    for (unsigned index = 0; index < fields && parser.Status() == ParseError::NONE; ++index) {
        const auto key = AsText(parser.ReadBytes(128));
        if (key == "Node") {
            message.node_.name_ = AsText(parser.ReadBytes(kMaxName));
        } else if (key == "From" || key == "SourceNode" || key == "Error") {
            message.from_ = AsText(parser.ReadBytes(kMaxName));
        } else if (key == "SourceAddr") {
            ReadAddress(parser, message.source_);
        } else if (key == "SourcePort") {
            message.source_.port_ = static_cast<std::uint16_t>(parser.ReadUnsigned(65535));
        } else if (key == "Target") {
            ReadAddress(parser, message.target_);
        } else if (key == "Port") {
            message.target_.port_ = static_cast<std::uint16_t>(parser.ReadUnsigned(65535));
        } else if (key == "Nack") {
            message.nack_ = parser.ReadBool();
        } else if (key == "SeqNo") {
            message.sequence_ = static_cast<std::uint32_t>(parser.ReadUnsigned(kMaxNumber));
        } else if (key == "Payload") {
            const auto bytes = parser.ReadBytes(65535);
            message.bytes_.assign(bytes.begin(), bytes.end());
        } else if (key == "Incarnation") {
            message.node_.incarnation_ =
                static_cast<std::uint32_t>(parser.ReadUnsigned(kMaxNumber));
        } else {
            parser.Skip();
        }
    }
}

/**
 * @brief Validates the compression record and expands its message.
 * @param parser Cursor at a named record.
 * @param limit Maximum decoded bytes permitted.
 * @return Uncompressed bytes.
 */
Bytes ReadCompressed(MessagePack& parser, std::size_t limit) {
    std::span<const std::uint8_t> bytes;
    const auto                    fields = parser.ReadMap();
    for (unsigned index = 0; index < fields && parser.Status() == ParseError::NONE; ++index) {
        const auto key = AsText(parser.ReadBytes(128));
        if (key == "Algo") {
            parser.ReadUnsigned(0);
        } else if (key == "Buf") {
            bytes = parser.ReadBytes(kMaxExpandedBytes);
        } else {
            parser.Skip();
        }
    }
    if (parser.Status() != ParseError::NONE) {
        return {};
    }
    auto decoded = Decompress(bytes, limit);
    if (!decoded || decoded->empty()) {
        parser.Reject();
        return {};
    }
    return std::move(*decoded);
}

/**
 * @brief Computes the IEEE CRC32 of a datagram.
 * @param input Unwrapped UDP bytes.
 * @return Checksum in host byte order.
 */
std::uint32_t Crc32(std::span<const std::uint8_t> input) {
    // Generate the reflected lookup table once using the standard polynomial.
    static constexpr auto table = [] {
        std::array<std::uint32_t, 256> values{};
        for (std::uint32_t index = 0; index < values.size(); ++index) {
            auto crc = index;
            for (unsigned bit = 0; bit < 8; ++bit) {
                crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xedb88320U : 0);
            }
            values[index] = crc;
        }
        return values;
    }();
    std::uint32_t crc = 0xffffffffU;
    for (auto byte : input) {
        crc = (crc >> 8) ^ table[(crc ^ byte) & 0xffU];
    }
    return ~crc;
}

/**
 * @brief Views a label as bytes for use as authenticated data.
 * @param label Cluster label.
 * @return Borrowed bytes of the label.
 */
std::span<const std::uint8_t> LabelBytes(const std::string& label) {
    return {reinterpret_cast<const std::uint8_t*>(label.data()), label.size()};
}

/**
 * @brief Applies memberlist's encryption version, nonce, ciphertext and tag framing.
 * @param message Owned plain frame.
 * @param config Cluster label, primary key and randomness provider.
 * @param stream Whether to include the stream type and network-order length.
 * @return Encrypted frame or empty bytes when encryption fails.
 */
Bytes Encrypt(Bytes&& message, const Config& config, bool stream) {
    const bool pad = config.protocol_version_ == 1;
    if (pad) {
        const auto padding = static_cast<std::uint8_t>(16 - message.size() % 16);
        message.insert(message.end(), padding, padding);
    }
    std::array<std::uint8_t, 12> nonce{};
    if (!(config.random_bytes_ ? config.random_bytes_(nonce) : FillEntropy(nonce))) {
        return {};
    }

    // UDP authenticates its label. TCP also authenticates the type and four-byte length.
    Bytes header;
    if (stream) {
        header.push_back(Tag(MessageType::ENCRYPTED));
        AppendBig(header, message.size() + 29, 4);
    }
    auto       aad   = header;
    const auto label = LabelBytes(config.label_);
    aad.insert(aad.end(), label.begin(), label.end());
    const auto encrypted = Seal(config.keys_.front(), nonce, message, aad);
    if (!encrypted) {
        return {};
    }
    header.push_back(pad ? 0 : 1);
    header.insert(header.end(), nonce.begin(), nonce.end());
    header.insert(header.end(), encrypted->begin(), encrypted->end());
    return header;
}

/**
 * @brief Authenticates the wire payload against the configured keyring.
 * @param input Complete version, nonce, encrypted payload and tag.
 * @param config Permitted active and retired encryption keys.
 * @param aad Associated data built from the framing.
 * @return Authenticated unpadded bytes, or nullopt.
 */
std::optional<Bytes> Decrypt(
    std::span<const std::uint8_t> input,
    const Config&                 config,
    std::span<const std::uint8_t> aad) {
    if (input.size() < 29 || input.front() > 1) {
        return std::nullopt;
    }
    const auto version = input.front();
    for (const auto& key : config.keys_) {
        auto plaintext = Open(key, input.subspan<1, 12>(), input.subspan(13), aad);
        if (!plaintext) {
            continue;
        }
        if (version == 0) {
            // Legacy v0 uses PKCS#7 even though GCM can encrypt partial blocks.
            if (plaintext->empty() || plaintext->size() % 16 != 0) {
                return std::nullopt;
            }
            const auto padding = plaintext->back();
            if (padding == 0 || padding > 16 ||
                !std::all_of(plaintext->end() - padding, plaintext->end(), [&](auto byte) {
                    return byte == padding;
                })) {
                return std::nullopt;
            }
            plaintext->resize(plaintext->size() - padding);
        }
        return plaintext;
    }
    return std::nullopt;
}

/**
 * @brief Encodes common fields for direct and indirect probes.
 * @param output Append destination.
 * @param message Probe data.
 */
void WritePing(Bytes& output, const WireMessage& message) {
    const bool indirect = message.type_ == MessageType::INDIRECT;
    output.push_back(indirect ? 0x88 : 0x85);
    Text(output, "Node", message.node_.name_);
    Number(output, "SeqNo", message.sequence_);
    Data(output, "SourceAddr", IpBytes(message.source_));
    Number(output, "SourcePort", message.source_.port_);
    Text(output, "SourceNode", message.from_);
    if (indirect) {
        Data(output, "Target", IpBytes(message.target_));
        Number(output, "Port", message.target_.port_);
        Boolean(output, "Nack", message.nack_);
    }
}

}

/**
 * @brief Encodes one memberlist message as a type and payload.
 * @param message Parameter fields and optional payload.
 * @param stream True for TCP application framing.
 * @return Wire representation before wrappers.
 */
Bytes Encode(const WireMessage& message, bool stream) {
    Bytes output{Tag(message.type_)};
    switch (message.type_) {
    case MessageType::PING:
    case MessageType::INDIRECT: WritePing(output, message); break;
    case MessageType::ACK:
    case MessageType::NACK:
        output.push_back(message.type_ == MessageType::ACK ? 0x82 : 0x81);
        Number(output, "SeqNo", message.sequence_);
        if (message.type_ == MessageType::ACK) {
            Data(output, "Payload", message.bytes_);
        }
        break;
    case MessageType::ALIVE: WriteNode(output, message.node_, false); break;
    case MessageType::DEAD:
    case MessageType::SUSPECT:
        output.push_back(0x83);
        Number(output, "Incarnation", message.node_.incarnation_);
        Text(output, "Node", message.node_.name_);
        Text(output, "From", message.from_);
        break;
    case MessageType::PUSH_PULL:
        output.push_back(0x83);
        Number(output, "Nodes", message.nodes_.size());
        Number(output, "UserStateLen", message.bytes_.size());
        Boolean(output, "Join", message.join_);
        for (const auto& node : message.nodes_) {
            WriteNode(output, node, true);
        }
        output.insert(output.end(), message.bytes_.begin(), message.bytes_.end());
        break;
    case MessageType::USER:
        if (stream) {
            output.push_back(0x81);
            Number(output, "UserMsgLen", message.bytes_.size());
        }
        output.insert(output.end(), message.bytes_.begin(), message.bytes_.end());
        break;
    case MessageType::REMOTE_ERR:
        output.push_back(0x81);
        Text(output, "Error", message.from_);
        break;
    case MessageType::COMPOUND:
        output.push_back(static_cast<std::uint8_t>(message.messages_.size()));
        for (const auto& part : message.messages_) {
            AppendBig(output, part.size(), 2);
        }
        for (const auto& part : message.messages_) {
            output.insert(output.end(), part.begin(), part.end());
        }
        break;
    default: return {};
    }
    return output;
}

/**
 * @brief Decodes one message while distinguishing truncation from bad wire data.
 * @param input Entire message or the currently available prefix.
 * @param stream True when framing is for TCP.
 * @param status Output status of the complete decode.
 * @param depth Current recursive wrapper depth.
 * @return Parsed message when status is NONE.
 */
WireMessage
Decode(std::span<const std::uint8_t> input, bool stream, ParseError& status, unsigned depth) {
    status = ParseError::INVALID;
    if (depth >= 3) {
        return {};
    }
    if (input.empty()) {
        status = ParseError::INCOMPLETE;
        return {};
    }

    MessagePack parser(input);
    WireMessage message{};
    message.type_ = static_cast<MessageType>(parser.ReadByte());
    switch (message.type_) {
    case MessageType::COMPRESSED: {
        auto decoded = ReadCompressed(parser, stream ? kMaxExpandedBytes : 65535);
        if (parser.Status() != ParseError::NONE) {
            status = parser.Status();
            return {};
        }
        if (!parser.IsEmpty()) {
            return {};
        }
        auto inner = Decode(decoded, stream, status, depth + 1);
        if (status == ParseError::INCOMPLETE) {
            status = ParseError::INVALID;
        }
        return inner;
    }
    case MessageType::ALIVE:
        if (stream) {
            return {};
        }
        ReadNode(parser, message.node_);
        break;
    case MessageType::PING:
    case MessageType::ACK:
    case MessageType::REMOTE_ERR: ReadControl(parser, message); break;
    case MessageType::NACK:
    case MessageType::INDIRECT:
    case MessageType::SUSPECT:
    case MessageType::DEAD:
        if (stream) {
            return {};
        }
        ReadControl(parser, message);
        break;
    case MessageType::PUSH_PULL:
        if (!stream) {
            return {};
        }
        ReadStreamBody(parser, message);
        break;
    case MessageType::USER:
        if (stream) {
            ReadStreamBody(parser, message);
        } else {
            message.bytes_.assign(input.begin() + 1, input.end());
            status = ParseError::NONE;
            return message;
        }
        break;
    case MessageType::COMPOUND: {
        if (stream) {
            return {};
        }
        const auto count   = parser.ReadByte();
        const auto lengths = parser.Take(count * 2);
        for (unsigned index = 0; index < count && parser.Status() == ParseError::NONE; ++index) {
            const auto size = (lengths[index * 2] << 8) | lengths[index * 2 + 1];
            const auto part = parser.Take(size);
            if (parser.Status() == ParseError::NONE) {
                message.messages_.emplace_back(part.begin(), part.end());
            }
        }
        break;
    }
    default: return {};
    }
    status = parser.Status();
    if (status == ParseError::NONE && !parser.IsEmpty()) {
        status = ParseError::INVALID;
    }
    return message;
}

/**
 * @brief Applies the optional checksums, compression and label prefix in wire order.
 * @param message Raw message moved into its wrapper.
 * @param config Cluster settings.
 * @param stream True for TCP.
 * @param response True for a response inheriting its request label.
 * @return Transport-formatted bytes.
 */
Bytes Wrap(Bytes&& message, const Config& config, bool stream, bool response) {
    if (config.enable_compression_ && message.size() > 24) {
        // A full wrapper needs at most 17 bytes beyond the compressed stream.
        const auto compressed = Compress(message, message.size() - 17);
        if (!compressed.empty()) {
            Bytes wrapper{Tag(MessageType::COMPRESSED), 0x82};
            Number(wrapper, "Algo", 0);
            Data(wrapper, "Buf", compressed);
            if (wrapper.size() < message.size()) {
                message = std::move(wrapper);
            }
        }
    }

    // Version 5 peers understand the CRC framing. Earlier outgoing protocol versions omit it.
    if (!stream && config.protocol_version_ >= 5) {
        Bytes wrapper{Tag(MessageType::CHECKSUM)};
        AppendBig(wrapper, Crc32(message), 4);
        wrapper.insert(wrapper.end(), message.begin(), message.end());
        message = std::move(wrapper);
    }
    if (!config.keys_.empty() && config.verify_outgoing_) {
        message = Encrypt(std::move(message), config, stream);
        if (message.empty()) {
            return {};
        }
    }
    if (config.label_.empty() || response) {
        return std::move(message);
    }
    Bytes labeled{Tag(MessageType::LABEL), static_cast<std::uint8_t>(config.label_.size())};
    labeled.insert(labeled.end(), config.label_.begin(), config.label_.end());
    labeled.insert(labeled.end(), message.begin(), message.end());
    return labeled;
}

/**
 * @brief Validates outer framing and decodes its message.
 * @param input Borrowed wire bytes.
 * @param config Cluster label, keys and verification policy.
 * @param stream True for TCP.
 * @param response True for a reply inheriting the stream label.
 * @param status Output framing and decoding status.
 * @return Decoded message when status is NONE.
 */
WireMessage Unwrap(
    std::span<const std::uint8_t> input,
    const Config&                 config,
    bool                          stream,
    bool                          response,
    ParseError&                   status) {
    status = ParseError::INVALID;
    if (input.empty()) {
        status = ParseError::INCOMPLETE;
        return {};
    }

    // Only the requester emits a TCP label header. The reply inherits the label.
    if (!response) {
        std::string_view label;
        if (input.front() == Tag(MessageType::LABEL)) {
            if (config.skip_inbound_label_check_) {
                return {};
            }
            MessagePack header(input.subspan(1));
            const auto  length = header.ReadByte();
            label              = AsText(header.Take(length));
            if (header.Status() != ParseError::NONE) {
                status = header.Status();
                return {};
            }
            if (length == 0) {
                return {};
            }
            input = input.subspan(length + 2);
        } else if (config.skip_inbound_label_check_) {
            label = config.label_;
        }
        if (label != config.label_) {
            return {};
        }
    }
    if (input.empty()) {
        status = ParseError::INCOMPLETE;
        return {};
    }

    std::optional<Bytes> plaintext;
    if (stream && input.front() == Tag(MessageType::ENCRYPTED)) {
        if (config.keys_.empty()) {
            return {};
        }
        MessagePack parser(input);
        const auto  prefix = parser.Take(5);
        if (parser.Status() != ParseError::NONE) {
            status = parser.Status();
            return {};
        }
        std::size_t length = 0;
        for (auto byte : prefix.subspan(1)) {
            length = (length << 8) | byte;
        }
        if (length < 29 || length > kMaxStreamBytes) {
            return {};
        }
        const auto body = parser.Take(length);
        if (parser.Status() != ParseError::NONE) {
            status = parser.Status();
            return {};
        }
        if (!parser.IsEmpty()) {
            return {};
        }
        Bytes      aad(prefix.begin(), prefix.end());
        const auto label = LabelBytes(config.label_);
        aad.insert(aad.end(), label.begin(), label.end());
        plaintext = Decrypt(body, config, aad);
        if (!plaintext || plaintext->empty()) {
            return {};
        }

        auto message = Decode(*plaintext, true, status);
        if (status == ParseError::INCOMPLETE) {
            status = ParseError::INVALID;
        }
        return message;
    }
    if (!config.keys_.empty()) {
        if (!stream) {
            plaintext = Decrypt(input, config, LabelBytes(config.label_));
            if (plaintext) {
                input = *plaintext;
            }
        }
        if (!plaintext && config.verify_incoming_) {
            return {};
        }
    }

    if (!stream && !input.empty() && input.front() == Tag(MessageType::CHECKSUM)) {
        if (input.size() < 5) {
            status = ParseError::INCOMPLETE;
            return {};
        }
        std::uint32_t expected = 0;
        for (auto byte : input.subspan(1, 4)) {
            expected = (expected << 8) | byte;
        }
        input = input.subspan(5);
        if (Crc32(input) != expected) {
            return {};
        }
    }
    return Decode(input, stream, status);
}

}
