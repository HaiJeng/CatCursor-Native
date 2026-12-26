#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <new>
#include <vector>

namespace cat {

#ifdef CAT_PROFILE_ALLOCS
inline std::atomic<size_t> profileAllocations{0};
inline size_t currentAllocations() { return profileAllocations.load(std::memory_order_relaxed); }
#else
inline size_t currentAllocations() { return 0; }
#endif

enum class PerfStage {
    Controller,
    Rig,
    Solve,
    Sdf,
    Contours,
    Raster,
    Coat,
    Face,
    Shadow,
    Fx,
    Rim,
    Clip,
    Yarn,
    Present,
    Count
};

struct StageStats {
    size_t calls = 0;
    size_t allocations = 0;
    double avgMs = 0.0;
    double p95Ms = 0.0;
    double maxMs = 0.0;
};

// Used only by explicit benchmark diagnostics; ordinary rendering keeps it disabled.
class RenderPerf;

class RenderPerfScope {
public:
    RenderPerfScope(RenderPerf* perf, PerfStage stage)
        : perf_(perf), stage_(stage), start_(perf ? Clock::now() : Clock::time_point{}),
          allocations_(perf ? currentAllocations() : 0) {}
    ~RenderPerfScope();
    void finish();

private:
    using Clock = std::chrono::steady_clock;
    RenderPerf* perf_;
    PerfStage stage_;
    Clock::time_point start_;
    size_t allocations_;
};

class RenderPerf {
public:
    void reset(size_t expectedFrames) {
        for (auto& samples : samples_) {
            samples.times.clear();
            samples.allocations = 0;
        }
        for (auto& samples : samples_) samples.times.reserve(expectedFrames * 4);
    }

    void beginFrame() {}
    void endFrame() {}

    void add(PerfStage stage, double ms, size_t allocations = 0) {
        auto& bucket = samples_[static_cast<size_t>(stage)];
        bucket.times.push_back(ms);
        bucket.allocations += allocations;
    }

    StageStats summary(PerfStage stage) const {
        const auto& source = samples_[static_cast<size_t>(stage)];
        if (source.times.empty()) return {};
        std::vector<double> values = source.times;
        std::sort(values.begin(), values.end());
        double sum = 0.0;
        for (double value : values) sum += value;
        size_t p95 = std::min(values.size() - 1,
            static_cast<size_t>(std::floor(values.size() * 0.95)));
        return {values.size(), source.allocations, sum / values.size(), values[p95], values.back()};
    }

private:
    struct SampleBucket {
        std::vector<double> times;
        size_t allocations = 0;
    };
    std::array<SampleBucket, static_cast<size_t>(PerfStage::Count)> samples_;
};

inline RenderPerfScope::~RenderPerfScope() { finish(); }

inline void RenderPerfScope::finish() {
    if (!perf_) return;
    double ms = std::chrono::duration<double, std::milli>(Clock::now() - start_).count();
    perf_->add(stage_, ms, currentAllocations() - allocations_);
    perf_ = nullptr;
}

} // namespace cat

#ifdef CAT_PROFILE_ALLOCS
// shortcut: only valid while the project stays a single translation unit; a second .cpp
// would duplicate these replacement operators, so move counting to one owner first.
void* operator new(size_t size) {
    cat::profileAllocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void* operator new[](size_t size) { return operator new(size); }
void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete[](void* p, size_t) noexcept { operator delete(p); }
#endif
