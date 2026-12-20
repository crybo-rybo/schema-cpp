#pragma once

// Allocation and stack-depth measurement hooks for schemacpp_benchmarks only.
// During Catch2 timing loops `tracking` is false, adding a single predicted
// branch per allocation with zero malloc size-class perturbation.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace bench_metrics {

struct AllocStats {
  std::size_t alloc_count{};
  std::size_t alloc_bytes{};
  std::size_t live_bytes{};
  std::size_t peak_live_bytes{};
  std::size_t free_count{};
};

struct OpMetrics {
  std::string name{};
  std::size_t payload_bytes{};
  std::size_t alloc_count{};
  std::size_t alloc_bytes{};
  std::size_t peak_live_bytes{};
  std::size_t retained_bytes{};
  std::size_t stack_bytes{};
};

struct Entry {
  void* ptr{};
  std::size_t size{};
};

inline std::size_t hash_ptr(const void* const ptr) noexcept {
  auto value = reinterpret_cast<std::uintptr_t>(ptr);
  value ^= value >> 33U;
  value *= 0xff51afd7ed558ccdULL;
  value ^= value >> 33U;
  return static_cast<std::size_t>(value);
}

class PointerTable {
public:
  ~PointerTable() { std::free(slots_); }

  void clear() noexcept {
    if (slots_ != nullptr) {
      std::fill_n(slots_, capacity_, Entry{});
    }
    count_ = 0;
  }

  void insert(void* const ptr, const std::size_t size) noexcept {
    if (capacity_ == 0 || (count_ + 1U) * 2U > capacity_) {
      rehash();
    }
    if (slots_ == nullptr) {
      return;
    }
    const std::size_t mask = capacity_ - 1U;
    std::size_t idx = hash_ptr(ptr) & mask;
    while (slots_[idx].ptr != nullptr && slots_[idx].ptr != ptr) {
      idx = (idx + 1U) & mask;
    }
    if (slots_[idx].ptr == nullptr) {
      ++count_;
    }
    slots_[idx] = {.ptr = ptr, .size = size};
  }

  std::size_t erase(const void* const ptr) noexcept {
    if (slots_ == nullptr || count_ == 0) {
      return 0;
    }
    const std::size_t mask = capacity_ - 1U;
    std::size_t idx = hash_ptr(ptr) & mask;
    while (slots_[idx].ptr != nullptr) {
      if (slots_[idx].ptr == ptr) {
        const std::size_t size = slots_[idx].size;
        shift_back(idx, mask);
        --count_;
        return size;
      }
      idx = (idx + 1U) & mask;
    }
    return 0;
  }

private:
  void shift_back(std::size_t hole, const std::size_t mask) noexcept {
    std::size_t cur = (hole + 1U) & mask;
    while (slots_[cur].ptr != nullptr) {
      const std::size_t home = hash_ptr(slots_[cur].ptr) & mask;
      const bool should_move =
          (cur >= home) ? (hole >= home && hole < cur) : (hole >= home || hole < cur);
      if (should_move) {
        slots_[hole] = slots_[cur];
        hole = cur;
      }
      cur = (cur + 1U) & mask;
    }
    slots_[hole] = {};
  }

  void rehash() noexcept {
    const std::size_t next_cap = capacity_ == 0 ? 4096UZ : capacity_ * 2U;
    auto* next = static_cast<Entry*>(std::calloc(next_cap, sizeof(Entry)));
    if (next == nullptr) {
      return;
    }
    const std::size_t mask = next_cap - 1U;
    for (std::size_t i = 0; i < capacity_; ++i) {
      if (slots_[i].ptr != nullptr) {
        std::size_t idx = hash_ptr(slots_[i].ptr) & mask;
        while (next[idx].ptr != nullptr) {
          idx = (idx + 1U) & mask;
        }
        next[idx] = slots_[i];
      }
    }
    std::free(slots_);
    slots_ = next;
    capacity_ = next_cap;
  }

  Entry* slots_{};
  std::size_t capacity_{};
  std::size_t count_{};
};

inline thread_local bool tracking = false;
inline thread_local AllocStats current_stats{};
inline thread_local PointerTable live_table{};

inline void record_alloc(void* const ptr, const std::size_t size) noexcept {
  live_table.insert(ptr, size);
  ++current_stats.alloc_count;
  current_stats.alloc_bytes += size;
  current_stats.live_bytes += size;
  current_stats.peak_live_bytes =
      std::max(current_stats.peak_live_bytes, current_stats.live_bytes);
}

inline void record_free(const void* const ptr) noexcept {
  if (ptr == nullptr) {
    return;
  }
  const std::size_t freed = live_table.erase(ptr);
  ++current_stats.free_count;
  if (freed <= current_stats.live_bytes) {
    current_stats.live_bytes -= freed;
  } else {
    current_stats.live_bytes = 0;
  }
}

class Scope {
public:
  Scope() noexcept {
    current_stats = {};
    live_table.clear();
    tracking = true;
  }

  ~Scope() { tracking = false; }

  Scope(const Scope&) = delete;
  Scope& operator=(const Scope&) = delete;

  [[nodiscard]] AllocStats snapshot() const noexcept { return current_stats; }
};

inline constexpr std::size_t stack_probe_size = 65536UZ;
inline constexpr unsigned char stack_sentinel = 0xA5U;

[[gnu::noinline, gnu::noipa]] inline volatile unsigned char*
opaque_stack_ptr(volatile unsigned char* const ptr) noexcept {
  return ptr;
}

