#pragma once
// notifications.h
// Shared thread-safe in-game notification queue with severity filtering and
// per-message rate limiting. Both native bridges feed this from TCP "notify"
// frames, module-status error transitions, and trigger-conflict resolution.

#include "win_sync.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace lc {

enum class NotifyLevel : int {
    Critical = 0,
    Warning = 1,
    Info = 2,
    Debug = 3
};

inline NotifyLevel ClampNotifyLevel(int raw) {
    if (raw <= 0) return NotifyLevel::Critical;
    if (raw == 1) return NotifyLevel::Warning;
    if (raw == 2) return NotifyLevel::Info;
    return NotifyLevel::Debug;
}

inline NotifyLevel ParseNotifyLevel(const std::string& raw,
                                    NotifyLevel fallback = NotifyLevel::Warning) {
    if (raw.empty()) return fallback;
    std::string lower;
    lower.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        lower.push_back(static_cast<char>(std::tolower(c)));
    }
    if (lower.empty()) return fallback;
    if (lower[0] == '-' || lower[0] == '+' || (lower[0] >= '0' && lower[0] <= '9')) {
        bool allDigits = true;
        for (size_t i = (lower[0] == '-' || lower[0] == '+') ? 1 : 0; i < lower.size(); ++i) {
            if (lower[i] < '0' || lower[i] > '9') { allDigits = false; break; }
        }
        if (allDigits && !(lower.size() == 1 && (lower[0] == '-' || lower[0] == '+'))) {
            int val = 0;
            try { val = std::stoi(lower); } catch (...) { return fallback; }
            return ClampNotifyLevel(val);
        }
    }
    if (lower == "critical" || lower == "crit" || lower == "error") {
        return NotifyLevel::Critical;
    }
    if (lower == "important" || lower == "warning" || lower == "warn") {
        return NotifyLevel::Warning;
    }
    if (lower == "info" || lower == "normal") {
        return NotifyLevel::Info;
    }
    if (lower == "debug" || lower == "verbose" || lower == "dev") {
        return NotifyLevel::Debug;
    }
    return fallback;
}

inline const char* NotifyLevelTag(NotifyLevel level) {
    switch (level) {
        case NotifyLevel::Critical: return "CRIT";
        case NotifyLevel::Warning:  return "WARN";
        case NotifyLevel::Info:     return "INFO";
        case NotifyLevel::Debug:    return "DEBUG";
    }
    return "INFO";
}

inline float NotifyDurationSec(NotifyLevel level) {
    switch (level) {
        case NotifyLevel::Critical: return 6.5f;
        case NotifyLevel::Warning:  return 4.5f;
        case NotifyLevel::Info:     return 3.0f;
        case NotifyLevel::Debug:    return 3.5f;
    }
    return 3.5f;
}

inline DWORD NotifyDedupeMs(NotifyLevel level) {
    return level == NotifyLevel::Debug ? 500u : 1500u;
}

struct NotificationItem {
    NotifyLevel level = NotifyLevel::Info;
    std::string source;
    std::string title;
    std::string message;
    float createdAtSec = 0.0f;
    float durationSec = 3.5f;
};

class NotificationQueue {
public:
    static const size_t kMaxStored = 24;
    static const size_t kMaxVisible = 6;
    static const size_t kMaxDedupeEntries = 128;

    void setConfig(bool enabled, int maxLevel) {
        LockGuard lock(mutex_);
        enabled_ = enabled;
        maxLevel_ = ClampNotifyLevel(maxLevel);
        if (!enabled_) {
            items_.clear();
        }
    }

    bool enabled() const {
        LockGuard lock(mutex_);
        return enabled_;
    }

    NotifyLevel maxLevel() const {
        LockGuard lock(mutex_);
        return maxLevel_;
    }

    bool push(NotifyLevel level,
              const std::string& source,
              const std::string& title,
              const std::string& message,
              float nowSec,
              DWORD nowMs) {
        if (title.empty() && message.empty()) return false;
        LockGuard lock(mutex_);
        if (!enabled_) return false;
        if (static_cast<int>(level) > static_cast<int>(maxLevel_)) return false;

        const std::string key =
            std::to_string(static_cast<int>(level)) + "|" + source + "|" + title + "|" + message;
        const DWORD dedupeMs = NotifyDedupeMs(level);
        std::unordered_map<std::string, DWORD>::iterator it = lastShownMs_.find(key);
        if (it != lastShownMs_.end() && static_cast<DWORD>(nowMs - it->second) < dedupeMs) {
            return false;
        }
        if (lastShownMs_.size() >= kMaxDedupeEntries) {
            for (std::unordered_map<std::string, DWORD>::iterator pit = lastShownMs_.begin();
                 pit != lastShownMs_.end(); ) {
                if (static_cast<DWORD>(nowMs - pit->second) >= 2000u) {
                    pit = lastShownMs_.erase(pit);
                } else {
                    ++pit;
                }
            }
            if (lastShownMs_.size() >= kMaxDedupeEntries) {
                lastShownMs_.clear();
            }
        }
        lastShownMs_[key] = nowMs;

        NotificationItem item;
        item.level = level;
        item.source = source.substr(0, 32);
        item.title = title.substr(0, 64);
        item.message = message.substr(0, 160);
        item.createdAtSec = nowSec;
        item.durationSec = NotifyDurationSec(level);

        items_.push_back(item);
        while (items_.size() > kMaxStored) {
            items_.pop_front();
        }
        return true;
    }

    void snapshot(float nowSec, std::vector<NotificationItem>& out) {
        out.clear();
        LockGuard lock(mutex_);
        while (!items_.empty()) {
            const NotificationItem& front = items_.front();
            if (nowSec - front.createdAtSec >= front.durationSec ||
                nowSec < front.createdAtSec - 1.0f) {
                items_.pop_front();
            } else {
                break;
            }
        }
        size_t start = items_.size() > kMaxVisible ? items_.size() - kMaxVisible : 0;
        out.reserve(items_.size() - start);
        for (size_t i = items_.size(); i > start; --i) {
            out.push_back(items_[i - 1]);
        }
    }

    void clear() {
        LockGuard lock(mutex_);
        items_.clear();
        lastShownMs_.clear();
    }

private:
    mutable Mutex mutex_;
    bool enabled_ = true;
    NotifyLevel maxLevel_ = NotifyLevel::Warning;
    std::deque<NotificationItem> items_;
    std::unordered_map<std::string, DWORD> lastShownMs_;
};

} // namespace lc
