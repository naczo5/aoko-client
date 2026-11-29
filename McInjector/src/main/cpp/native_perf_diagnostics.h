#pragma once

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstring>
#include <sstream>
#include <string>

#include "bridge_log.h"

namespace lc {

enum NativePerfMetric
{
    PERF_SCAN_LOOP = 0,
    PERF_PLAYER_SCAN,
    PERF_CHEST_SCAN,
    PERF_BLOCK_SCAN,
    PERF_STATE_PUBLISH,
    PERF_OVERLAY_RENDER,
    PERF_METRIC_COUNT
};

struct NativePerfMetricSnapshot
{
    unsigned long long count;
    unsigned long long totalTicks;
    unsigned long long maxTicks;
    unsigned long long units;

    NativePerfMetricSnapshot()
        : count(0), totalTicks(0), maxTicks(0), units(0)
    {
    }
};

struct NativePerfSummary
{
    NativePerfMetricSnapshot metrics[PERF_METRIC_COUNT];
    unsigned int windowMs;

    NativePerfSummary() : windowMs(0) {}
};

class NativePerfDiagnostics
{
public:
    NativePerfDiagnostics(bool enabled, unsigned int intervalMs, unsigned int startMs)
        : _enabled(enabled),
          _intervalMs(intervalMs > 0 ? intervalMs : 1),
          _windowStartedMs(startMs)
    {
        for (std::size_t i = 0; i < PERF_METRIC_COUNT; ++i) {
            _metrics[i].count.store(0);
            _metrics[i].totalTicks.store(0);
            _metrics[i].maxTicks.store(0);
            _metrics[i].units.store(0);
        }
    }

    bool Enabled() const
    {
        return _enabled.load(std::memory_order_relaxed);
    }

    void SetEnabled(bool enabled, unsigned int nowMs)
    {
        const bool wasEnabled = _enabled.exchange(enabled, std::memory_order_acq_rel);
        if (!enabled || wasEnabled) return;

        _windowStartedMs.store(nowMs, std::memory_order_relaxed);
        for (std::size_t i = 0; i < PERF_METRIC_COUNT; ++i) {
            _metrics[i].count.store(0, std::memory_order_relaxed);
            _metrics[i].totalTicks.store(0, std::memory_order_relaxed);
            _metrics[i].maxTicks.store(0, std::memory_order_relaxed);
            _metrics[i].units.store(0, std::memory_order_relaxed);
        }
    }

    void Record(
        NativePerfMetric metric,
        unsigned long long elapsedTicks,
        unsigned long long units = 0)
    {
        if (!Enabled() || metric < 0 || metric >= PERF_METRIC_COUNT) return;

        MetricCounter& counter = _metrics[metric];
        counter.count.fetch_add(1, std::memory_order_relaxed);
        counter.totalTicks.fetch_add(elapsedTicks, std::memory_order_relaxed);
        counter.units.fetch_add(units, std::memory_order_relaxed);

        unsigned long long observed = counter.maxTicks.load(std::memory_order_relaxed);
        while (elapsedTicks > observed &&
               !counter.maxTicks.compare_exchange_weak(
                   observed,
                   elapsedTicks,
                   std::memory_order_relaxed,
                   std::memory_order_relaxed)) {
        }
    }

    bool TryTakeSummary(unsigned int nowMs, NativePerfSummary& summary)
    {
        if (!Enabled()) return false;

        unsigned int started = _windowStartedMs.load(std::memory_order_relaxed);
        const unsigned int elapsed = static_cast<unsigned int>(nowMs - started);
        if (elapsed < _intervalMs) return false;
        if (!_windowStartedMs.compare_exchange_strong(
                started,
                nowMs,
                std::memory_order_acq_rel,
                std::memory_order_relaxed)) {
            return false;
        }

        summary.windowMs = elapsed;
        for (std::size_t i = 0; i < PERF_METRIC_COUNT; ++i) {
            summary.metrics[i].count =
                _metrics[i].count.exchange(0, std::memory_order_relaxed);
            summary.metrics[i].totalTicks =
                _metrics[i].totalTicks.exchange(0, std::memory_order_relaxed);
            summary.metrics[i].maxTicks =
                _metrics[i].maxTicks.exchange(0, std::memory_order_relaxed);
            summary.metrics[i].units =
                _metrics[i].units.exchange(0, std::memory_order_relaxed);
        }
        return true;
    }

private:
    struct MetricCounter
    {
        std::atomic<unsigned long long> count;
        std::atomic<unsigned long long> totalTicks;
        std::atomic<unsigned long long> maxTicks;
        std::atomic<unsigned long long> units;
    };

