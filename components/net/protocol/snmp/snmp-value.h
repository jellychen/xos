/**
 * @file snmp-value.h
 * @brief ASN.1 tag and value returned by an SNMP GET.
 */

#ifndef NXR_NET_PROTOCOL_SNMP_SNMP_VALUE_H
#define NXR_NET_PROTOCOL_SNMP_SNMP_VALUE_H

#include <cstdint>
#include <string>

namespace Net {

/**
 * @brief Owns one SNMP varbind value in ASN.1 wire form.
 */
struct SnmpValue {
    /**
     * @brief ASN.1 tag, such as 2 for INTEGER, 4 for OCTET STRING or 0x41 for Counter32.
     */
    std::uint8_t tag_ = 0;

    /**
     * @brief Value bytes following the tag and BER length.
     */
    std::string bytes_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_SNMP_SNMP_VALUE_H
