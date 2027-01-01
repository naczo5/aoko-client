// transport/account_dispatch.cpp
// Shared account/server command handling.

#include "transport/account_dispatch.h"

#include "jni_core/account_command_router.h"

namespace lc {
namespace transport {

void EnsureSessionHelperLoaded(JNIEnv* env, jobject classLoader,
                               const char* mcClassName, TransportLogFn log) {
    if (!env || SessionHelperBridge::IsLoaded()) return;
    static bool loggedLoadFailure = false;
    if (AccountCommandRouter::LoadHelper(env, classLoader, mcClassName)) {
        loggedLoadFailure = false;
    } else if (!loggedLoadFailure) {
        loggedLoadFailure = true;
        if (log) log("Session helper not loaded yet; the reply reports not-ready until it resolves.");
    }
}

void DispatchAccountCommand(JNIEnv* env, const std::string& packetType,
                            const lc::SimpleJsonConfigReader& reader) {
    std::string reply;
    AccountCommandRouter::Handle(env, packetType, reader, &reply);
    AccountCommandRouter::PushReply(reply);
}

} // namespace transport
} // namespace lc