    std::atomic<bool> _enabled;
    unsigned int _intervalMs;
    std::atomic<unsigned int> _windowStartedMs;
    MetricCounter _metrics[PERF_METRIC_COUNT];
};

// ── Win32 glue ──────────────────────────────────────────────────────────────
// The process-wide collector the bridges time their loops with: the env
// kill-switch, the clock, the scope guard and the periodic log line. It lives
// next to the counters so a bridge only names its own metric labels and log
// destination.

// AOKO_PERF_DIAGNOSTICS=1 (or true) starts collection at load time.
inline bool NativePerfDiagnosticsFromEnvironment() {
    char value[16] = {};
    const DWORD length = GetEnvironmentVariableA(
        "AOKO_PERF_DIAGNOSTICS",
        value,
        static_cast<DWORD>(sizeof(value)));
    if (length == 0 || length >= sizeof(value)) return false;
    return std::strcmp(value, "1") == 0 ||
        _stricmp(value, "true") == 0;
}

// One 5 s window for the whole process: every loop records into the same
// counters, and the summary drains all of them at once.
inline NativePerfDiagnostics& NativePerfDiagnosticsShared() {
    static NativePerfDiagnostics diagnostics(
        NativePerfDiagnosticsFromEnvironment(),
        5000,
        GetTickCount());
    return diagnostics;
}

inline void SetNativePerfDiagnosticsEnabled(bool enabled) {
    NativePerfDiagnosticsShared().SetEnabled(enabled, GetTickCount());
}

inline unsigned long long NativePerfTimestamp() {
    LARGE_INTEGER value = {};
    QueryPerformanceCounter(&value);
    return static_cast<unsigned long long>(value.QuadPart);
}

inline void RecordNativePerfSince(
    NativePerfMetric metric,
    unsigned long long started,
    unsigned long long units = 0) {
    NativePerfDiagnostics& diagnostics = NativePerfDiagnosticsShared();
    if (!diagnostics.Enabled() || started == 0) return;
    diagnostics.Record(metric, NativePerfTimestamp() - started, units);
}

// Times one block; a disabled collector stamps 0 and records nothing.
class NativePerfScope {
public:
    explicit NativePerfScope(NativePerfMetric metric)
        : _metric(metric),
          _started(NativePerfDiagnosticsShared().Enabled()
              ? NativePerfTimestamp()
              : 0) {
    }

    ~NativePerfScope() {
        RecordNativePerfSince(_metric, _started);
    }

private:
    NativePerfMetric _metric;
    unsigned long long _started;
};

// One "[perf] family=... window=...ms" line per interval. `names` is indexed by
// NativePerfMetric and stays with the caller, because the two versions label
// the same counters differently.
inline void MaybeLogNativePerfDiagnostics(const std::string& logPath,
                                          const char* logPrefix,
                                          const char* family,
                                          const char* const* names) {
    NativePerfDiagnostics& diagnostics = NativePerfDiagnosticsShared();
    NativePerfSummary summary;
    if (!diagnostics.TryTakeSummary(GetTickCount(), summary)) return;

    LARGE_INTEGER frequency = {};
    QueryPerformanceFrequency(&frequency);
    const double ticksToMs = frequency.QuadPart > 0
        ? 1000.0 / static_cast<double>(frequency.QuadPart)
        : 0.0;

    std::ostringstream line;
    line << "[perf] family=" << (family ? family : "?")
         << " window=" << summary.windowMs << "ms";
    for (int i = 0; i < PERF_METRIC_COUNT; ++i) {
        const NativePerfMetricSnapshot& metric = summary.metrics[i];
        if (metric.count == 0) continue;
        line << " " << names[i]
             << "{count=" << metric.count
             << ",totalMs=" << (metric.totalTicks * ticksToMs)
             << ",maxMs=" << (metric.maxTicks * ticksToMs);
        if (metric.units != 0)
            line << ",units=" << metric.units;
        line << "}";
    }
    AppendLogLine(logPath, logPrefix, line.str());
}

} // namespace lc
