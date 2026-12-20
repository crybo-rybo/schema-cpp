#include "mentions.hpp"

#include <cstdint>
#include <limits>
#include <optional>
#include <scrydantic/scrydantic.hpp>
#include <string>
#include <variant>
#include <vector>

namespace audit {
using scrydantic::default_diagnostic;

struct Zero {
  [[= scrydantic::range{.min = 1}]] int count{};
};
static_assert(mentions(default_diagnostic<Zero>(), "Zero::count"));
static_assert(mentions(default_diagnostic<Zero>(), "must be at least 1"));
static_assert(scrydantic::SupportedValue<Zero>);

struct Boundaries {
  [[= scrydantic::range{.min = 1}]] int n{1};
  [[= scrydantic::range{.min = 1}]] int required;
  [[= scrydantic::multiple_of{0.25}]] double precise{0.75};
  [[= scrydantic::length{.min = 2, .max = 2}]] std::string label{"β星"};
  [[= scrydantic::items{.min = 2, .max = 2}]] std::vector<int> values{1, 2};
  [[= scrydantic::range{.min = 1}]] std::optional<int> absent{};
  [[ = scrydantic::skip_null, = scrydantic::range{.min = 1} ]] std::optional<int>
      ignored{0};
};
static_assert(default_diagnostic<Boundaries>().empty());

struct TooShort {
  [[= scrydantic::length{.min = 2}]] std::string label{"星"};
};
static_assert(mentions(default_diagnostic<TooShort>(),
                       "label default must have at least 2 characters"));

struct TooMany {
  [[= scrydantic::items{.max = 1}]] std::vector<int> values{1, 2};
};
static_assert(mentions(default_diagnostic<TooMany>(),
                       "values default must have at most 1 item"));
struct Steps {
  [[= scrydantic::multiple_of{0.25}]] double value{0.625};
};
static_assert(mentions(default_diagnostic<Steps>(), "must be a multiple of 0.25"));

struct NoSpelling {
  [[= scrydantic::multiple_of{2.0}]] double n{std::numeric_limits<double>::infinity()};
};
static_assert(default_diagnostic<NoSpelling>().empty());

struct Exact {
  [[= scrydantic::range{.exclusive_min = 9007199254740992ULL}]] std::uint64_t value{
      9007199254740993ULL};
};
static_assert(default_diagnostic<Exact>().empty());
struct Rounded {
  [[= scrydantic::range{.exclusive_min = 16777216.0}]] float value{
      static_cast<float>(16777217)};
};
static_assert(mentions(default_diagnostic<Rounded>(), "must be greater than"));

struct Fixed {
  [[= scrydantic::flatten]] Zero inner{.count = 1};
};
static_assert(default_diagnostic<Fixed>().empty());
struct Overrides {
  [[= scrydantic::flatten]] Fixed fixed{.inner = {.count = 0}};
};
static_assert(mentions(default_diagnostic<Overrides>(), "Zero::count"));

int dynamic_count() { return 0; }
struct Dynamic {
  [[= scrydantic::range{.min = 1}]] int count{dynamic_count()};
  [[= scrydantic::range{.min = 1}]] int other{1};
};
static_assert(default_diagnostic<Dynamic>().empty());

struct Nested {
  Dynamic unknown;
  std::vector<Zero> rows;
};
static_assert(mentions(default_diagnostic<Nested>(), "Zero::count"));

scrydantic::Status application_check(const int&) {
  return scrydantic::fail("rejected");
}
struct Business {
  [[= scrydantic::check<&application_check>]] int n{};
  [[= scrydantic::range{.min = 1}]] std::optional<int> present{0};
};
static_assert(mentions(default_diagnostic<Business>(),
                       "present default must be at least 1"));
// An outer initializer can hold a nested value that breaks a constraint of
// its own type, even when that type's own defaults are valid.
struct[[= scrydantic::transparent]] Port {
  [[= scrydantic::range{.min = 1, .max = 65535}]] std::uint16_t value{};
};
struct Server {
  Port port{};
};
struct Limits {
  [[= scrydantic::range{.min = 1}]] int count{1};
};
struct Request {
  Limits limits{.count = 0};
};
struct Batch {
  std::vector<Limits> rows{{.count = 1}, {.count = 0}};
};
struct Choice {
  std::optional<std::variant<int, Limits>> pick{Limits{.count = 0}};
};
struct ValidNested {
  Limits limits{.count = 2};
  std::vector<Limits> rows{{.count = 3}};
  Port port{.value = 80};
};
static_assert(default_diagnostic<Port>() ==
              "audit::Port default must be at least 1");
static_assert(default_diagnostic<Server>() ==
              "audit::Server::port default must be at least 1");
static_assert(default_diagnostic<Request>() ==
              "audit::Request::limits default at .count must be at least 1");
static_assert(default_diagnostic<Batch>() ==
              "audit::Batch::rows default at [1].count must be at least 1");
static_assert(default_diagnostic<Choice>() ==
              "audit::Choice::pick default at .count must be at least 1");
static_assert(default_diagnostic<Limits>().empty());
static_assert(default_diagnostic<ValidNested>().empty());
} // namespace audit