[[gnu::noinline, gnu::noipa]] inline std::size_t
stack_probe_fn(const bool paint) noexcept {
  [[gnu::uninitialized]] std::array<volatile unsigned char, stack_probe_size> probe;
  volatile unsigned char* const bytes = opaque_stack_ptr(probe.data());
  if (paint) {
    for (std::size_t i = 0; i < stack_probe_size; ++i) {
      bytes[i] = stack_sentinel;
    }
    return 0;
  }
  for (std::size_t i = 64U; i < stack_probe_size; ++i) {
    if (bytes[i] != stack_sentinel) {
      return stack_probe_size - i;
    }
  }
  return 0;
}

template <typename Operation>
[[gnu::noinline]] auto invoke_noinline(Operation& operation) {
  return operation();
}

template <typename Operation>
[[nodiscard]] std::size_t measure_stack_raw(Operation& operation) {
  static_cast<void>(stack_probe_fn(true));
  auto result = invoke_noinline(operation);
  const std::size_t touched = stack_probe_fn(false);
  static_cast<void>(result);
  return touched;
}

[[nodiscard]] inline std::size_t empty_stack_baseline() {
  auto noop = [] { return 0; };
  static const std::size_t base = measure_stack_raw(noop);
  return base;
}

template <typename Operation>
[[nodiscard]] OpMetrics profile_operation(const std::string_view name,
                                          Operation& operation,
                                          const std::size_t payload_bytes) {
  AllocStats snap{};
  {
    Scope scope{};
    auto result = operation();
    snap = scope.snapshot();
    static_cast<void>(result);
  }
  const std::size_t raw_stack = measure_stack_raw(operation);
  const std::size_t base_stack = empty_stack_baseline();
  const std::size_t stack_used = raw_stack > base_stack ? raw_stack - base_stack : 0UZ;
  return OpMetrics{
      .name = std::string{name},
      .payload_bytes = payload_bytes,
      .alloc_count = snap.alloc_count,
      .alloc_bytes = snap.alloc_bytes,
      .peak_live_bytes = snap.peak_live_bytes,
      .retained_bytes = snap.live_bytes,
      .stack_bytes = stack_used,
  };
}

class SectionReport {
public:
  explicit SectionReport(const std::string_view title) : title_{title} {
    active_ = this;
  }

  ~SectionReport() {
    if (active_ == this) {
      active_ = nullptr;
    }
    if (rows_.empty()) {
      return;
    }
    std::printf("\n[memory/stack] %s\n", title_.c_str());
    std::printf("%-44s %7s %10s %10s %10s %8s %9s\n", "benchmark", "allocs", "alloc_B",
                "peak_B", "retain_B", "stack_B", "payload_B");
    for (const auto& row : rows_) {
      std::printf("%-44s %7zu %10zu %10zu %10zu %8zu %9zu\n", row.name.c_str(),
                  row.alloc_count, row.alloc_bytes, row.peak_live_bytes,
                  row.retained_bytes, row.stack_bytes, row.payload_bytes);
    }
    std::fflush(stdout);
  }

  SectionReport(const SectionReport&) = delete;
  SectionReport& operator=(const SectionReport&) = delete;

  static void record(OpMetrics metrics) {
    if (active_ != nullptr) {
      active_->rows_.push_back(std::move(metrics));
    }
  }

private:
  inline static SectionReport* active_{};
  std::string title_{};
  std::vector<OpMetrics> rows_{};
};

inline void* alloc_default(const std::size_t size) {
  const std::size_t req = size == 0 ? 1UZ : size;
  void* const ptr = std::malloc(req);
  if (ptr != nullptr && tracking) [[unlikely]] {
    record_alloc(ptr, size);
  }
  return ptr;
}

inline void* alloc_aligned(const std::size_t size, const std::align_val_t alignment) {
  const auto align = static_cast<std::size_t>(alignment);
  const std::size_t req = size == 0 ? align : ((size + align - 1UZ) & ~(align - 1UZ));
  void* const ptr = std::aligned_alloc(align, req);
  if (ptr != nullptr && tracking) [[unlikely]] {
    record_alloc(ptr, size);
  }
  return ptr;
}

inline void dealloc_raw(void* const ptr) noexcept {
  if (tracking) [[unlikely]] {
    record_free(ptr);
  }
  std::free(ptr);
}

} // namespace bench_metrics

[[gnu::noinline]] void* operator new(const std::size_t size) {
  void* const ptr = bench_metrics::alloc_default(size);
  if (ptr == nullptr) {
    throw std::bad_alloc{};
  }
  return ptr;
}

[[gnu::noinline]] void* operator new(const std::size_t size,
                                     const std::align_val_t alignment) {
  void* const ptr = bench_metrics::alloc_aligned(size, alignment);
  if (ptr == nullptr) {
    throw std::bad_alloc{};
  }
  return ptr;
}

[[gnu::noinline]] void* operator new(const std::size_t size,
                                     const std::nothrow_t&) noexcept {
  return bench_metrics::alloc_default(size);
}

[[gnu::noinline]] void* operator new(const std::size_t size,
                                     const std::align_val_t alignment,
                                     const std::nothrow_t&) noexcept {
  return bench_metrics::alloc_aligned(size, alignment);
}

[[gnu::noinline]] void operator delete(void* const ptr) noexcept {
  bench_metrics::dealloc_raw(ptr);
}

[[gnu::noinline]] void operator delete(void* const ptr, std::size_t) noexcept {
  bench_metrics::dealloc_raw(ptr);
}

[[gnu::noinline]] void operator delete(void* const ptr, std::align_val_t) noexcept {
  bench_metrics::dealloc_raw(ptr);
}

[[gnu::noinline]] void operator delete(void* const ptr, std::size_t,
                                       std::align_val_t) noexcept {
  bench_metrics::dealloc_raw(ptr);
}
