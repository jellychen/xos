/**
 * @file host.cc
 * @brief A and AAAA lookup through the standard user socket and file interfaces.
 */

#include "user/dns-client.h"
#include "user/program-io.h"
#include "user/include/arpa/inet.h"
#include "kernel/text.h"

namespace {

using namespace XOS::MiniOS::User;

/**
 * @brief Parses a numeric resolver port.
 * @param text NUL-terminated decimal string.
 * @return Port in 1 through 65535, or zero on error.
 */
uint16_t ParsePort(const char* text) noexcept {
    unsigned value = 0;
    for (; *text != '\0'; ++text) {
        if (*text < '0' || *text > '9') {
            return 0;
        }
        value = value * 10 + static_cast<unsigned>(*text - '0');
        if (value > 65535) {
            return 0;
        }
    }
    return static_cast<uint16_t>(value);
}

}  // namespace

/**
 * @brief Resolves a hostname against the negotiated or explicitly selected DNS server.
 * @param argc Number of arguments.
 * @param argv Command-line strings.
 * @param envp Inherited environment, unused by this program.
 * @return Zero after printing addresses, one on DNS failure, or two on invalid arguments.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    static_cast<void>(envp);
    const bool ipv6 = argc > 1 && XOS::MiniOS::Detail::MatchesText(argv[1], "-6");
    if (ipv6) {
        --argc;
        ++argv;
    }
    if (argc < 2 || argc > 4) {
        static_cast<void>(Print(STDERR_FILENO, "usage: host [-6] NAME [SERVER [PORT]]\n"));
        return 2;
    }

    uint32_t       servers[kServers]{};
    const uint16_t port = argc == 4 ? ParsePort(argv[3]) : kDnsPort;
    if (argc >= 3) {
        servers[0] = ParseIpv4(argv[2]);
        if (servers[0] == 0 || port == 0) {
            static_cast<void>(Print(STDERR_FILENO, "host: invalid resolver address or port\n"));
            return 2;
        }
    } else {
        ReadResolvers(servers);
    }
    if (servers[0] == 0 && servers[1] == 0) {
        static_cast<void>(Print(STDERR_FILENO, "host: no IPv4 nameserver\n"));
        return 1;
    }

    DnsAnswers answers{ipv6 ? DnsType::AAAA : DnsType::A};
    const auto result = ResolveDns(argv[1], servers, port, answers);
    if (result == DnsResult::ANSWER) {
        for (unsigned index = 0; index < answers.count_; ++index) {
            char text[INET6_ADDRSTRLEN];
            if (!inet_ntop(ipv6 ? AF_INET6 : AF_INET, answers.bytes_[index], text, sizeof(text)) ||
                !Print(STDOUT_FILENO, text) || !Print(STDOUT_FILENO, "\n")) {
                return 1;
            }
        }
        return 0;
    }

    const char* message = "host: no usable DNS reply\n";
    if (result == DnsResult::NO_NAME) {
        message = "host: name does not exist\n";
    } else if (result == DnsResult::NO_ADDRESS) {
        message = ipv6 ? "host: no IPv6 address\n" : "host: no IPv4 address\n";
    } else if (result == DnsResult::TRUNCATED) {
        message = "host: truncated TCP DNS reply\n";
    }
    static_cast<void>(Print(STDERR_FILENO, message));
    return 1;
}
