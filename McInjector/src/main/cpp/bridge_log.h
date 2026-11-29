#pragma once
// bridge_log.h
// The bridge debug log, shared by bridge.cpp (1.8.9) and bridge_261.cpp
// (1.21 / 26.x), plus the one line the shadow resource arbiter emits.
//
// Only the file name and the line prefix differ between the two bridges, so both
// are parameters: 1.8.9 prefixes "[Bridge] " and writes bridge_debug.log, 1.21
// writes the bare line to bridge_261_debug.log.

#include "win_sync.h"
#include "exclusive_resource_arbiter.h"

#include <atomic>
#include <fstream>
#include <string>

namespace lc {

// Append one line to the bridge log.
//
// Several threads log (render, state reader, scan worker, socket). Each call
// opens its own stream, so two concurrent appends interleaved mid-line and
// produced torn fragments that made the bridge debug logs unreadable.
// The mutex is a leaf lock: nothing is acquired while it is held.
inline void AppendLogLine(const std::string& path, const char* prefix, const std::string& msg) {
    static Mutex s_logMutex;
    LockGuard lk(s_logMutex);
    std::ofstream out(path.c_str(), std::ios_base::app);
    out << (prefix ? prefix : "") << msg << "\n";
}

// The shadow arbiter's conflict line, rate limited to one per two seconds so a
// hot path cannot flood the log. Empty when this attempt is not worth a line.
inline std::string ExclusiveResourceConflictLine(ExclusiveResourceArbiter& arbiter,
                                                 ExclusiveResource resource,
                                                 ExclusiveOwner owner) {
    ExclusiveResourceArbiter::Attempt attempt = arbiter.ObserveAttempt(resource, owner);
    if (!attempt.conflict) return std::string();

    static std::atomic<DWORD> lastConflictLogMs(0);
    const DWORD now = GetTickCount();
    DWORD last = lastConflictLogMs.load(std::memory_order_relaxed);
    if (now - last < 2000) return std::string();
    if (!lastConflictLogMs.compare_exchange_strong(last, now)) return std::string();
    return std::string("Resource conflict (shadow): ")
        + ExclusiveResourceName(resource) + " held by "
        + ExclusiveOwnerName(attempt.previous) + ", claimed by "
        + ExclusiveOwnerName(owner);
}

} // namespace lc
