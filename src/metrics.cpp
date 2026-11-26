#include "metrics.h"

#include <pdhmsg.h>

#include <algorithm>
#include <cmath>

namespace {

std::uint64_t fileTimeValue(const FILETIME time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

std::optional<double> counterValue(const PDH_FMT_COUNTERVALUE& value) {
    if ((value.CStatus != PDH_CSTATUS_VALID_DATA && value.CStatus != PDH_CSTATUS_NEW_DATA)
        || !std::isfinite(value.doubleValue) || value.doubleValue < 0.0) {
        return std::nullopt;
    }
    return value.doubleValue;
}

int roundedPercent(double value) {
    return static_cast<int>(std::lround(std::clamp(value, 0.0, 100.0)));
}

} // namespace

MetricsSampler::MetricsSampler()
    : multipleProcessorGroups_(GetActiveProcessorGroupCount() > 1) {}

MetricsSampler::~MetricsSampler() {
    if (query_) {
        PdhCloseQuery(query_);
    }
}

// Sterownik może udostępnić licznik dopiero po zalogowaniu lub po podłączeniu GPU.
void MetricsSampler::openCounters() {
    const auto now = GetTickCount64();
    if ((gpuCounter_ && (!multipleProcessorGroups_ || cpuCounter_)) || now < nextCounterRetry_) {
        return;
    }
    nextCounterRetry_ = now + 30'000;

    if (!query_ && PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) {
        return;
    }
    if (multipleProcessorGroups_ && !cpuCounter_) {
        PdhAddEnglishCounterW(query_, L"\\Processor Information(_Total)\\% Processor Time",
            0, &cpuCounter_);
    }
    if (!gpuCounter_) {
        PdhAddEnglishCounterW(query_, L"\\GPU Engine(*)\\Utilization Percentage", 0, &gpuCounter_);
    }
}

Metrics MetricsSampler::sample() {
    openCounters();
    const bool countersReady = (gpuCounter_ || cpuCounter_)
        && PdhCollectQueryData(query_) == ERROR_SUCCESS;

    Metrics result;
    if (!multipleProcessorGroups_) {
        result.cpu = sampleCpu();
    } else if (countersReady && cpuCounter_) {
        PDH_FMT_COUNTERVALUE value{};
        if (PdhGetFormattedCounterValue(cpuCounter_, PDH_FMT_DOUBLE, nullptr, &value) == ERROR_SUCCESS) {
            if (const auto usage = counterValue(value)) {
                result.cpu = roundedPercent(*usage);
            }
        }
    }

    MEMORYSTATUSEX memory{sizeof(memory)};
    if (GlobalMemoryStatusEx(&memory)) {
        result.ram = static_cast<int>(memory.dwMemoryLoad);
    }
    if (countersReady && gpuCounter_) {
        result.gpu = sampleGpu();
    }
    return result;
}

// GetSystemTimes wlicza czas bezczynności do czasu jądra.
std::optional<int> MetricsSampler::sampleCpu() {
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle, &kernel, &user)) {
        return std::nullopt;
    }

    const CpuTimes current{fileTimeValue(idle), fileTimeValue(kernel) + fileTimeValue(user)};
    const auto previous = std::exchange(previousCpu_, current);
    if (!previous || current.total <= previous->total || current.idle < previous->idle) {
        return std::nullopt;
    }

    const auto elapsed = current.total - previous->total;
    const auto idleElapsed = current.idle - previous->idle;
    return roundedPercent(100.0 * (1.0 - static_cast<double>(idleElapsed)
        / static_cast<double>(elapsed)));
}

// Sumuje próbki procesów korzystających z tego samego silnika fizycznego.
// Maksimum spośród silników i kart daje pojedynczy odczyt obciążenia GPU.
std::optional<int> MetricsSampler::sampleGpu() {
    engineUsage_.clear();
    DWORD bytes = static_cast<DWORD>(gpuBuffer_.size());
    DWORD count = 0;
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(gpuBuffer_.data());
    auto status = PdhGetFormattedCounterArrayW(gpuCounter_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
        &bytes, &count, items);
    if (status == PDH_MORE_DATA && bytes > gpuBuffer_.size()) {
        gpuBuffer_.resize(bytes);
        items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(gpuBuffer_.data());
        status = PdhGetFormattedCounterArrayW(gpuCounter_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
            &bytes, &count, items);
    }
    if (status != ERROR_SUCCESS) {
        return std::nullopt;
    }

    double busiest = 0;
    for (DWORD index = 0; index < count; ++index) {
        const auto& item = items[index];
        const auto usage = counterValue(item.FmtValue);
        if (!usage || !item.szName) {
            continue;
        }

        const std::wstring_view name{item.szName};
        const auto adapter = name.find(L"_luid_");
        const auto engineType = name.find(L"_engtype_", adapter);
        if (adapter == std::wstring_view::npos || engineType == std::wstring_view::npos) {
            continue;
        }
        const auto engine = name.substr(adapter, engineType - adapter);
        const auto position = std::ranges::find(engineUsage_, engine,
            &std::pair<std::wstring_view, double>::first);
        if (position == engineUsage_.end()) {
            engineUsage_.emplace_back(engine, *usage);
            busiest = std::max(busiest, *usage);
        } else {
            position->second += *usage;
            busiest = std::max(busiest, position->second);
        }
    }
    return engineUsage_.empty() ? std::nullopt : std::optional{roundedPercent(busiest)};
}
