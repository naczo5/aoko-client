#pragma once
// game/bridge_context.h
// Shared, version-neutral bridge state: exclusive resource ownership, the
// module-status reasons sent over TCP, and rate-limited module logging. A real
// struct owned by the bridge entrypoint (not a function-pointer table).

#include "../bridge_log.h"
#include "../module_status.h"
#include "../notifications.h"
#include "ownership.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace lc {
namespace game {

class BridgeContext {
public:
    BridgeContext() : logPrefix_("[Bridge] "), startedAtMs_(GetTickCount()) {}

    Ownership& ownership() { return ownership_; }
    const Ownership& ownership() const { return ownership_; }

    void setNotificationConfig(bool enabled, int level) {
        notifications_.setConfig(enabled, level);
    }

    bool notify(NotifyLevel level, const std::string& source,
                const std::string& title, const std::string& message) {
        const DWORD nowMs = GetTickCount();
        const float nowSec = static_cast<float>(static_cast<DWORD>(nowMs - startedAtMs_)) * 0.001f;
        return notifications_.push(level, source, title, message, nowSec, nowMs);
    }

    void snapshotNotifications(std::vector<NotificationItem>& out) {
        const DWORD nowMs = GetTickCount();
        const float nowSec = static_cast<float>(static_cast<DWORD>(nowMs - startedAtMs_)) * 0.001f;
        notifications_.snapshot(nowSec, out);
    }

    void clearNotifications() {
        notifications_.clear();
    }

    float notificationClockSec() const {
        const DWORD nowMs = GetTickCount();
        return static_cast<float>(static_cast<DWORD>(nowMs - startedAtMs_)) * 0.001f;
    }

    // The bridge entrypoint sets its log destination once at startup.
    void configureLog(const char* path, const char* prefix) {
        LockGuard lock(logMutex_);
        logPath_ = path ? path : "";
        logPrefix_ = prefix ? prefix : "";
    }

    void setModuleStatus(const char* moduleId, const std::string& reason) {
        if (!moduleId) return;
        bool changed = false;
        {
            LockGuard lock(statusMutex_);
            changed = moduleStatus_.Set(moduleId, reason);
        }
        if (changed) {
            if (!reason.empty()) {
                notify(NotifyLevel::Warning, moduleId, moduleId, reason);
            } else {
                notify(NotifyLevel::Debug, moduleId, moduleId, "status cleared");
            }
        }
    }

    std::string moduleStatusJson() const {
        LockGuard lock(statusMutex_);
        return moduleStatus_.ToJson();
    }

    // Event log line (state transitions, one-shot diagnostics).
    void log(const std::string& message) {
        std::string path;
        std::string prefix;
        {
            LockGuard lock(logMutex_);
            path = logPath_;
            prefix = logPrefix_;
        }
        if (!path.empty()) AppendLogLine(path, prefix.c_str(), message);
    }

    // Rate-limited log line keyed by a short call-site id. Returns true when
    // the line was actually written.
    bool logRateLimited(const char* key, const std::string& message,
                        DWORD intervalMs = 2000) {
        if (!key) return false;
        const DWORD now = GetTickCount();
        std::string path;
        std::string prefix;
        {
            LockGuard lock(logMutex_);
            std::unordered_map<std::string, DWORD>::iterator it = lastLogMs_.find(key);
            if (it != lastLogMs_.end() && (now - it->second) < intervalMs) return false;
            lastLogMs_[key] = now;
            path = logPath_;
            prefix = logPrefix_;
        }
        if (!path.empty()) AppendLogLine(path, prefix.c_str(), message);
        return true;
    }

private:
    Ownership ownership_;
    mutable Mutex statusMutex_;
    ModuleStatusMap moduleStatus_;
    NotificationQueue notifications_;
    DWORD startedAtMs_;

    mutable Mutex logMutex_;
    std::string logPath_;
    std::string logPrefix_;
    std::unordered_map<std::string, DWORD> lastLogMs_;
};

} // namespace game
} // namespace lc
