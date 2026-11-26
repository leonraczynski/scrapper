#pragma once

#include <windows.h>
#include <pdh.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

struct Metrics {
    std::optional<int> cpu;
    std::optional<int> ram;
    std::optional<int> gpu;

    bool operator==(const Metrics&) const = default;
};

// Przechowuje próbkę bazową CPU i ponownie wykorzystuje bufory liczników PDH.
// Pierwsza próbka liczników zależnych od czasu może nie zawierać wartości.
class MetricsSampler {
public:
    MetricsSampler();
    ~MetricsSampler();

    MetricsSampler(const MetricsSampler&) = delete;
    MetricsSampler& operator=(const MetricsSampler&) = delete;

    Metrics sample();

private:
    struct CpuTimes {
        std::uint64_t idle;
        std::uint64_t total;
    };

    void openCounters();
    std::optional<int> sampleCpu();
    std::optional<int> sampleGpu();

    const bool multipleProcessorGroups_;
    std::optional<CpuTimes> previousCpu_;
    PDH_HQUERY query_{};
    PDH_HCOUNTER cpuCounter_{};
    PDH_HCOUNTER gpuCounter_{};
    ULONGLONG nextCounterRetry_{};
    std::vector<std::byte> gpuBuffer_;
    std::vector<std::pair<std::wstring_view, double>> engineUsage_;
};
