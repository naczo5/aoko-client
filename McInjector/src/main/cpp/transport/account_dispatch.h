#pragma once
// transport/account_dispatch.h
// Shared accountCommand / serverCommand wiring over AccountCommandRouter.
// Each bridge keeps its own helper-loader snapshot and passes it in.

#include "bridge_transport.h"
#include "json_config_reader.h"

#include <jni.h>
#include <string>

namespace lc {
namespace transport {

// Loads the session helper once a loader snapshot exists, logging the one-time
// not-ready notice exactly as the bridges did.
void EnsureSessionHelperLoaded(JNIEnv* env, jobject classLoader,
                               const char* mcClassName, TransportLogFn log);

// Routes the command and queues the complete commandResult frame. Access
// tokens are never echoed or logged.
void DispatchAccountCommand(JNIEnv* env, const std::string& packetType,
                            const lc::SimpleJsonConfigReader& reader);

} // namespace transport
} // namespace lc
