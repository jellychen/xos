/**
 * @file dns-config.cc
 * @brief Read the active IPv4 resolver endpoints from the system configuration.
 */

#include "user/dns-client.h"
#include "user/include/fcntl.h"
#include "user/include/unistd.h"

namespace XOS::MiniOS::User {

/**
 * @brief Parses a complete dotted-decimal IPv4 address.
 * @param text NUL-terminated candidate.
 * @return Host-order address, or zero for invalid input.
 */
uint32_t ParseIpv4(const char* text) noexcept {
    uint32_t address = 0;
    for (unsigned part = 0; part < 4; ++part) {
        unsigned value  = 0;
        unsigned digits = 0;
        while (*text >= '0' && *text <= '9') {
            value = value * 10 + static_cast<unsigned>(*text++ - '0');
            if (++digits > 3 || value > 255) {
                return 0;
            }
        }
        if (digits == 0 || *text != (part == 3 ? '\0' : '.')) {
            return 0;
        }
        ++text;
        address = address << 8 | value;
    }
    return address;
}

/**
 * @brief Reads up to two active IPv4 nameservers from resolv.conf.
 * @param servers Output resolver list, zeroed by the caller.
 */
void ReadResolvers(uint32_t (&servers)[kServers]) noexcept {
    const int file = open("/etc/resolv.conf", O_RDONLY);
    if (file < 0) {
        return;
    }
    char          text[256];
    const ssize_t size = read(file, text, sizeof(text) - 1);
    static_cast<void>(close(file));
    if (size <= 0) {
        return;
    }
    text[size] = '\0';

    unsigned count = 0;
    char*    line  = text;
    while (*line != '\0' && count < kServers) {
        char* next = line;
        while (*next != '\0' && *next != '\n') {
            ++next;
        }
        if (*next != '\0') {
            *next++ = '\0';
        }
        while (*line == ' ' || *line == '\t') {
            ++line;
        }
        constexpr char key[] = "nameserver";
        unsigned       index = 0;
        while (key[index] != '\0' && key[index] == line[index]) {
            ++index;
        }
        if (key[index] == '\0' && (line[index] == ' ' || line[index] == '\t')) {
            char* address = line + index;
            while (*address == ' ' || *address == '\t') {
                ++address;
            }
            char* end = address;
            while ((*end >= '0' && *end <= '9') || *end == '.') {
                ++end;
            }
            if (*end == '\0' || *end == ' ' || *end == '\t' || *end == '#') {
                *end                  = '\0';
                const uint32_t parsed = ParseIpv4(address);
                if (parsed != 0) {
                    servers[count++] = parsed;
                }
            }
        }
        line = next;
    }
}

}  // namespace XOS::MiniOS::User
