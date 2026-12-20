// Linked only into scrydantic_allocations. Count successful calls to ordinary
// operator new on the benchmark thread. Aligned allocation and malloc are
// deliberately outside this metric.
#include <cstddef>
#include <cstdlib>
#include <new>

namespace bench {
extern thread_local std::size_t allocations;
} // namespace bench

void* operator new(const std::size_t size) {
  if (auto* memory = std::malloc(size == 0 ? 1 : size)) {
    ++bench::allocations;
    return memory;
  }
  throw std::bad_alloc{};
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
