/**
 * @file ipv4-config.cc
 * @brief Installed IPv4 configuration and generated resolver files.
 */

#include "net/ipv4-config.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Network processing and descriptor I/O are serialized by the boot CPU's kernel.
 */
constinit Ipv4Config g_config{};
constinit char       g_resolver[64]{};
constinit char       g_status[96]    = "unconfigured\n";
constinit size_t     g_resolver_size = 0;
constinit size_t     g_status_size   = sizeof("unconfigured\n") - 1;

/**
 * @brief Appends text into a buffer sized for the fixed configuration format.
 * @param output Destination cursor.
 * @param text NUL-terminated data.
 * @return Destination cursor after the copied bytes.
 */
char* Append(char* output, const char* text) noexcept {
    while (*text != '\0') {
        *output++ = *text++;
    }
    return output;
}

/**
 * @brief Appends a host-order address in dotted decimal notation.
 * @param output Destination cursor with at least 15 bytes available.
 * @param address IPv4 address.
 * @return Destination cursor after the address.
 */
char* AppendAddress(char* output, uint32_t address) noexcept {
    for (int shift = 24; shift >= 0; shift -= 8) {
        const unsigned digit = address >> shift & 0xff;
        if (digit >= 100) {
            *output++ = '0' + digit / 100;
        }
        if (digit >= 10) {
            *output++ = '0' + digit / 10 % 10;
        }
        *output++ = '0' + digit % 10;
        if (shift != 0) {
            *output++ = '.';
        }
    }
    return output;
}

}  // namespace

/**
 * @brief Returns the current lease for routing and address selection.
 * @return Current configuration, including an unset address before acquisition.
 */
const Ipv4Config& GetIpv4Config() noexcept {
    return g_config;
}

/**
 * @brief Updates the installed address and both live reports.
 * @param config Validated lease, or zeroed on lease loss.
 */
void SetIpv4Config(const Ipv4Config& config) noexcept {
    g_config       = config;
    char* resolver = g_resolver;
    char* status   = g_status;

    if (config.address_ == 0) {
        status = Append(status, "unconfigured\n");
    } else {
        status    = Append(status, "address ");
        status    = AppendAddress(status, config.address_);
        status    = Append(status, "\nnetmask ");
        status    = AppendAddress(status, config.mask_);
        status    = Append(status, "\nrouter ");
        status    = AppendAddress(status, config.router_);
        *status++ = '\n';
        for (uint32_t dns : config.dns_) {
            if (dns == 0) {
                continue;
            }
            resolver    = Append(resolver, "nameserver ");
            resolver    = AppendAddress(resolver, dns);
            *resolver++ = '\n';
        }
    }
    *resolver       = '\0';
    *status         = '\0';
    g_resolver_size = resolver - g_resolver;
    g_status_size   = status - g_status;
}

/**
 * @brief Returns the current contents of an immutable /etc entry.
 * @param resolver True for the resolver file, false for the interface report.
 * @param size Resulting byte count.
 * @return Borrowed byte buffer.
 */
const uint8_t* GetNetworkFile(bool resolver, size_t& size) noexcept {
    size = resolver ? g_resolver_size : g_status_size;
    return reinterpret_cast<const uint8_t*>(resolver ? g_resolver : g_status);
}

}  // namespace XOS::MiniOS::Detail
