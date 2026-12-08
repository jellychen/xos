/**
 * @file mqtt-tests.cc
 * @brief Checks MQTT clean sessions, subscriptions and packet boundaries.
 */

#include "protocol-tests.h"

#include "../../components/service/protocol/mqtt/mqtt.h"

namespace XOS::Service::Tests {
namespace {

using namespace std::string_view_literals;

std::string Packet(unsigned type, std::string_view body = {}) {
    std::string packet(1, static_cast<char>(type));
    std::size_t size = body.size();
    do {
        const auto digit = size % 128;
        size /= 128;
        packet.push_back(static_cast<char>(digit | (size == 0 ? 0U : 0x80U)));
    } while (size != 0);
    packet.append(body);
    return packet;
}

std::string Value(std::string_view text) {
    std::string value{static_cast<char>(text.size() >> 8), static_cast<char>(text.size())};
    value.append(text);
    return value;
}

}  // namespace

void TestMqtt() {
    using Detail::MatchesMqtt;
    Check(MatchesMqtt("sensor/+/reading", "sensor/kitchen/reading"), "single level wildcard");
    Check(!MatchesMqtt("sensor/+/reading", "sensor/kitchen"), "missing topic level");
    Check(!MatchesMqtt("sensor/+", "sensor/kitchen/reading"), "extra topic level");
    Check(MatchesMqtt("sensor/#", "sensor"), "wildcard matches zero additional levels");
    Check(MatchesMqtt("sensor/#", "sensor/kitchen/reading"), "multilevel wildcard");
    Check(MatchesMqtt("#", "sensor"), "root wildcard");
    Check(
        !MatchesMqtt("#", "$SYS/status") && !MatchesMqtt("+/status", "$SYS/status"),
        "wildcard does not match reserved roots");
    Check(MatchesMqtt("$SYS/#", "$SYS/status"), "explicit reserved root filter");
    Check(!MatchesMqtt("other/#", "sensor"), "different root");

    constexpr auto kConnect    = "\0\x04MQTT\x04\x02\0\x3c\0\x01x"sv;
    const auto     checkPacket = [&](std::string                         input,
                                 bool                                connected,
                                 std::string_view                    reply,
                                 bool                                closes,
                                 const EventLoop::MqttAuthenticator& auth = {}) {
        Detail::MqttState state;
        state.connected_ = connected;
        std::string output;
        Check(
            Detail::ProcessMqtt(
                state,
                input,
                output,
                auth,
                [](auto, auto) { Check(false, "rejected packet must not publish"); }) == closes,
            "MQTT disconnect result");
        Check(output == reply, "MQTT packet reply");
    };
    checkPacket(Packet(0xc0), false, "", true);
    checkPacket(Packet(0x10, ""), false, "", true);
    checkPacket(Packet(0x10, "\0\x05MQTT"sv), false, "", true);
    checkPacket(Packet(0x10, "\0\x04nope\x04\x02\0\x3c\0\x01x"sv), false, "", true);
    checkPacket(Packet(0x10, "\0\x04MQTT"sv), false, "", true);
    auto connect = std::string(kConnect);
    connect[6]   = 3;
    checkPacket(Packet(0x10, connect), false, "\x20\x02\0\x01"sv, true);
    connect    = kConnect;
    connect[7] = 0;
    checkPacket(Packet(0x10, connect), false, "\x20\x02\0\x02"sv, true);
    connect[7] = 0x42;
    checkPacket(Packet(0x10, connect), false, "\x20\x02\0\x02"sv, true);
    connect = kConnect;
    connect.resize(10);
    checkPacket(Packet(0x10, connect), false, "\x20\x02\0\x02"sv, true);
    checkPacket(
        Packet(0x10, connect + Value(std::string(129, 'x'))), false, "\x20\x02\0\x02"sv, true);
    checkPacket(Packet(0x10, std::string(kConnect) + "x"), false, "", true);
    connect    = kConnect;
    connect[7] = static_cast<char>(0x82);
    checkPacket(Packet(0x10, connect), false, "", true);
    connect[7] = static_cast<char>(0xc2);
    checkPacket(Packet(0x10, connect + Value("user")), false, "", true);
    checkPacket(
        Packet(0x10, connect + Value("user") + Value("\0\xff"sv)),
        false,
        "\x20\x02\0\0"sv,
        false,
        [](auto user, auto password) {
            Check(user == "user" && password == "\0\xff"sv, "binary password");
            return true;
        });
    checkPacket(Packet(0x10, kConnect), false, "\x20\x02\0\0"sv, false);

    for (const auto frame :
         {"\xc0\x80\0"sv,
          "\xc0\x80\x80\x80\x80\0"sv,
          "\xc0\x80\x80\x80\0"sv,
          "\xc0\x81\x80\x40"sv}) {
        checkPacket(std::string(frame), true, "", true);
    }
    for (const auto type : {0x31U, 0x34U, 0x38U}) {
        checkPacket(Packet(type, Value("a")), true, "", true);
    }
    checkPacket(Packet(0x30, ""), true, "", true);
    checkPacket(Packet(0x30, Value("")), true, "", true);
    checkPacket(Packet(0x30, Value("\0"sv)), true, "", true);
    checkPacket(Packet(0x30, Value("\xff"sv)), true, "", true);
    checkPacket(Packet(0x30, Value("a/+")), true, "", true);
    checkPacket(Packet(0x32, Value("a")), true, "", true);
    checkPacket(Packet(0x32, Value("a") + std::string("\0\0"sv)), true, "", true);
    checkPacket(Packet(0x82), true, "", true);
    checkPacket(Packet(0x82, "\0\0x"sv), true, "", true);
    checkPacket(Packet(0x82, "\0\x01"sv), true, "", true);
    const auto id = std::string("\0\x01"sv);
    checkPacket(Packet(0x82, id + std::string("\0\x01"sv)), true, "", true);
    checkPacket(Packet(0x82, id + Value("a")), true, "", true);
    checkPacket(Packet(0x82, id + Value("a") + '\x03'), true, "", true);
    for (const auto filter : {"", "a+", "+a", "#/a"}) {
        checkPacket(Packet(0x82, id + Value(filter) + '\0'), true, "\x90\x03\0\x01\x80"sv, false);
    }
    checkPacket(Packet(0xa2, id + Value("a+")), true, "", true);
    checkPacket(Packet(0xc0, "surplus"), true, "", true);
    checkPacket(Packet(0xe0), true, "", true);

    Detail::MqttState state;
    std::string       input("\x10\x80"sv);
    std::string       output;
    const auto        publish = [](std::string_view topic, std::string_view payload) {
        Check(topic == "a/b" && payload == "test", "QoS 0 publication");
    };
    Check(
        !Detail::ProcessMqtt(state, input, output, {}, publish) && input.size() == 2 &&
            output.empty(),
        "incomplete remaining length");
    input = Packet(0x10, kConnect);
    input.pop_back();
    Check(
        !Detail::ProcessMqtt(state, input, output, {}, publish) && !state.connected_,
        "incomplete CONNECT body");
    input.push_back('x');
    input.append(Packet(0x30, Value("a/b") + "test"));
    Check(
        !Detail::ProcessMqtt(state, input, output, {}, publish) && input.empty() &&
            state.connected_ && state.client_id_ == "x",
        "consume pipelined CONNECT and publication");
    Check(
        Detail::EncodeMqtt("a/b", "test") ==
            "\x30\x09\0\x03"
            "a/btest"sv,
        "broker encodes QoS 0 delivery");
    const std::string longPayload(200, 'x');
    Check(
        Detail::EncodeMqtt("a/b", longPayload) == std::string("\x30\xcd\x01\0\x03"
                                                              "a/b"sv) +
                                                      longPayload,
        "encode a multibyte remaining length");
    input = Packet(0x82, id + Value("+/a") + '\0' + Value("a/#") + '\0');
    output.clear();
    Check(
        !Detail::ProcessMqtt(state, input, output, {}, publish) && state.filters_.size() == 2 &&
            output == "\x90\x04\0\x01\0\0"sv,
        "valid wildcard positions");
    for (unsigned index = 0; index < 126; ++index) {
        state.filters_.insert(std::to_string(index));
    }
    input = Packet(0x82, id + Value("refuse") + '\0');
    output.clear();
    Check(
        !Detail::ProcessMqtt(state, input, output, {}, publish) && state.filters_.size() == 128 &&
            output == "\x90\x03\0\x01\x80"sv,
        "subscription count limit");
    output.assign(1024 * 1024 + 1, 'x');
    input = Packet(0xc0);
    Check(Detail::ProcessMqtt(state, input, output, {}, publish), "respect queued response limit");
}

}  // namespace XOS::Service::Tests
