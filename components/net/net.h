/**
 * @file net.h
 * @brief Public entry point for HTTP, WebSocket, DNS and connectivity checks.
 */

#ifndef NXR_NET_NET_H
#define NXR_NET_NET_H

#include "system-support.h"
#include "protocol/http/client.h"
#include "protocol/http/http-downloader.h"
#include "protocol/http/json.h"
#include "protocol/ping/ping-client.h"

#if !defined(NXR_NET_NATIVE_DOWNLOADS) && __has_include("protocol/http/client.h")
#include "protocol/dns/dns-client.h"
#include "protocol/websocket/websocket-client.h"
#endif

#endif  // NXR_NET_NET_H
