// EXPECT: Batch::count default must be at least 1
#include <scrydantic/diagnostics.hpp>

struct Batch {
  [[= scrydantic::range{.min = 1}]] int count{};
};

constexpr auto problem = scrydantic::default_diagnostic<Batch>();
static_assert(problem.empty(), problem);
