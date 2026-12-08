/**
 * @file sftp-tests.cc
 * @brief Exercises SFTP requests against immutable virtual file snapshots.
 */

#include "protocol-tests.h"

#include "../../components/service/protocol/sftp/sftp.h"
#include "../../components/service/protocol/ssh/wire.h"

namespace XOS::Service::Tests {
namespace {

using namespace std::string_view_literals;
using Detail::PutSsh32;
using Detail::PutSshString;
using Detail::ReadSsh32;
using Detail::ReadSshString;

std::string Frame(std::string_view request) {
    std::string input;
    PutSshString(input, request);
    return input;
}

std::string Number(std::uint32_t number) {
    std::string bytes;
    PutSsh32(bytes, number);
    return bytes;
}

std::string Request(unsigned type, std::string_view field, std::string_view arguments = {}) {
    std::string body(1, static_cast<char>(type));
    PutSsh32(body, 42);
    PutSshString(body, field);
    body.append(arguments);
    return Frame(body);
}

std::string Exchange(Detail::SftpSession& session, std::string input, unsigned replyType) {
    std::string wire;
    Check(session.Process(input, wire) && input.empty(), "complete SFTP request");
    auto             bytes = std::string_view(wire);
    std::string_view reply;
    Check(
        ReadSshString(bytes, reply) && bytes.empty() && !reply.empty() &&
            static_cast<unsigned char>(reply.front()) == replyType,
        "SFTP response type");
    reply.remove_prefix(1);
    std::uint32_t id = 0;
    Check(ReadSsh32(reply, id) && (replyType == 2 ? id == 3 : id == 42), "SFTP reply identifier");
    return std::string(reply);
}

std::string OneString(const std::string& reply) {
    auto             bytes = std::string_view(reply);
    std::string_view field;
    Check(ReadSshString(bytes, field) && bytes.empty(), "one SFTP response string");
    return std::string(field);
}

void CheckStatus(Detail::SftpSession& session, std::string packet, std::uint32_t expected) {
    const auto       reply = Exchange(session, std::move(packet), 101);
    auto             bytes = std::string_view(reply);
    std::uint32_t    code  = 0;
    std::string_view message;
    std::string_view language;
    Check(
        ReadSsh32(bytes, code) && code == expected && ReadSshString(bytes, message) &&
            !message.empty() && ReadSshString(bytes, language) && language.empty() && bytes.empty(),
        "SFTP status code and structure");
}

}  // namespace

void TestSftp() {
    const auto                 initialize = Frame("\x01\0\0\0\x03"sv);
    const EventLoop::SftpFiles files{
        {"/greeting", "hello"},
        {"/folder/x", "world"}
    };
    for (const auto& packet :
         {Number(0),
          Number(65537),
          Frame("\x01"sv),
          Frame("\x01\0\0\0\x02"sv),
          Frame("\x02\0\0\0\x03"sv)}) {
        Detail::SftpSession session(files);
        auto                input = packet;
        std::string         output;
        Check(
            !session.Process(input, output) && output.empty(),
            "reject invalid SFTP initialization");
    }

    Detail::SftpSession session(files);
    auto                partial = initialize.substr(0, 3);
    std::string         wire;
    Check(
        session.Process(partial, wire) && partial.size() == 3 && wire.empty(),
        "partial SSH length");
    partial.append(initialize, 3, 2);
    Check(
        session.Process(partial, wire) && partial.size() == 5 && wire.empty(),
        "partial SFTP packet");
    Check(Exchange(session, partial + initialize.substr(5), 2).empty(), "SFTP v3 handshake");
    CheckStatus(session, Frame("\x11\0\0\0\x2a"sv), 5);
    CheckStatus(session, Frame("\x11\0\0\0\x2a\0\0\0\x01"sv), 5);
    CheckStatus(session, Request(17, "/greeting\0ignore"sv), 5);
    CheckStatus(session, Request(17, std::string(4097, 'a')), 5);
    CheckStatus(session, Request(17, "/folder-missing"), 2);
    CheckStatus(session, Request(18, "/greeting"), 8);
    CheckStatus(session, Request(3, "greeting", Number(2)), 3);
    CheckStatus(session, Request(3, "greeting"), 3);
    CheckStatus(session, Request(3, "/folder", Number(1)), 3);
    CheckStatus(session, Request(11, "/greeting"), 3);
    CheckStatus(session, Request(4, "unknown"), 4);

    const auto       normalized = Exchange(session, Request(16, "../folder/./../greeting"), 104);
    auto             names      = std::string_view(normalized);
    std::string_view name;
    std::string_view description;
    std::uint32_t    number = 0;
    Check(
        ReadSsh32(names, number) && number == 1 && ReadSshString(names, name) &&
            name == "/greeting" && ReadSshString(names, description) && name == description &&
            ReadSsh32(names, number) && number == 0 && names.empty(),
        "normalized path reply");

    const auto file   = OneString(Exchange(session, Request(3, "greeting", Number(1)), 102));
    const auto folder = OneString(Exchange(session, Request(11, "/"), 102));
    Check(
        Exchange(session, Request(8, file), 105) ==
            Exchange(session, Request(17, "/greeting"), 105),
        "file handle attributes match path attributes");
    Check(
        Exchange(session, Request(8, folder), 105) == Exchange(session, Request(7, "/"), 105),
        "directory handle attributes match path attributes");
    CheckStatus(session, Request(12, file), 4);
    CheckStatus(session, Request(5, folder), 4);
    CheckStatus(session, Request(5, file), 5);
    CheckStatus(session, Request(5, file, Number(0)), 5);
    CheckStatus(session, Request(5, file, Number(0) + Number(0)), 5);
    CheckStatus(session, Request(5, file, Number(0) + Number(0) + Number(0)), 5);
    CheckStatus(session, Request(5, file, Number(1) + Number(0) + Number(1)), 1);
    Check(
        OneString(Exchange(session, Request(5, file, Number(0) + Number(2) + Number(9)), 103)) ==
            "llo",
        "bounded read at an offset");
    const auto listing = Exchange(session, Request(12, folder), 104);
    Check(
        listing.starts_with(Number(2)) && listing.find("folder") != listing.npos &&
            listing.find("greeting") != listing.npos,
        "directory and file entries");
    CheckStatus(session, Request(12, folder), 1);
    const auto nested        = OneString(Exchange(session, Request(11, "/folder"), 102));
    const auto nestedListing = Exchange(session, Request(12, nested), 104);
    Check(
        nestedListing.starts_with(Number(1)) &&
            nestedListing.find("greeting") == nestedListing.npos,
        "list only files in the chosen directory");
    CheckStatus(session, Request(4, nested), 0);
    CheckStatus(session, Request(4, file), 0);
    CheckStatus(session, Request(4, file), 4);
    CheckStatus(session, Request(4, folder), 0);
    for (unsigned index = 0; index < 64; ++index) {
        Exchange(session, Request(3, "/greeting", Number(1)), 102);
    }
    CheckStatus(session, Request(3, "/greeting", Number(1)), 3);

    const EventLoop::SftpFiles emptyFiles;
    Detail::SftpSession        empty(emptyFiles);
    Exchange(empty, initialize, 2);
    CheckStatus(empty, Request(12, OneString(Exchange(empty, Request(11, "/"), 102))), 1);

    EventLoop::SftpFiles large;
    for (unsigned index = 0; index < 257; ++index) {
        large.emplace("/" + std::to_string(index), "");
    }
    Detail::SftpSession oversized(large);
    Exchange(oversized, initialize, 2);
    CheckStatus(oversized, Request(12, OneString(Exchange(oversized, Request(11, "/"), 102))), 4);
    auto packet = Request(17, "/");
    wire.assign(1024 * 1024 + 1, 'x');
    Check(!oversized.Process(packet, wire), "SFTP queued output limit");
}

}  // namespace XOS::Service::Tests
