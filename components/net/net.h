/**
 * @file net.h
 * @brief Public entry point for HTTP, WebSocket, DNS, Ping and SSDP.
 */

#ifndef NXR_NET_NET_H
#define NXR_NET_NET_H

#include "system-support.h"
#include "core/error-kind.h"

#if !defined(__EMSCRIPTEN__) && !defined(__wasi__) && !defined(__wasm__)

#if (defined(NXR_NET_HAS_HTTP) && NXR_NET_HAS_HTTP) || \
    (!defined(NXR_NET_HAS_HTTP) && __has_include("protocol/http/client.h"))
#include "protocol/http/client.h"
#include "protocol/http/downloader.h"
#include "protocol/http/json.h"
#endif
#if (defined(NXR_NET_HAS_PING) && NXR_NET_HAS_PING) || \
    (!defined(NXR_NET_HAS_PING) && __has_include("protocol/ping/client.h"))
#include "protocol/ping/client.h"
#endif
#if (defined(NXR_NET_HAS_DNS) && NXR_NET_HAS_DNS) || \
    (!defined(NXR_NET_HAS_DNS) && __has_include("protocol/dns/client.h"))
#include "protocol/dns/client.h"
#endif
#if (defined(NXR_NET_HAS_WEBSOCKET) && NXR_NET_HAS_WEBSOCKET) || \
    (!defined(NXR_NET_HAS_WEBSOCKET) && __has_include("protocol/websocket/client.h"))
#include "protocol/websocket/client.h"
#endif
#if (defined(NXR_NET_HAS_SSDP) && NXR_NET_HAS_SSDP) || \
    (!defined(NXR_NET_HAS_SSDP) && __has_include("protocol/ssdp/client.h"))
#include "protocol/ssdp/client.h"
#endif

#endif  // Native client headers

#endif  // NXR_NET_NET_H
