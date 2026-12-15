#pragma once
#include <atomic>
#include <thread>
#include <Windows.h>

// Percentages for the editor process. A negative value means no valid sample yet.
class EditorUsage
{
public:
    void Start(LUID adapter);
    float Cpu() const { return cpu_.load(std::memory_order_relaxed); }
    float Gpu() const { return gpu_.load(std::memory_order_relaxed); }

private:
    void Sample(std::stop_token stop, LUID adapter);
    std::atomic<float> cpu_{-1};
    std::atomic<float> gpu_{-1};
    std::jthread worker_; // Joined before the values above are destroyed.
};
