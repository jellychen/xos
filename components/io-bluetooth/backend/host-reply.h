/**
 * @file host-reply.h
 * @brief Decodes results returned by the Android and HarmonyOS application hosts.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_HOST_REPLY_H
#define XOS_IO_BLUETOOTH_BACKEND_HOST_REPLY_H

#include "../device.h"
#include "../notification.h"
#include "../result.h"
#include "../service.h"
#include "../status.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Decodes adapter state or forwards the host's error.
 * @param reply Owned reply with its status byte already decoded.
 * @return Adapter status or the host error.
 */
[[nodiscard]] Result<AdapterStatus> DecodeHostStatus(const Result<Bytes>& reply);

/**
 * @brief Decodes a scan reply from either mobile host.
 * @param reply Owned reply with its status byte already decoded.
 * @return Scanned devices or the host error.
 */
[[nodiscard]] Result<std::vector<Device>> DecodeHostDevices(const Result<Bytes>& reply);

/**
 * @brief Decodes the discovered GATT tree.
 * @param reply Owned reply with its status byte already decoded.
 * @return Remote services or the host error.
 */
[[nodiscard]] Result<std::vector<Service>> DecodeHostServices(const Result<Bytes>& reply);

/**
 * @brief Decodes a length-prefixed characteristic value.
 * @param reply Owned reply with its status byte already decoded.
 * @return Value bytes or the host error.
 */
[[nodiscard]] Result<Bytes> DecodeHostValue(const Result<Bytes>& reply);

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_HOST_REPLY_H
