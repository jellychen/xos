/**
 * @file dns-tests.cc
 * @brief Checks DNS question parsing, error replies and EDNS framing.
 */

#include "protocol-tests.h"

#include "../../components/service/protocol/dns/dns-wire.h"

namespace XOS::Service::Tests {
namespace {

using namespace std::string_view_literals;
using Detail::AnswerDns;
using Detail::AppendDns16;
using Detail::ReadDns16;

std::string Packet(
    std::string_view question =
        "\x03"
        "www\0"sv,
    std::uint16_t flags      = 0x0100,
    std::uint16_t questions  = 1,
    std::uint16_t answers    = 0,
    std::uint16_t authority  = 0,
    std::uint16_t additional = 0) {
    std::string packet;
    for (const auto field : {std::uint16_t{42}, flags, questions, answers, authority, additional}) {
        AppendDns16(packet, field);
    }
    packet.append(question);
    AppendDns16(packet, 1);
    AppendDns16(packet, 1);
    return packet;
}

std::string Record(
    std::string_view owner,
    std::uint16_t    type,
    std::uint16_t    payloadSize,
    unsigned         version,
    std::string_view data) {
    std::string record(owner);
    AppendDns16(record, type);
    AppendDns16(record, payloadSize);
    AppendDns16(record, static_cast<std::uint16_t>(version));
    AppendDns16(record, 0);
    AppendDns16(record, static_cast<std::uint16_t>(data.size()));
    record.append(data);
    return record;
}

}  // namespace

void TestDns() {
    const EventLoop::DnsHandler unexpected = [](const DnsQuestion&) {
        Check(false, "invalid DNS packet reached the application");
        return DnsReply{};
    };
    const auto checkError = [&](std::string_view packet, unsigned status) {
        const auto response = AnswerDns(packet, false, unexpected);
        Check(
            response.size() == 12 && ReadDns16(response, 0) == 42 &&
                (ReadDns16(response, 2) & 15U) == status,
            "DNS error response");
    };
    Check(AnswerDns("short", false, unexpected).empty(), "truncated header");
    Check(AnswerDns(Packet("\0"sv, 0x8000), false, unexpected).empty(), "response is not a query");
    checkError(Packet("\0"sv, 0x0800), 4);
    checkError(Packet("\0"sv, 0, 0), 1);
    checkError(Packet("\0"sv, 0, 1, 1), 1);
    checkError(Packet("\0"sv, 0, 1, 0, 1), 1);
    checkError(Packet("\xc0\x0c"sv), 1);
    checkError(Packet("\x40"sv), 1);
    checkError(
        Packet("\x03"
               "abc"sv)
            .substr(0, 15),
        1);
    checkError(Packet("\0"sv).substr(0, 15), 1);
    std::string longName;
    for (int index = 0; index < 4; ++index) {
        longName.append(1, '\x3f').append(63, 'a');
    }
    longName.push_back('\0');
    checkError(Packet(longName), 1);
    checkError(Packet().append("tail"), 1);

    const auto additional = Packet("\0"sv, 0x0100, 1, 0, 0, 1);
    checkError(additional, 1);
    checkError(additional + std::string("\0x"sv), 1);
    checkError(additional + std::string("\xc0"sv), 1);
    checkError(additional + Record("\xc0\x00"sv, 1, 1, 0, ""), 1);
    checkError(additional + Record("\xc0\x11"sv, 1, 1, 0, ""), 1);
    checkError(
        additional + Record(
                         "\x01"
                         "a\0"sv,
                         41,
                         512,
                         0,
                         ""),
        1);
    auto truncated = additional + Record("\0"sv, 41, 512, 0, "data");
    truncated.pop_back();
    checkError(truncated, 1);
    checkError(additional + Record("\0"sv, 41, 512, 0, "\0\0\0"sv), 1);
    checkError(additional + Record("\0"sv, 41, 512, 0, "\0\0\0\x01"sv), 1);
    const auto opt = Record("\0"sv, 41, 512, 0, "");
    checkError(Packet("\0"sv, 0x0100, 1, 0, 0, 2) + opt + opt, 1);

    unsigned                    calls = 0;
    const EventLoop::DnsHandler root  = [&](const DnsQuestion& question) {
        ++calls;
        Check(
            question.name_ == "." && question.type_ == 1 && question.class_ == 1, "root question");
        return DnsReply{{}, 255, false};
    };
    const auto regular = AnswerDns(additional + Record("\xc0\x0c"sv, 1, 1, 0, ""), false, root);
    Check((ReadDns16(regular, 2) & 0x040fU) == 2 && calls == 1, "normalize a handler RCODE");
    const auto options =
        AnswerDns(additional + Record("\0"sv, 41, 256, 0, "\0\x0c\0\x01x"sv), false, root);
    Check(
        ReadDns16(options, 10) == 1 && ReadDns16(options, options.size() - 8) == 1232 && calls == 2,
        "reply to EDNS with options and small advertised limit");
    const auto unsupported = AnswerDns(additional + Record("\0"sv, 41, 4096, 1, ""), false, root);
    Check(
        ReadDns16(unsupported, 10) == 1 &&
            ReadDns16(unsupported, unsupported.size() - 6) == 0x0100 && calls == 2,
        "EDNS failure without invoking the application");

    const auto escaped = Packet(
        "\x07"
        "A.\\ x\xff!\0"sv);
    auto reply = AnswerDns(escaped, true, [](const DnsQuestion& question) {
        Check(question.name_ == "a\\046\\092\\032x\\255!.", "escaped presentation name");
        DnsReply result;
        result.AddA({127, 0, 0, 1}, 0x01020304);
        result.AddAaaa({}, 1);
        return result;
    });
    Check(
        ReadDns16(reply, 6) == 2 && ReadDns16(reply, escaped.size() + 6) == 0x0102 &&
            ReadDns16(reply, escaped.size() + 8) == 0x0304,
        "mixed answers and 32-bit TTL");
    const EventLoop::DnsHandler record = [](const DnsQuestion&) {
        return DnsReply{{{16, 30, std::string(490, 'x')}}, 0, true};
    };
    reply = AnswerDns(Packet(), false, record);
    Check(
        (ReadDns16(reply, 2) & 0x0200) != 0 && ReadDns16(reply, 6) == 0,
        "record header and RDATA are truncated together");
    reply = AnswerDns(Packet(), true, record);
    Check(
        (ReadDns16(reply, 2) & 0x0200) == 0 && ReadDns16(reply, 6) == 1, "TCP carries full record");
    reply = AnswerDns(Packet(), false, [](const DnsQuestion&) {
        return DnsReply{{{16, 30, std::string(512, 'x')}}, 0, true};
    });
    Check(
        (ReadDns16(reply, 2) & 0x0200) != 0 && ReadDns16(reply, 6) == 0,
        "drop RDATA that cannot fit its packet");
}

}  // namespace XOS::Service::Tests
