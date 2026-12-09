/**
 * @file ssh-key-tests.cc
 * @brief Checks the SSH key decoder and its network-order helpers.
 */

#include "protocol-tests.h"

#include "../../common/strings/base64.h"
#include "../../components/service/protocol/ssh/pem-key.h"
#include "../../components/service/protocol/ssh/wire.h"

namespace XOS::Service::Tests {
namespace {

using namespace std::string_view_literals;

std::string Pem(std::string_view der) {
    const std::span bytes(reinterpret_cast<const std::uint8_t*>(der.data()), der.size());
    return "-----BEGIN EC PRIVATE KEY-----\r\n" + XOS::Common::EncodeBase64(bytes) +
           "\r\n-----END EC PRIVATE KEY-----\r\n";
}

}  // namespace

void TestSshKey() {
    const auto reject = [](const TlsOptions& options,
                           std::errc         expected = std::errc::invalid_argument) {
        std::error_code error;
        Check(
            Detail::ReadPemHostKey(options, error).empty() && error == expected,
            "reject invalid PEM");
    };
    Check(
        Detail::IsPemHostKey({.identity_ = "host.pem"}) &&
            Detail::IsPemHostKey({.identity_ = "host.key"}),
        "recognized PEM filename");
    Check(
        !Detail::IsPemHostKey({.identity_ = "host.p12"}) &&
            !Detail::IsPemHostKey({.identity_ = "host.pem", .windows_thumbprint_ = "00"}),
        "credential selection");
    Check(!Detail::IsPemHostKey({.identity_bytes_ = "PKCS#12"}), "non-PEM memory identity");
    reject({.password_ = "password", .identity_bytes_ = "unsupported"});
    reject({});
    reject({.identity_ = std::string("host.pem\0suffix"sv)});
    reject({.identity_ = "."}, std::errc::is_a_directory);
    reject({.identity_ = "host.pem", .identity_bytes_ = "conflict"});
    reject({.windows_thumbprint_ = "00", .identity_bytes_ = "conflict"});
    reject({.identity_ = "host.pem", .windows_thumbprint_ = "00"});
    reject({.windows_thumbprint_ = "00"}, std::errc::operation_not_supported);
    reject({.identity_bytes_ = std::string(8193, 'a')}, std::errc::file_too_large);
    reject({.identity_bytes_ = "unrecognized"});
    reject({.identity_bytes_ = "-----BEGIN EC PRIVATE KEY-----\r\nmissing end"});
    reject({.identity_bytes_ = "-----BEGIN EC PRIVATE KEY----------END EC PRIVATE KEY-----"});
    reject(
        {.identity_bytes_ =
             "-----BEGIN EC PRIVATE KEY-----\r\n!!!\r\n-----END EC PRIVATE KEY-----"});

    for (const auto der :
         {""sv,
          "\x31\0"sv,
          "\x30"sv,
          "\x30\x80"sv,
          "\x30\x83\0\0\0"sv,
          "\x30\x81"sv,
          "\x30\x82\0\x80"sv,
          "\x30\x81\x01\0"sv,
          "\x30\x81\x80\0"sv,
          "\x30\x02\x02"sv,
          "\x30\0\0"sv,
          "\x30\0"sv}) {
        reject({.identity_bytes_ = Pem(der)});
    }
    reject({.identity_bytes_ = Pem(std::string("\x30\x81\x80"sv) + std::string(128, '\0'))});

    // Synthetic fields exercise the encoding contract without importing a real private key.
    std::string der("\x30\x77\x02\x01\x01\x04\x20"sv);
    der.append(32, 's')
        .append("\xa0\x0a\x06\x08\x2a\x86\x48\xce\x3d\x03\x01\x07"sv)
        .append("\xa1\x44\x03\x42\0\x04"sv)
        .append(64, 'p');
    const auto pem = Pem(der);
    Check(Detail::IsPemHostKey({.identity_bytes_ = pem}), "PEM in memory");
    std::error_code error;
    const auto      key = Detail::ReadPemHostKey({.identity_bytes_ = pem}, error);
    Check(
        !error && key.size() == 97 && key.front() == 4 &&
            std::string_view(reinterpret_cast<const char*>(key.data() + 1), 64) ==
                std::string(64, 'p') &&
            std::string_view(reinterpret_cast<const char*>(key.data() + 65), 32) ==
                std::string(32, 's'),
        "SEC1 fields converted to X9.63 layout");
    reject({.identity_bytes_ = pem + " trailing"});
    for (const std::size_t index : {4U, 6U, 39U, 50U, 51U, 53U, 54U, 55U, 56U}) {
        auto changed   = der;
        changed[index] = '\x7f';
        reject({.identity_bytes_ = Pem(changed)});
    }

    auto shortScalar = der;
    --shortScalar[1];
    --shortScalar[6];
    shortScalar.erase(38, 1);
    reject({.identity_bytes_ = Pem(shortScalar)});
    auto extendedSequence = der;
    ++extendedSequence[1];
    extendedSequence.push_back('\0');
    reject({.identity_bytes_ = Pem(extendedSequence)});
    ++extendedSequence[52];
    reject({.identity_bytes_ = Pem(extendedSequence)});
    auto shortPoint = der;
    --shortPoint[1];
    --shortPoint[52];
    --shortPoint[54];
    shortPoint.pop_back();
    reject({.identity_bytes_ = Pem(shortPoint)});

    std::string encoded;
    Detail::PutSshInteger(encoded, "\0\0"sv);
    Detail::PutSshInteger(encoded, "\0\x7f"sv);
    Detail::PutSshInteger(encoded, "\0\x80"sv);
    Check(
        encoded == "\0\0\0\0\0\0\0\x01\x7f\0\0\0\x02\0\x80"sv,
        "minimal nonnegative SSH mpint encoding");
}

}  // namespace XOS::Service::Tests
