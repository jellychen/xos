/**
 * @file stop-token.h
 * @brief Public cancellation types for Net operations.
 */

#ifndef NXR_NET_CORE_STOP_TOKEN_H
#define NXR_NET_CORE_STOP_TOKEN_H

#include <common/thread/stop-token.h>

namespace Net {

using XOS::Common::NoStopState;
using XOS::Common::StopCallback;
using XOS::Common::StopSource;
using XOS::Common::StopToken;

}  // namespace Net

#endif  // NXR_NET_CORE_STOP_TOKEN_H
