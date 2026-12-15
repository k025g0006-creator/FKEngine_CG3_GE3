#include "EditorUsage.h"
#include <pdh.h>
#include <pdhmsg.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <format>
#include <mutex>
#include <vector>

#pragma comment(lib, "pdh.lib")

namespace
{
using Clock = std::chrono::steady_clock;

bool ProcessTicks(ULONGLONG& ticks)
{
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) { return false; }
    auto convert = [](FILETIME t) { return (ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    ticks = convert(kernel) + convert(user);
    return true;
}

class GpuQuery
{
public:
    explicit GpuQuery(LUID luid)
        : prefix_(std::format(L"pid_{}_luid_0x{:08x}_0x{:08x}_phys_", GetCurrentProcessId(),
            static_cast<DWORD>(luid.HighPart), luid.LowPart))
    {
        if (PdhOpenQueryW(nullptr, 0, &query_) == ERROR_SUCCESS &&
            PdhAddEnglishCounterW(query_, LR"(\GPU Engine(*)\Utilization Percentage)", 0, &counter_) == ERROR_SUCCESS) {
            PdhCollectQueryData(query_); // Rate counters need a baseline.
        }
    }
    ~GpuQuery() { if (query_) { PdhCloseQuery(query_); } }

    float Read()
    {
        if (!counter_ || PdhCollectQueryData(query_) != ERROR_SUCCESS) { return -1; }
        DWORD count = 0;
        for (int attempt = 0; attempt < 2; ++attempt) {
            DWORD bytes = static_cast<DWORD>(buffer_.size() * sizeof(PDH_FMT_COUNTERVALUE_ITEM_W));
            const auto status = PdhGetFormattedCounterArrayW(counter_, PDH_FMT_DOUBLE, &bytes, &count, buffer_.data());
            if (status == PDH_MORE_DATA) {
                buffer_.resize(bytes / sizeof(PDH_FMT_COUNTERVALUE_ITEM_W) + 1);
                continue;
            }
            if (status != ERROR_SUCCESS) { return -1; }
            // Parallel GPU engines overlap in time, so their utilization cannot be summed.
            double peak = -1;
            for (DWORD i = 0; i < count; ++i) {
                const auto& item = buffer_[i];
                const auto& value = item.FmtValue;
                if ((value.CStatus == PDH_CSTATUS_VALID_DATA || value.CStatus == PDH_CSTATUS_NEW_DATA) &&
                    item.szName && _wcsnicmp(item.szName, prefix_.c_str(), prefix_.size()) == 0 &&
                    std::isfinite(value.doubleValue)) {
                    peak = (std::max)(peak, std::clamp(value.doubleValue, 0.0, 100.0));
                }
            }
            return static_cast<float>(peak);
        }
        return -1;
    }

private:
    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER counter_ = nullptr;
    std::wstring prefix_;
    std::vector<PDH_FMT_COUNTERVALUE_ITEM_W> buffer_;
};
}

void EditorUsage::Start(LUID adapter)
{
    worker_ = std::jthread([this, adapter](std::stop_token stop) { Sample(stop, adapter); });
}

void EditorUsage::Sample(std::stop_token stop, LUID adapter)
{
    GpuQuery gpu(adapter);
    const DWORD cores = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    ULONGLONG previous = 0;
    bool valid = ProcessTicks(previous);
    auto last = Clock::now();
    std::mutex mutex;
    std::condition_variable_any timer;
    std::unique_lock lock(mutex);
    while (!stop.stop_requested()) {
        timer.wait_for(lock, stop, std::chrono::seconds(1), [] { return false; });
        if (stop.stop_requested()) { break; }
        ULONGLONG current = 0;
        const bool ok = ProcessTicks(current);
        const auto now = Clock::now();
        const double seconds = std::chrono::duration<double>(now - last).count();
        float cpu = -1;
        if (valid && ok && cores && seconds > 0 && current >= previous) {
            // GetProcessTimes reports kernel + user time in 100 ns units across all threads.
            const double percent = double(current - previous) / (seconds * 100000.0 * cores);
            cpu = static_cast<float>(std::clamp(percent, 0.0, 100.0));
        }
        last = now;
        previous = current;
        valid = ok;
        cpu_.store(cpu, std::memory_order_relaxed);
        gpu_.store(gpu.Read(), std::memory_order_relaxed);
    }
}
